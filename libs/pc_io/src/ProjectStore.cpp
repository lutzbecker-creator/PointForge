#include <pc/io/ProjectStore.h>
#include <sqlite3.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <random>
#include <unordered_map>

namespace fs = std::filesystem;

namespace pc::io {

namespace {

constexpr char kMagic[8] = {'P', 'F', 'D', 'A', 'T', 'A', '0', '1'};
constexpr size_t kIdLen = 16;
constexpr size_t kHeaderLen = sizeof(kMagic) + kIdLen;
constexpr int kFlagRgb = 1, kFlagIntensity = 2, kFlagStation = 4;

// ---- kleine SQLite-Huelle ---------------------------------------------------------------
struct DbCloser { void operator()(sqlite3* d) const { sqlite3_close_v2(d); } };
struct StmtCloser { void operator()(sqlite3_stmt* s) const { sqlite3_finalize(s); } };
using DbPtr = std::unique_ptr<sqlite3, DbCloser>;
using StmtPtr = std::unique_ptr<sqlite3_stmt, StmtCloser>;

std::string utf8(const fs::path& p)
{
    const auto u = p.u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

DbPtr openDb(const fs::path& file, int flags, std::string& err)
{
    sqlite3* raw = nullptr;
    const int rc = sqlite3_open_v2(utf8(file).c_str(), &raw, flags, nullptr);
    DbPtr db(raw);
    if (rc != SQLITE_OK) {
        err = std::string("Projektdatei kann nicht geöffnet werden: ") + (raw ? sqlite3_errmsg(raw) : "unbekannter Fehler");
        return nullptr;
    }
    return db;
}

bool exec(sqlite3* db, const char* sql, std::string& err)
{
    char* msg = nullptr;
    if (sqlite3_exec(db, sql, nullptr, nullptr, &msg) != SQLITE_OK) {
        err = std::string("SQLite: ") + (msg ? msg : "Fehler");
        sqlite3_free(msg);
        return false;
    }
    return true;
}

StmtPtr prepare(sqlite3* db, const char* sql, std::string& err)
{
    sqlite3_stmt* raw = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &raw, nullptr) != SQLITE_OK) {
        err = std::string("SQLite: ") + sqlite3_errmsg(db);
        return nullptr;
    }
    return StmtPtr(raw);
}

void bindText(sqlite3_stmt* s, int i, const std::string& v)
{
    sqlite3_bind_text(s, i, v.c_str(), static_cast<int>(v.size()), SQLITE_TRANSIENT);
}

std::string colText(sqlite3_stmt* s, int i)
{
    const unsigned char* t = sqlite3_column_text(s, i);
    return t ? std::string(reinterpret_cast<const char*>(t), static_cast<size_t>(sqlite3_column_bytes(s, i)))
             : std::string();
}

// Zeilenweise Schritt mit Fehlerpruefung. true = Zeile vorhanden, false = fertig oder Fehler (err gesetzt).
bool stepRow(sqlite3_stmt* s, sqlite3* db, std::string& err)
{
    const int rc = sqlite3_step(s);
    if (rc == SQLITE_ROW) return true;
    if (rc != SQLITE_DONE) err = std::string("SQLite: ") + sqlite3_errmsg(db);
    return false;
}

bool stepDone(sqlite3_stmt* s, sqlite3* db, std::string& err)
{
    const int rc = sqlite3_step(s);
    sqlite3_reset(s);
    if (rc != SQLITE_DONE) {
        err = std::string("SQLite: ") + sqlite3_errmsg(db);
        return false;
    }
    return true;
}

// ---- Chunk-Verzeichnis -------------------------------------------------------------------
struct ChunkMeta {
    size_t   datasetIdx = 0;
    int      seq = 0;
    int64_t  pointCount = 0;
    int      lod = 0;
    int      flags = 0;
    double   origin[3] = {};
    double   bmin[3] = {};
    double   bmax[3] = {};
    uint64_t offset = 0;
    uint64_t size = 0;
};

uint64_t blockSize(uint64_t n, int flags)
{
    uint64_t s = n * 12;                       // xyz als 3 x float
    if (flags & kFlagStation) s += n * 4;
    if (flags & kFlagRgb) s += n * 3;
    if (flags & kFlagIntensity) s += n * 4;
    return s;
}

// ID-Listen (ohne Komma in den IDs) als ein Meta-Eintrag.
std::string joinIds(const std::vector<std::string>& ids)
{
    std::string out;
    for (const std::string& id : ids) {
        if (!out.empty())
            out += ',';
        out += id;
    }
    return out;
}

std::vector<std::string> splitIds(const std::string& text)
{
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= text.size()) {
        const size_t e = text.find(',', pos);
        const std::string part = text.substr(pos, e == std::string::npos ? std::string::npos : e - pos);
        if (!part.empty())
            out.push_back(part);
        if (e == std::string::npos)
            break;
        pos = e + 1;
    }
    return out;
}

std::string randomId()
{
    static const char hex[] = "0123456789abcdef";
    std::random_device rd;
    std::mt19937_64 gen((static_cast<uint64_t>(rd()) << 32) ^ rd());
    std::string id;
    for (size_t i = 0; i < kIdLen; ++i) id.push_back(hex[gen() & 15]);
    return id;
}

fs::path withSuffix(fs::path p, const char* suffix)
{
    p += suffix;
    return p;
}

void report(core::ProgressSink* p, uint64_t done, uint64_t total)
{
    if (p) p->report(total ? static_cast<int>(100.0 * static_cast<double>(done) / static_cast<double>(total)) : 100);
}

template <class T>
void writeVec(std::ofstream& out, const std::vector<T>& v)
{
    if (!v.empty())
        out.write(reinterpret_cast<const char*>(v.data()), static_cast<std::streamsize>(v.size() * sizeof(T)));
}

template <class T>
bool readVec(std::ifstream& in, std::vector<T>& v, size_t count)
{
    v.resize(count);
    if (count == 0) return true;
    in.read(reinterpret_cast<char*>(v.data()), static_cast<std::streamsize>(count * sizeof(T)));
    return static_cast<size_t>(in.gcount()) == count * sizeof(T);
}

// ---- Schreiben ---------------------------------------------------------------------------
bool writeImpl(const ProjectData& d, const fs::path& projectFile, std::string& err, core::ProgressSink* progress)
{
    const fs::path dataFinal = ProjectStore::dataFileFor(projectFile);
    const fs::path dataTmp = withSuffix(dataFinal, ".tmp");
    const fs::path dbTmp = withSuffix(projectFile, ".tmp");
    std::error_code ec;
    fs::remove(dataTmp, ec);
    fs::remove(dbTmp, ec);
    const auto cleanup = [&] { std::error_code e; fs::remove(dataTmp, e); fs::remove(dbTmp, e); };

    // 1. Datendatei
    const std::string dataId = randomId();
    std::vector<ChunkMeta> metas;
    uint64_t total = 0;
    for (const auto& ds : d.datasets)
        for (const auto& c : ds.chunks)
            if (c) total += blockSize(c->pointCount(), kFlagRgb | kFlagIntensity | kFlagStation);
    {
        std::ofstream out(dataTmp, std::ios::binary | std::ios::trunc);
        if (!out) { err = "Datendatei kann nicht angelegt werden: " + utf8(dataTmp); return false; }
        out.write(kMagic, sizeof(kMagic));
        out.write(dataId.data(), static_cast<std::streamsize>(kIdLen));
        uint64_t offset = kHeaderLen;
        uint64_t done = 0;
        for (size_t di = 0; di < d.datasets.size(); ++di) {
            int seq = 0;
            for (const auto& cp : d.datasets[di].chunks) {
                if (!cp) continue;
                if (progress && progress->isCancelled()) { cleanup(); err = "Abgebrochen."; return false; }
                const core::PointCloudChunk& c = *cp;
                const size_t n = c.pointCount();
                const bool okSizes = c.xyz.size() == n * 3
                    && (c.stationIdx.empty() || c.stationIdx.size() == n)
                    && (c.rgb.empty() || c.rgb.size() == n * 3)
                    && (c.intensity.empty() || c.intensity.size() == n);
                if (!okSizes) { cleanup(); err = "Interner Fehler: Chunk ist in sich nicht stimmig."; return false; }
                ChunkMeta m;
                m.datasetIdx = di;
                m.seq = seq++;
                m.pointCount = static_cast<int64_t>(n);
                m.lod = c.lodLevel;
                m.flags = (c.rgb.empty() ? 0 : kFlagRgb) | (c.intensity.empty() ? 0 : kFlagIntensity)
                        | (c.stationIdx.empty() ? 0 : kFlagStation);
                for (int k = 0; k < 3; ++k) {
                    m.origin[k] = c.origin[k];
                    m.bmin[k] = c.bounds.min[k];
                    m.bmax[k] = c.bounds.max[k];
                }
                m.offset = offset;
                m.size = blockSize(n, m.flags);
                writeVec(out, c.xyz);
                writeVec(out, c.stationIdx);
                writeVec(out, c.rgb);
                writeVec(out, c.intensity);
                if (!out) { cleanup(); err = "Schreibfehler in der Datendatei (Datenträger voll?)."; return false; }
                offset += m.size;
                done += blockSize(n, kFlagRgb | kFlagIntensity | kFlagStation);
                metas.push_back(m);
                report(progress, done, total);
            }
        }
        out.close();
        if (!out) { cleanup(); err = "Datendatei konnte nicht abgeschlossen werden."; return false; }
    }

    // 2. Projektdatei (SQLite)
    {
        DbPtr db = openDb(dbTmp, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, err);
        if (!db) { cleanup(); return false; }
        sqlite3* h = db.get();
        const char* schema =
            "PRAGMA journal_mode=OFF;"
            "PRAGMA synchronous=OFF;"
            "CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT);"
            "CREATE TABLE stations(idx INTEGER PRIMARY KEY, internal_id TEXT, source_id TEXT, source_name TEXT,"
            "  source_file TEXT, pos_x REAL, pos_y REAL, pos_z REAL, has_position INTEGER,"
            "  r INTEGER, g INTEGER, b INTEGER, visible INTEGER, scan_ids TEXT);"
            "CREATE TABLE datasets(seq INTEGER PRIMARY KEY, id TEXT UNIQUE, source_file TEXT, source_format TEXT,"
            "  point_count INTEGER, display_name TEXT, lod_file TEXT, visible INTEGER);"
            "CREATE TABLE tree_nodes(seq INTEGER PRIMARY KEY, id TEXT, parent_id TEXT, kind INTEGER,"
            "  category INTEGER, name TEXT, object_id TEXT);"
            "CREATE TABLE chunks(id INTEGER PRIMARY KEY, dataset_id TEXT, seq INTEGER, point_count INTEGER,"
            "  lod INTEGER, flags INTEGER, origin_x REAL, origin_y REAL, origin_z REAL,"
            "  min_x REAL, min_y REAL, min_z REAL, max_x REAL, max_y REAL, max_z REAL,"
            "  data_offset INTEGER, data_size INTEGER);"
            "CREATE TABLE transforms(scan_id TEXT PRIMARY KEY, matrix BLOB);"
            "CREATE TABLE views(seq INTEGER PRIMARY KEY, id TEXT, name TEXT,"
            "  x0 REAL, x1 REAL, y0 REAL, y1 REAL, z0 REAL, z1 REAL, yaw REAL DEFAULT 0, grp TEXT DEFAULT '');"
            "CREATE TABLE view_groups(seq INTEGER PRIMARY KEY, id TEXT, name TEXT);"
            "CREATE TABLE panoramas(internal_id TEXT PRIMARY KEY, format TEXT, data BLOB);"
            "CREATE TABLE panoramas_enhanced(internal_id TEXT PRIMARY KEY, format TEXT, data BLOB, info TEXT, shown INTEGER);"
            "CREATE TABLE sections(seq INTEGER PRIMARY KEY, id TEXT, name TEXT, kind INTEGER, z REAL, width REAL, visible INTEGER, has_extent INTEGER DEFAULT 0, x0 REAL DEFAULT 0, x1 REAL DEFAULT 0, y0 REAL DEFAULT 0, y1 REAL DEFAULT 0, cx REAL DEFAULT 0, cy REAL DEFAULT 0, azimuth REAL DEFAULT 0, u0 REAL DEFAULT -5, u1 REAL DEFAULT 5, z0 REAL DEFAULT 0, z1 REAL DEFAULT 3);"
            "CREATE TABLE cad_lines(seq INTEGER PRIMARY KEY, id TEXT, name TEXT, layer TEXT, section TEXT, closed INTEGER, automatic INTEGER, pts BLOB);"
            "CREATE TABLE coordinate_systems(seq INTEGER PRIMARY KEY, id TEXT, name TEXT, ox REAL, oy REAL, oz REAL, yaw REAL, automatic INTEGER DEFAULT 0, pitch REAL DEFAULT 0, roll REAL DEFAULT 0);"
            "CREATE TABLE pano_cache(internal_id TEXT PRIMARY KEY, w INTEGER, h INTEGER, sig TEXT, intensity BLOB, depth BLOB);"
            "CREATE TABLE registrations(scan_id TEXT PRIMARY KEY, base BLOB, model TEXT, params BLOB, grp TEXT, keep_horizontal INTEGER DEFAULT 1);"
            "CREATE TABLE reg_groups(seq INTEGER PRIMARY KEY, id TEXT, name TEXT, model TEXT, params BLOB);"
            "CREATE TABLE detected_targets(seq INTEGER PRIMARY KEY, id TEXT, number TEXT, station TEXT, scan TEXT, template TEXT,"
            "  lx REAL, ly REAL, lz REAL, nx REAL, ny REAL, nz REAL, score REAL, by_points INTEGER, by_camera INTEGER,"
            "  deviation REAL, range REAL, rms REAL, has_plane INTEGER);"
            "CREATE TABLE control_points(seq INTEGER PRIMARY KEY, number TEXT, x REAL, y REAL, z REAL, description TEXT, active INTEGER, role INTEGER DEFAULT 0);"
            "CREATE TABLE excluded_points(seq INTEGER PRIMARY KEY, number TEXT);"
            "CREATE TABLE point_sigma(seq INTEGER PRIMARY KEY, number TEXT, sigma REAL);"
            "CREATE TABLE reports(seq INTEGER PRIMARY KEY, id TEXT, name TEXT, kind TEXT, created TEXT, pdf BLOB);"
            "CREATE TABLE target_templates(seq INTEGER PRIMARY KEY, id TEXT, name TEXT, format TEXT, image BLOB,"
            "  cx REAL, cy REAL, square_px REAL, square_m REAL, has_num INTEGER, nx REAL, ny REAL, nw REAL, nh REAL);"
            "BEGIN;";
        if (!exec(h, schema, err)) { cleanup(); return false; }

        {
            StmtPtr st = prepare(h, "INSERT INTO meta(key,value) VALUES(?,?)", err);
            if (!st) { cleanup(); return false; }
            const std::map<std::string, std::string> meta = {
                {"format_version", std::to_string(ProjectStore::kCurrentFormatVersion)},
                {"project_id", d.projectId}, {"name", d.name}, {"coordinate_system", d.coordinateSystem},
                {"station_counter", std::to_string(d.stationCounter)},
                {"dataset_counter", std::to_string(d.datasetCounter)},
                {"tree_counter", std::to_string(d.treeCounter)},
                {"view_counter", std::to_string(d.viewCounter)},
                {"view_group_counter", std::to_string(d.viewGroupCounter)},
                {"reg_group_counter", std::to_string(d.regGroupCounter)},
                {"template_counter", std::to_string(d.templateCounter)},
                {"target_counter", std::to_string(d.targetCounter)},
                {"report_counter", std::to_string(d.reportCounter)},
                {"section_counter", std::to_string(d.sectionCounter)},
                {"trash_log", d.trashLog},
                {"section_flipped", joinIds(d.flippedSections)},
                {"cad_counter", std::to_string(d.cadCounter)},
                {"cs_counter", std::to_string(d.coordinateSystemCounter)},
                {"cs_active", d.activeCoordinateSystem},
                {"hidden_targets", joinIds(d.hiddenTargets)},
                {"reg_fixed_scans", joinIds(d.regFixedScans)},
                {"reg_fixed_groups", joinIds(d.regFixedGroups)},
                {"data_id", dataId}, {"created_by", "PointForge"}};
            for (const auto& [k, v] : meta) {
                bindText(st.get(), 1, k);
                bindText(st.get(), 2, v);
                if (!stepDone(st.get(), h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO stations(idx,internal_id,source_id,source_name,source_file,"
                                    "pos_x,pos_y,pos_z,has_position,r,g,b,visible,scan_ids)"
                                    " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?)", err);
            if (!st) { cleanup(); return false; }
            int idx = 0;
            for (const StationRecord& s : d.stations) {
                sqlite3_stmt* q = st.get();
                sqlite3_bind_int(q, 1, idx++);
                bindText(q, 2, s.internalId); bindText(q, 3, s.sourceId);
                bindText(q, 4, s.sourceName); bindText(q, 5, s.sourceFile);
                for (int k = 0; k < 3; ++k) sqlite3_bind_double(q, 6 + k, s.position[static_cast<size_t>(k)]);
                sqlite3_bind_int(q, 9, s.hasPosition ? 1 : 0);
                sqlite3_bind_int(q, 10, s.r); sqlite3_bind_int(q, 11, s.g); sqlite3_bind_int(q, 12, s.b);
                sqlite3_bind_int(q, 13, s.visible ? 1 : 0);
                std::string ids;
                for (size_t i = 0; i < s.scanIds.size(); ++i) { if (i) ids += '\n'; ids += s.scanIds[i]; }
                bindText(q, 14, ids);
                if (!stepDone(q, h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO datasets(seq,id,source_file,source_format,point_count,display_name,lod_file,visible)"
                                    " VALUES(?,?,?,?,?,?,?,?)", err);
            if (!st) { cleanup(); return false; }
            int seq = 0;
            for (const DatasetRecord& ds : d.datasets) {
                sqlite3_stmt* q = st.get();
                sqlite3_bind_int(q, 1, seq++);
                bindText(q, 2, ds.id); bindText(q, 3, ds.sourceFile); bindText(q, 4, ds.sourceFormat);
                sqlite3_bind_int64(q, 5, ds.pointCount);
                bindText(q, 6, ds.displayName);
                bindText(q, 7, ds.lodFile);
                sqlite3_bind_int(q, 8, ds.visible ? 1 : 0);
                if (!stepDone(q, h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO tree_nodes(seq,id,parent_id,kind,category,name,object_id)"
                                    " VALUES(?,?,?,?,?,?,?)", err);
            if (!st) { cleanup(); return false; }
            int seq = 0;
            for (const TreeNodeRecord& n : d.tree) {
                sqlite3_stmt* q = st.get();
                sqlite3_bind_int(q, 1, seq++);
                bindText(q, 2, n.id); bindText(q, 3, n.parentId);
                sqlite3_bind_int(q, 4, n.kind); sqlite3_bind_int(q, 5, n.category);
                bindText(q, 6, n.name); bindText(q, 7, n.objectId);
                if (!stepDone(q, h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO views(seq,id,name,x0,x1,y0,y1,z0,z1,yaw,grp) VALUES(?,?,?,?,?,?,?,?,?,?,?)", err);
            if (!st) { cleanup(); return false; }
            int seq = 0;
            for (const ViewRecord& v : d.views) {
                sqlite3_stmt* q = st.get();
                sqlite3_bind_int(q, 1, seq++);
                bindText(q, 2, v.id); bindText(q, 3, v.name);
                for (int k = 0; k < 6; ++k)
                    sqlite3_bind_double(q, 4 + k, v.box[static_cast<size_t>(k)]);
                sqlite3_bind_double(q, 10, v.yaw);
                bindText(q, 11, v.group);
                if (!stepDone(q, h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO view_groups(seq,id,name) VALUES(?,?,?)", err);
            if (!st) { cleanup(); return false; }
            int seq = 0;
            for (const ViewGroupRecord& g : d.viewGroups) {
                sqlite3_stmt* q = st.get();
                sqlite3_bind_int(q, 1, seq++);
                bindText(q, 2, g.id); bindText(q, 3, g.name);
                if (!stepDone(q, h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO chunks(dataset_id,seq,point_count,lod,flags,origin_x,origin_y,origin_z,"
                                    "min_x,min_y,min_z,max_x,max_y,max_z,data_offset,data_size)"
                                    " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)", err);
            if (!st) { cleanup(); return false; }
            for (const ChunkMeta& m : metas) {
                sqlite3_stmt* q = st.get();
                bindText(q, 1, d.datasets[m.datasetIdx].id);
                sqlite3_bind_int(q, 2, m.seq);
                sqlite3_bind_int64(q, 3, m.pointCount);
                sqlite3_bind_int(q, 4, m.lod);
                sqlite3_bind_int(q, 5, m.flags);
                for (int k = 0; k < 3; ++k) {
                    sqlite3_bind_double(q, 6 + k, m.origin[k]);
                    sqlite3_bind_double(q, 9 + k, m.bmin[k]);
                    sqlite3_bind_double(q, 12 + k, m.bmax[k]);
                }
                sqlite3_bind_int64(q, 15, static_cast<sqlite3_int64>(m.offset));
                sqlite3_bind_int64(q, 16, static_cast<sqlite3_int64>(m.size));
                if (!stepDone(q, h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO transforms(scan_id,matrix) VALUES(?,?)", err);
            if (!st) { cleanup(); return false; }
            for (const TransformRecord& t : d.transforms) {
                bindText(st.get(), 1, t.scanId);
                sqlite3_bind_blob(st.get(), 2, t.matrix.data(), static_cast<int>(sizeof(double) * 16), SQLITE_TRANSIENT);
                if (!stepDone(st.get(), h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO registrations(scan_id,base,model,params,grp,keep_horizontal) VALUES(?,?,?,?,?,?)", err);
            if (!st) { cleanup(); return false; }
            for (const RegistrationRecord& r : d.regScans) {
                sqlite3_stmt* q = st.get();
                bindText(q, 1, r.scanId);
                sqlite3_bind_blob(q, 2, r.base.data(), static_cast<int>(sizeof(double) * 16), SQLITE_TRANSIENT);
                bindText(q, 3, r.model);
                sqlite3_bind_blob(q, 4, r.params.data(), static_cast<int>(sizeof(double) * r.params.size()), SQLITE_TRANSIENT);
                bindText(q, 5, r.group);
                sqlite3_bind_int(q, 6, r.keepHorizontal ? 1 : 0);
                if (!stepDone(q, h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO reg_groups(seq,id,name,model,params) VALUES(?,?,?,?,?)", err);
            if (!st) { cleanup(); return false; }
            int seq = 0;
            for (const RegistrationGroupRecord& g : d.regGroups) {
                sqlite3_stmt* q = st.get();
                sqlite3_bind_int(q, 1, seq++);
                bindText(q, 2, g.id); bindText(q, 3, g.name); bindText(q, 4, g.model);
                sqlite3_bind_blob(q, 5, g.params.data(), static_cast<int>(sizeof(double) * g.params.size()), SQLITE_TRANSIENT);
                if (!stepDone(q, h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO detected_targets(seq,id,number,station,scan,template,lx,ly,lz,nx,ny,nz,score,by_points,by_camera,"
                                    "deviation,range,rms,has_plane) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)", err);
            if (!st) { cleanup(); return false; }
            int seq = 0;
            for (const DetectedTargetRecord& t : d.targets) {
                sqlite3_stmt* q = st.get();
                sqlite3_bind_int(q, 1, seq++);
                bindText(q, 2, t.id); bindText(q, 3, t.number); bindText(q, 4, t.stationId); bindText(q, 5, t.scanId);
                bindText(q, 6, t.templateId);
                for (int k = 0; k < 3; ++k) sqlite3_bind_double(q, 7 + k, t.local[k]);
                for (int k = 0; k < 3; ++k) sqlite3_bind_double(q, 10 + k, t.normal[k]);
                sqlite3_bind_double(q, 13, t.score);
                sqlite3_bind_int(q, 14, t.byPoints ? 1 : 0); sqlite3_bind_int(q, 15, t.byCamera ? 1 : 0);
                sqlite3_bind_double(q, 16, t.deviationM); sqlite3_bind_double(q, 17, t.rangeM); sqlite3_bind_double(q, 18, t.planeRmsM);
                sqlite3_bind_int(q, 19, t.hasPlane ? 1 : 0);
                if (!stepDone(q, h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO control_points(seq,number,x,y,z,description,active,role) VALUES(?,?,?,?,?,?,?,?)", err);
            if (!st) { cleanup(); return false; }
            int seq = 0;
            for (const ControlPointRecord& c : d.controlPoints) {
                sqlite3_stmt* q = st.get();
                sqlite3_bind_int(q, 1, seq++);
                bindText(q, 2, c.number);
                sqlite3_bind_double(q, 3, c.x); sqlite3_bind_double(q, 4, c.y); sqlite3_bind_double(q, 5, c.z);
                bindText(q, 6, c.description);
                sqlite3_bind_int(q, 7, c.active ? 1 : 0);
                sqlite3_bind_int(q, 8, c.role);
                if (!stepDone(q, h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO point_sigma(seq,number,sigma) VALUES(?,?,?)", err);
            if (!st) { cleanup(); return false; }
            int seq = 0;
            for (const auto& s : d.pointSigmas) {
                sqlite3_stmt* q = st.get();
                sqlite3_bind_int(q, 1, seq++);
                bindText(q, 2, s.first);
                sqlite3_bind_double(q, 3, s.second);
                if (!stepDone(q, h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO excluded_points(seq,number) VALUES(?,?)", err);
            if (!st) { cleanup(); return false; }
            int seq = 0;
            for (const std::string& n : d.excludedPoints) {
                sqlite3_stmt* q = st.get();
                sqlite3_bind_int(q, 1, seq++);
                bindText(q, 2, n);
                if (!stepDone(q, h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO reports(seq,id,name,kind,created,pdf) VALUES(?,?,?,?,?,?)", err);
            if (!st) { cleanup(); return false; }
            int seq = 0;
            for (const ReportRecord& r : d.reports) {
                sqlite3_stmt* q = st.get();
                sqlite3_bind_int(q, 1, seq++);
                bindText(q, 2, r.id); bindText(q, 3, r.name); bindText(q, 4, r.kind); bindText(q, 5, r.created);
                sqlite3_bind_blob64(q, 6, r.pdf.data(), r.pdf.size(), SQLITE_TRANSIENT);
                if (!stepDone(q, h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO target_templates(seq,id,name,format,image,cx,cy,square_px,square_m,has_num,nx,ny,nw,nh)"
                                    " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?)", err);
            if (!st) { cleanup(); return false; }
            int seq = 0;
            for (const TargetTemplateRecord& t : d.templates) {
                sqlite3_stmt* q = st.get();
                sqlite3_bind_int(q, 1, seq++);
                bindText(q, 2, t.id); bindText(q, 3, t.name); bindText(q, 4, t.imageFormat);
                sqlite3_bind_blob64(q, 5, t.image.data(), t.image.size(), SQLITE_TRANSIENT);
                sqlite3_bind_double(q, 6, t.centerX); sqlite3_bind_double(q, 7, t.centerY);
                sqlite3_bind_double(q, 8, t.squarePx); sqlite3_bind_double(q, 9, t.squareM);
                sqlite3_bind_int(q, 10, t.hasNumberRect ? 1 : 0);
                sqlite3_bind_double(q, 11, t.numX); sqlite3_bind_double(q, 12, t.numY);
                sqlite3_bind_double(q, 13, t.numW); sqlite3_bind_double(q, 14, t.numH);
                if (!stepDone(q, h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO panoramas(internal_id,format,data) VALUES(?,?,?)", err);
            if (!st) { cleanup(); return false; }
            for (const StationRecord& s : d.stations) {
                if (s.panorama.empty())
                    continue;
                bindText(st.get(), 1, s.internalId);
                bindText(st.get(), 2, s.panoramaFormat);
                sqlite3_bind_blob64(st.get(), 3, s.panorama.data(), s.panorama.size(), SQLITE_TRANSIENT);
                if (!stepDone(st.get(), h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO panoramas_enhanced(internal_id,format,data,info,shown) VALUES(?,?,?,?,?)", err);
            if (!st) { cleanup(); return false; }
            for (const StationRecord& s : d.stations) {
                if (s.panoramaEnhanced.empty())
                    continue;
                bindText(st.get(), 1, s.internalId);
                bindText(st.get(), 2, s.panoramaEnhancedFormat);
                sqlite3_bind_blob64(st.get(), 3, s.panoramaEnhanced.data(), s.panoramaEnhanced.size(), SQLITE_TRANSIENT);
                bindText(st.get(), 4, s.panoramaEnhancedInfo);
                sqlite3_bind_int(st.get(), 5, s.panoramaShown);
                if (!stepDone(st.get(), h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO sections(seq,id,name,kind,z,width,visible,has_extent,x0,x1,y0,y1,cx,cy,azimuth,u0,u1,z0,z1) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)", err);
            if (!st) { cleanup(); return false; }
            int seq = 0;
            for (const SectionRecord& r : d.sections) {
                sqlite3_bind_int(st.get(), 1, seq++);
                bindText(st.get(), 2, r.id);
                bindText(st.get(), 3, r.name);
                sqlite3_bind_int(st.get(), 4, r.kind);
                sqlite3_bind_double(st.get(), 5, r.z);
                sqlite3_bind_double(st.get(), 6, r.width);
                sqlite3_bind_int(st.get(), 7, r.visible ? 1 : 0);
                sqlite3_bind_int(st.get(), 8, r.hasExtent ? 1 : 0);
                sqlite3_bind_double(st.get(), 9, r.x0); sqlite3_bind_double(st.get(), 10, r.x1);
                sqlite3_bind_double(st.get(), 11, r.y0); sqlite3_bind_double(st.get(), 12, r.y1);
                sqlite3_bind_double(st.get(), 13, r.cx); sqlite3_bind_double(st.get(), 14, r.cy); sqlite3_bind_double(st.get(), 15, r.azimuth);
                sqlite3_bind_double(st.get(), 16, r.u0); sqlite3_bind_double(st.get(), 17, r.u1);
                sqlite3_bind_double(st.get(), 18, r.z0); sqlite3_bind_double(st.get(), 19, r.z1);
                if (!stepDone(st.get(), h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO cad_lines(seq,id,name,layer,section,closed,automatic,pts) VALUES(?,?,?,?,?,?,?,?)", err);
            if (!st) { cleanup(); return false; }
            int seq = 0;
            for (const CadLineRecord& r : d.cadLines) {
                sqlite3_bind_int(st.get(), 1, seq++);
                bindText(st.get(), 2, r.id);
                bindText(st.get(), 3, r.name);
                bindText(st.get(), 4, r.layer);
                bindText(st.get(), 5, r.sectionId);
                sqlite3_bind_int(st.get(), 6, r.closed ? 1 : 0);
                sqlite3_bind_int(st.get(), 7, r.automatic ? 1 : 0);
                sqlite3_bind_blob(st.get(), 8, r.pts.data(), static_cast<int>(r.pts.size() * sizeof(double)), SQLITE_TRANSIENT);
                if (!stepDone(st.get(), h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO coordinate_systems(seq,id,name,ox,oy,oz,yaw,automatic,pitch,roll) VALUES(?,?,?,?,?,?,?,?,?,?)", err);
            if (!st) { cleanup(); return false; }
            int seq = 0;
            for (const CoordinateSystemRecord& r : d.coordinateSystems) {
                sqlite3_bind_int(st.get(), 1, seq++);
                bindText(st.get(), 2, r.id);
                bindText(st.get(), 3, r.name);
                sqlite3_bind_double(st.get(), 4, r.ox); sqlite3_bind_double(st.get(), 5, r.oy); sqlite3_bind_double(st.get(), 6, r.oz);
                sqlite3_bind_double(st.get(), 7, r.yawDeg);
                sqlite3_bind_int(st.get(), 8, r.automatic ? 1 : 0);
                sqlite3_bind_double(st.get(), 9, r.pitchDeg); sqlite3_bind_double(st.get(), 10, r.rollDeg);
                if (!stepDone(st.get(), h, err)) { cleanup(); return false; }
            }
        }
        {
            StmtPtr st = prepare(h, "INSERT INTO pano_cache(internal_id,w,h,sig,intensity,depth) VALUES(?,?,?,?,?,?)", err);
            if (!st) { cleanup(); return false; }
            for (const StationRecord& s : d.stations) {
                if (s.panoCacheDepth.empty())
                    continue;
                bindText(st.get(), 1, s.internalId);
                sqlite3_bind_int(st.get(), 2, s.panoCacheW);
                sqlite3_bind_int(st.get(), 3, s.panoCacheH);
                bindText(st.get(), 4, s.panoCacheSig);
                sqlite3_bind_blob64(st.get(), 5, s.panoCacheIntensity.data(), s.panoCacheIntensity.size(), SQLITE_TRANSIENT);
                sqlite3_bind_blob64(st.get(), 6, s.panoCacheDepth.data(), s.panoCacheDepth.size(), SQLITE_TRANSIENT);
                if (!stepDone(st.get(), h, err)) { cleanup(); return false; }
            }
        }
        if (!exec(h, "COMMIT;", err)) { cleanup(); return false; }
    }  // DbPtr schliesst die Datei

    // 3. Ersetzen. Erst die Daten, dann die Projektdatei. Beide tragen dieselbe data_id.
    fs::rename(dataTmp, dataFinal, ec);
    if (ec) { cleanup(); err = "Datendatei kann nicht ersetzt werden: " + ec.message(); return false; }
    fs::rename(dbTmp, projectFile, ec);
    if (ec) { cleanup(); err = "Projektdatei kann nicht ersetzt werden: " + ec.message(); return false; }
    if (progress) progress->report(100);
    return true;
}

// ---- Lesen -------------------------------------------------------------------------------
bool readImpl(const fs::path& projectFile, ProjectData& out, std::string& err, core::ProgressSink* progress)
{
    std::error_code ec;
    if (!fs::exists(projectFile, ec)) { err = "Die Projektdatei existiert nicht."; return false; }
    DbPtr db = openDb(projectFile, SQLITE_OPEN_READONLY, err);
    if (!db) return false;
    sqlite3* h = db.get();

    ProjectData d;
    std::map<std::string, std::string> meta;
    {
        StmtPtr st = prepare(h, "SELECT key,value FROM meta", err);
        if (!st) { err = "Keine PointForge-Projektdatei."; return false; }
        while (stepRow(st.get(), h, err)) meta[colText(st.get(), 0)] = colText(st.get(), 1);
        if (!err.empty()) { err = "Keine PointForge-Projektdatei."; return false; }
    }
    if (!meta.count("format_version") || !meta.count("data_id")) { err = "Keine PointForge-Projektdatei."; return false; }
    try {
        d.formatVersion = std::stoi(meta["format_version"]);
        d.stationCounter = meta.count("station_counter") ? std::stoi(meta["station_counter"]) : 0;
        d.datasetCounter = meta.count("dataset_counter") ? std::stoi(meta["dataset_counter"]) : 0;
        d.treeCounter = meta.count("tree_counter") ? std::stoi(meta["tree_counter"]) : 0;
        d.viewCounter = meta.count("view_counter") ? std::stoi(meta["view_counter"]) : 0;
        d.viewGroupCounter = meta.count("view_group_counter") ? std::stoi(meta["view_group_counter"]) : 0;
        d.regGroupCounter = meta.count("reg_group_counter") ? std::stoi(meta["reg_group_counter"]) : 0;
        d.hiddenTargets = splitIds(meta.count("hidden_targets") ? meta["hidden_targets"] : std::string());
        d.targetCounter = meta.count("target_counter") ? std::stoi(meta["target_counter"]) : 0;
        d.reportCounter = meta.count("report_counter") ? std::stoi(meta["report_counter"]) : 0;
        d.sectionCounter = meta.count("section_counter") ? std::stoi(meta["section_counter"]) : 0;
        d.trashLog = meta.count("trash_log") ? meta["trash_log"] : std::string();
        d.flippedSections = splitIds(meta.count("section_flipped") ? meta["section_flipped"] : std::string());
        d.cadCounter = meta.count("cad_counter") ? std::stoi(meta["cad_counter"]) : 0;
        d.coordinateSystemCounter = meta.count("cs_counter") ? std::stoi(meta["cs_counter"]) : 0;
        d.activeCoordinateSystem = meta.count("cs_active") ? meta["cs_active"] : std::string();
        d.templateCounter = meta.count("template_counter") ? std::stoi(meta["template_counter"]) : 0;
        d.regFixedScans = splitIds(meta.count("reg_fixed_scans") ? meta["reg_fixed_scans"] : std::string());
        d.regFixedGroups = splitIds(meta.count("reg_fixed_groups") ? meta["reg_fixed_groups"] : std::string());
        if (meta.count("reg_reference") && !meta["reg_reference"].empty())      // Zwischenstand: einzelner Referenzscan
            d.regFixedScans.push_back(meta["reg_reference"]);
    } catch (...) { err = "Die Projektdatei ist beschädigt (Metadaten)."; return false; }
    if (d.formatVersion > ProjectStore::kCurrentFormatVersion) {
        err = "Das Projekt wurde mit einer neueren PointForge-Version gespeichert (Format "
            + std::to_string(d.formatVersion) + ").";
        return false;
    }
    if (d.formatVersion < 1) { err = "Die Projektdatei ist beschädigt (Formatversion)."; return false; }
    d.projectId = meta["project_id"];
    d.name = meta["name"];
    d.coordinateSystem = meta["coordinate_system"];

    // Datendatei pruefen
    const fs::path dataFile = ProjectStore::dataFileFor(projectFile);
    std::ifstream in(dataFile, std::ios::binary);
    if (!in) { err = "Die Datendatei fehlt: " + utf8(dataFile.filename()) + " (muss neben der Projektdatei liegen)."; return false; }
    char header[kHeaderLen];
    in.read(header, kHeaderLen);
    if (static_cast<size_t>(in.gcount()) != kHeaderLen || std::memcmp(header, kMagic, sizeof(kMagic)) != 0) {
        err = "Die Datendatei ist keine PointForge-Datendatei.";
        return false;
    }
    if (std::string(header + sizeof(kMagic), kIdLen) != meta["data_id"]) {
        err = "Die Datendatei gehört nicht zu dieser Projektdatei (anderer Speicherstand).";
        return false;
    }
    const uint64_t dataSize = fs::file_size(dataFile, ec);
    if (ec) { err = "Datendatei kann nicht gelesen werden."; return false; }

    {
        StmtPtr st = prepare(h, "SELECT internal_id,source_id,source_name,source_file,pos_x,pos_y,pos_z,has_position,"
                                "r,g,b,visible,scan_ids FROM stations ORDER BY idx", err);
        if (!st) return false;
        while (stepRow(st.get(), h, err)) {
            sqlite3_stmt* q = st.get();
            StationRecord s;
            s.internalId = colText(q, 0); s.sourceId = colText(q, 1);
            s.sourceName = colText(q, 2); s.sourceFile = colText(q, 3);
            for (int k = 0; k < 3; ++k) s.position[static_cast<size_t>(k)] = sqlite3_column_double(q, 4 + k);
            s.hasPosition = sqlite3_column_int(q, 7) != 0;
            s.r = static_cast<uint8_t>(sqlite3_column_int(q, 8));
            s.g = static_cast<uint8_t>(sqlite3_column_int(q, 9));
            s.b = static_cast<uint8_t>(sqlite3_column_int(q, 10));
            s.visible = sqlite3_column_int(q, 11) != 0;
            const std::string ids = colText(q, 12);
            size_t pos = 0;
            while (pos <= ids.size() && !ids.empty()) {
                const size_t nl = ids.find('\n', pos);
                s.scanIds.push_back(ids.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos));
                if (nl == std::string::npos) break;
                pos = nl + 1;
            }
            d.stations.push_back(std::move(s));
        }
        if (!err.empty()) return false;
    }
    std::unordered_map<std::string, size_t> datasetIndex;
    {
        const bool v2 = d.formatVersion >= 2;       // ab Version 2 mit Anzeigename
        const bool v3 = d.formatVersion >= 3;       // ab Version 3 mit Octree-Datei
        const bool v4 = d.formatVersion >= 4;       // ab Version 4 mit Sichtbarkeit
        StmtPtr st = prepare(h, v4 ? "SELECT id,source_file,source_format,point_count,display_name,lod_file,visible FROM datasets ORDER BY seq"
                                   : v3 ? "SELECT id,source_file,source_format,point_count,display_name,lod_file FROM datasets ORDER BY seq"
                                   : v2 ? "SELECT id,source_file,source_format,point_count,display_name FROM datasets ORDER BY seq"
                                        : "SELECT id,source_file,source_format,point_count FROM datasets ORDER BY seq", err);
        if (!st) return false;
        while (stepRow(st.get(), h, err)) {
            DatasetRecord r;
            r.id = colText(st.get(), 0); r.sourceFile = colText(st.get(), 1);
            r.sourceFormat = colText(st.get(), 2); r.pointCount = sqlite3_column_int64(st.get(), 3);
            if (v2) r.displayName = colText(st.get(), 4);
            if (v3) r.lodFile = colText(st.get(), 5);
            if (v4) r.visible = sqlite3_column_int(st.get(), 6) != 0;
            datasetIndex[r.id] = d.datasets.size();
            d.datasets.push_back(std::move(r));
        }
        if (!err.empty()) return false;
    }
    {
        uint64_t total = 0;
        {
            StmtPtr st = prepare(h, "SELECT COALESCE(SUM(data_size),0) FROM chunks", err);
            if (!st) return false;
            if (stepRow(st.get(), h, err)) total = static_cast<uint64_t>(sqlite3_column_int64(st.get(), 0));
            if (!err.empty()) return false;
        }
        StmtPtr st = prepare(h, "SELECT dataset_id,point_count,lod,flags,origin_x,origin_y,origin_z,"
                                "min_x,min_y,min_z,max_x,max_y,max_z,data_offset,data_size"
                                " FROM chunks ORDER BY dataset_id, seq", err);
        if (!st) return false;
        uint64_t done = 0;
        while (stepRow(st.get(), h, err)) {
            sqlite3_stmt* q = st.get();
            if (progress && progress->isCancelled()) { err = "Abgebrochen."; return false; }
            const auto it = datasetIndex.find(colText(q, 0));
            if (it == datasetIndex.end()) { err = "Die Projektdatei ist beschädigt (Chunk ohne Datensatz)."; return false; }
            const int64_t n = sqlite3_column_int64(q, 1);
            const int flags = sqlite3_column_int(q, 3);
            const uint64_t offset = static_cast<uint64_t>(sqlite3_column_int64(q, 13));
            const uint64_t size = static_cast<uint64_t>(sqlite3_column_int64(q, 14));
            if (n < 0 || n > (int64_t{1} << 36) || size != blockSize(static_cast<uint64_t>(n), flags)
                || offset < kHeaderLen || offset + size > dataSize) {
                err = "Die Datendatei ist beschädigt oder unvollständig.";
                return false;
            }
            auto c = std::make_shared<core::PointCloudChunk>();
            c->lodLevel = sqlite3_column_int(q, 2);
            for (int k = 0; k < 3; ++k) {
                c->origin[k] = sqlite3_column_double(q, 4 + k);
                c->bounds.min[k] = sqlite3_column_double(q, 7 + k);
                c->bounds.max[k] = sqlite3_column_double(q, 10 + k);
            }
            const size_t cnt = static_cast<size_t>(n);
            in.clear();
            in.seekg(static_cast<std::streamoff>(offset));
            if (!readVec(in, c->xyz, cnt * 3)
                || !readVec(in, c->stationIdx, (flags & kFlagStation) ? cnt : 0)
                || !readVec(in, c->rgb, (flags & kFlagRgb) ? cnt * 3 : 0)
                || !readVec(in, c->intensity, (flags & kFlagIntensity) ? cnt : 0)) {
                err = "Die Datendatei ist beschädigt oder unvollständig.";
                return false;
            }
            d.datasets[it->second].chunks.push_back(std::move(c));
            done += size;
            report(progress, done, total);
        }
        if (!err.empty()) return false;
    }
    if (d.formatVersion >= 2) {
        StmtPtr st = prepare(h, "SELECT id,parent_id,kind,category,name,object_id FROM tree_nodes ORDER BY seq", err);
        if (!st) return false;
        while (stepRow(st.get(), h, err)) {
            TreeNodeRecord n;
            n.id = colText(st.get(), 0); n.parentId = colText(st.get(), 1);
            n.kind = sqlite3_column_int(st.get(), 2); n.category = sqlite3_column_int(st.get(), 3);
            n.name = colText(st.get(), 4); n.objectId = colText(st.get(), 5);
            d.tree.push_back(std::move(n));
        }
        if (!err.empty()) return false;
    }
    if (d.formatVersion >= 5) {
        StmtPtr st = prepare(h, d.formatVersion >= 7 ? "SELECT id,name,x0,x1,y0,y1,z0,z1,yaw,grp FROM views ORDER BY seq"
                                         : d.formatVersion >= 6 ? "SELECT id,name,x0,x1,y0,y1,z0,z1,yaw,'' FROM views ORDER BY seq"
                                         : "SELECT id,name,x0,x1,y0,y1,z0,z1,0,'' FROM views ORDER BY seq", err);
        if (!st) return false;
        while (stepRow(st.get(), h, err)) {
            ViewRecord v;
            v.id = colText(st.get(), 0); v.name = colText(st.get(), 1);
            for (int k = 0; k < 6; ++k)
                v.box[static_cast<size_t>(k)] = sqlite3_column_double(st.get(), 2 + k);
            v.yaw = sqlite3_column_double(st.get(), 8);
            v.group = colText(st.get(), 9);
            d.views.push_back(std::move(v));
        }
        if (!err.empty()) return false;
    }
    if (d.formatVersion >= 7) {
        StmtPtr st = prepare(h, "SELECT id,name FROM view_groups ORDER BY seq", err);
        if (!st) return false;
        while (stepRow(st.get(), h, err)) {
            ViewGroupRecord g;
            g.id = colText(st.get(), 0); g.name = colText(st.get(), 1);
            d.viewGroups.push_back(std::move(g));
        }
        if (!err.empty()) return false;
    }
    if (d.formatVersion >= 9) {
        auto readDoubles = [](sqlite3_stmt* q, int col) {
            std::vector<double> v;
            const int n = sqlite3_column_bytes(q, col) / static_cast<int>(sizeof(double));
            if (n > 0) {
                v.resize(static_cast<size_t>(n));
                std::memcpy(v.data(), sqlite3_column_blob(q, col), sizeof(double) * static_cast<size_t>(n));
            }
            return v;
        };
        StmtPtr rs = prepare(h, d.formatVersion >= 10 ? "SELECT scan_id,base,model,params,grp,keep_horizontal FROM registrations"
                                                      : "SELECT scan_id,base,model,params,grp,1 FROM registrations", err);
        if (!rs) return false;
        while (stepRow(rs.get(), h, err)) {
            if (sqlite3_column_bytes(rs.get(), 1) != static_cast<int>(sizeof(double) * 16)) {
                err = "Die Projektdatei ist beschädigt (Registrierung).";
                return false;
            }
            RegistrationRecord r;
            r.scanId = colText(rs.get(), 0);
            std::memcpy(r.base.data(), sqlite3_column_blob(rs.get(), 1), sizeof(double) * 16);
            r.model = colText(rs.get(), 2);
            r.params = readDoubles(rs.get(), 3);
            r.group = colText(rs.get(), 4);
            r.keepHorizontal = sqlite3_column_int(rs.get(), 5) != 0;
            d.regScans.push_back(std::move(r));
        }
        if (!err.empty()) return false;
        StmtPtr gs = prepare(h, "SELECT id,name,model,params FROM reg_groups ORDER BY seq", err);
        if (!gs) return false;
        while (stepRow(gs.get(), h, err)) {
            RegistrationGroupRecord g;
            g.id = colText(gs.get(), 0); g.name = colText(gs.get(), 1); g.model = colText(gs.get(), 2);
            g.params = readDoubles(gs.get(), 3);
            d.regGroups.push_back(std::move(g));
        }
        if (!err.empty()) return false;
    }
    if (d.formatVersion >= 12) {
        StmtPtr ds = prepare(h, "SELECT id,number,station,scan,template,lx,ly,lz,nx,ny,nz,score,by_points,by_camera,deviation,range,rms,has_plane"
                                " FROM detected_targets ORDER BY seq", err);
        if (!ds) return false;
        while (stepRow(ds.get(), h, err)) {
            DetectedTargetRecord t;
            t.id = colText(ds.get(), 0); t.number = colText(ds.get(), 1); t.stationId = colText(ds.get(), 2);
            t.scanId = colText(ds.get(), 3); t.templateId = colText(ds.get(), 4);
            for (int k = 0; k < 3; ++k) t.local[k] = sqlite3_column_double(ds.get(), 5 + k);
            for (int k = 0; k < 3; ++k) t.normal[k] = sqlite3_column_double(ds.get(), 8 + k);
            t.score = sqlite3_column_double(ds.get(), 11);
            t.byPoints = sqlite3_column_int(ds.get(), 12) != 0; t.byCamera = sqlite3_column_int(ds.get(), 13) != 0;
            t.deviationM = sqlite3_column_double(ds.get(), 14); t.rangeM = sqlite3_column_double(ds.get(), 15);
            t.planeRmsM = sqlite3_column_double(ds.get(), 16);
            t.hasPlane = sqlite3_column_int(ds.get(), 17) != 0;
            d.targets.push_back(std::move(t));
        }
        if (!err.empty()) return false;
    }
    if (d.formatVersion >= 14) {
        const bool hasRole = d.formatVersion >= 15;
        StmtPtr cs = prepare(h, hasRole ? "SELECT number,x,y,z,description,active,role FROM control_points ORDER BY seq"
                                        : "SELECT number,x,y,z,description,active FROM control_points ORDER BY seq", err);
        if (!cs) return false;
        while (stepRow(cs.get(), h, err)) {
            ControlPointRecord c;
            c.number = colText(cs.get(), 0);
            c.x = sqlite3_column_double(cs.get(), 1); c.y = sqlite3_column_double(cs.get(), 2); c.z = sqlite3_column_double(cs.get(), 3);
            c.description = colText(cs.get(), 4);
            c.active = sqlite3_column_int(cs.get(), 5) != 0;
            if (hasRole)
                c.role = sqlite3_column_int(cs.get(), 6);
            d.controlPoints.push_back(std::move(c));
        }
        if (!err.empty()) return false;
    }
    if (d.formatVersion >= 15) {
        StmtPtr es = prepare(h, "SELECT number FROM excluded_points ORDER BY seq", err);
        if (!es) return false;
        while (stepRow(es.get(), h, err))
            d.excludedPoints.push_back(colText(es.get(), 0));
        if (!err.empty()) return false;
        StmtPtr ss = prepare(h, "SELECT number,sigma FROM point_sigma ORDER BY seq", err);
        if (!ss) return false;
        while (stepRow(ss.get(), h, err))
            d.pointSigmas.emplace_back(colText(ss.get(), 0), sqlite3_column_double(ss.get(), 1));
        if (!err.empty()) return false;
    }
    if (d.formatVersion >= 15) {
        StmtPtr rs = prepare(h, "SELECT id,name,kind,created,pdf FROM reports ORDER BY seq", err);
        if (!rs) return false;
        while (stepRow(rs.get(), h, err)) {
            ReportRecord r;
            r.id = colText(rs.get(), 0); r.name = colText(rs.get(), 1); r.kind = colText(rs.get(), 2); r.created = colText(rs.get(), 3);
            const auto* p = static_cast<const uint8_t*>(sqlite3_column_blob(rs.get(), 4));
            const int n = sqlite3_column_bytes(rs.get(), 4);
            if (p && n > 0)
                r.pdf.assign(p, p + n);
            d.reports.push_back(std::move(r));
        }
        if (!err.empty()) return false;
    }
    if (d.formatVersion >= 11) {
        StmtPtr ts = prepare(h, "SELECT id,name,format,image,cx,cy,square_px,square_m,has_num,nx,ny,nw,nh FROM target_templates ORDER BY seq", err);
        if (!ts) return false;
        while (stepRow(ts.get(), h, err)) {
            TargetTemplateRecord t;
            t.id = colText(ts.get(), 0); t.name = colText(ts.get(), 1); t.imageFormat = colText(ts.get(), 2);
            const auto* p = static_cast<const uint8_t*>(sqlite3_column_blob(ts.get(), 3));
            const int n = sqlite3_column_bytes(ts.get(), 3);
            if (p && n > 0)
                t.image.assign(p, p + n);
            t.centerX = sqlite3_column_double(ts.get(), 4); t.centerY = sqlite3_column_double(ts.get(), 5);
            t.squarePx = sqlite3_column_double(ts.get(), 6); t.squareM = sqlite3_column_double(ts.get(), 7);
            t.hasNumberRect = sqlite3_column_int(ts.get(), 8) != 0;
            t.numX = sqlite3_column_double(ts.get(), 9); t.numY = sqlite3_column_double(ts.get(), 10);
            t.numW = sqlite3_column_double(ts.get(), 11); t.numH = sqlite3_column_double(ts.get(), 12);
            d.templates.push_back(std::move(t));
        }
        if (!err.empty()) return false;
    }
    {
        if (d.formatVersion >= 8) {
            StmtPtr ps = prepare(h, "SELECT internal_id,format,data FROM panoramas", err);
            if (!ps) return false;
            while (stepRow(ps.get(), h, err)) {
                const std::string id = colText(ps.get(), 0);
                for (StationRecord& s : d.stations) {
                    if (s.internalId != id)
                        continue;
                    s.panoramaFormat = colText(ps.get(), 1);
                    const auto* p = static_cast<const uint8_t*>(sqlite3_column_blob(ps.get(), 2));
                    const int n = sqlite3_column_bytes(ps.get(), 2);
                    if (p && n > 0)
                        s.panorama.assign(p, p + n);
                    break;
                }
            }
            if (!err.empty()) return false;
        }
        if (d.formatVersion >= 13) {
            StmtPtr ps = prepare(h, "SELECT internal_id,format,data,info,shown FROM panoramas_enhanced", err);
            if (!ps) return false;
            while (stepRow(ps.get(), h, err)) {
                const std::string id = colText(ps.get(), 0);
                for (StationRecord& s : d.stations) {
                    if (s.internalId != id)
                        continue;
                    s.panoramaEnhancedFormat = colText(ps.get(), 1);
                    const auto* p = static_cast<const uint8_t*>(sqlite3_column_blob(ps.get(), 2));
                    const int n = sqlite3_column_bytes(ps.get(), 2);
                    if (p && n > 0)
                        s.panoramaEnhanced.assign(p, p + n);
                    s.panoramaEnhancedInfo = colText(ps.get(), 3);
                    s.panoramaShown = sqlite3_column_int(ps.get(), 4);
                    break;
                }
            }
            if (!err.empty()) return false;
        }
        if (d.formatVersion >= 17) {
            StmtPtr ss = prepare(h, d.formatVersion >= 19 ? "SELECT id,name,kind,z,width,visible,has_extent,x0,x1,y0,y1,cx,cy,azimuth,u0,u1,z0,z1 FROM sections ORDER BY seq"
                                         : d.formatVersion >= 18 ? "SELECT id,name,kind,z,width,visible,has_extent,x0,x1,y0,y1,0,0,0,-5,5,0,3 FROM sections ORDER BY seq"
                                         : "SELECT id,name,kind,z,width,visible,0,0,0,0,0,0,0,0,-5,5,0,3 FROM sections ORDER BY seq", err);
            if (!ss) return false;
            while (stepRow(ss.get(), h, err)) {
                SectionRecord r;
                r.id = colText(ss.get(), 0);
                r.name = colText(ss.get(), 1);
                r.kind = sqlite3_column_int(ss.get(), 2);
                r.z = sqlite3_column_double(ss.get(), 3);
                r.width = sqlite3_column_double(ss.get(), 4);
                r.visible = sqlite3_column_int(ss.get(), 5) != 0;
                r.hasExtent = sqlite3_column_int(ss.get(), 6) != 0;
                r.x0 = sqlite3_column_double(ss.get(), 7); r.x1 = sqlite3_column_double(ss.get(), 8);
                r.y0 = sqlite3_column_double(ss.get(), 9); r.y1 = sqlite3_column_double(ss.get(), 10);
                r.cx = sqlite3_column_double(ss.get(), 11); r.cy = sqlite3_column_double(ss.get(), 12);
                r.azimuth = sqlite3_column_double(ss.get(), 13);
                r.u0 = sqlite3_column_double(ss.get(), 14); r.u1 = sqlite3_column_double(ss.get(), 15);
                r.z0 = sqlite3_column_double(ss.get(), 16); r.z1 = sqlite3_column_double(ss.get(), 17);
                d.sections.push_back(std::move(r));
            }
            if (!err.empty()) return false;
        }
        if (d.formatVersion >= 22) {
            StmtPtr cl = prepare(h, "SELECT id,name,layer,section,closed,automatic,pts FROM cad_lines ORDER BY seq", err);
            if (!cl) return false;
            while (stepRow(cl.get(), h, err)) {
                CadLineRecord r;
                r.id = colText(cl.get(), 0);
                r.name = colText(cl.get(), 1);
                r.layer = colText(cl.get(), 2);
                r.sectionId = colText(cl.get(), 3);
                r.closed = sqlite3_column_int(cl.get(), 4) != 0;
                r.automatic = sqlite3_column_int(cl.get(), 5) != 0;
                const auto* blob = static_cast<const double*>(sqlite3_column_blob(cl.get(), 6));
                const int bytes = sqlite3_column_bytes(cl.get(), 6);
                if (blob && bytes >= static_cast<int>(sizeof(double)))
                    r.pts.assign(blob, blob + bytes / sizeof(double));
                r.pts.resize(r.pts.size() / 3 * 3);
                d.cadLines.push_back(std::move(r));
            }
            if (!err.empty()) return false;
        }
        if (d.formatVersion >= 20) {
            StmtPtr cs = prepare(h, d.formatVersion >= 21 ? "SELECT id,name,ox,oy,oz,yaw,automatic,pitch,roll FROM coordinate_systems ORDER BY seq" : "SELECT id,name,ox,oy,oz,yaw,automatic,0,0 FROM coordinate_systems ORDER BY seq", err);
            if (!cs) return false;
            while (stepRow(cs.get(), h, err)) {
                CoordinateSystemRecord r;
                r.id = colText(cs.get(), 0);
                r.name = colText(cs.get(), 1);
                r.ox = sqlite3_column_double(cs.get(), 2); r.oy = sqlite3_column_double(cs.get(), 3); r.oz = sqlite3_column_double(cs.get(), 4);
                r.yawDeg = sqlite3_column_double(cs.get(), 5);
                r.automatic = sqlite3_column_int(cs.get(), 6) != 0;
                r.pitchDeg = sqlite3_column_double(cs.get(), 7); r.rollDeg = sqlite3_column_double(cs.get(), 8);
                d.coordinateSystems.push_back(std::move(r));
            }
            if (!err.empty()) return false;
        }
        if (d.formatVersion >= 16) {
            StmtPtr ps = prepare(h, "SELECT internal_id,w,h,sig,intensity,depth FROM pano_cache", err);
            if (!ps) return false;
            while (stepRow(ps.get(), h, err)) {
                const std::string id = colText(ps.get(), 0);
                for (StationRecord& s : d.stations) {
                    if (s.internalId != id)
                        continue;
                    s.panoCacheW = sqlite3_column_int(ps.get(), 1);
                    s.panoCacheH = sqlite3_column_int(ps.get(), 2);
                    s.panoCacheSig = colText(ps.get(), 3);
                    const auto* pi = static_cast<const uint8_t*>(sqlite3_column_blob(ps.get(), 4));
                    const int ni = sqlite3_column_bytes(ps.get(), 4);
                    if (pi && ni > 0)
                        s.panoCacheIntensity.assign(pi, pi + ni);
                    const auto* pd = static_cast<const uint8_t*>(sqlite3_column_blob(ps.get(), 5));
                    const int nd = sqlite3_column_bytes(ps.get(), 5);
                    if (pd && nd > 0)
                        s.panoCacheDepth.assign(pd, pd + nd);
                    break;
                }
            }
            if (!err.empty()) return false;
        }
        StmtPtr st = prepare(h, "SELECT scan_id,matrix FROM transforms", err);
        if (!st) return false;
        while (stepRow(st.get(), h, err)) {
            if (sqlite3_column_bytes(st.get(), 1) != static_cast<int>(sizeof(double) * 16)) {
                err = "Die Projektdatei ist beschädigt (Transformation).";
                return false;
            }
            TransformRecord t;
            t.scanId = colText(st.get(), 0);
            std::memcpy(t.matrix.data(), sqlite3_column_blob(st.get(), 1), sizeof(double) * 16);
            d.transforms.push_back(std::move(t));
        }
        if (!err.empty()) return false;
    }
    out = std::move(d);
    if (progress) progress->report(100);
    return true;
}

}  // namespace

fs::path ProjectStore::dataFileFor(const fs::path& projectFile)
{
    fs::path p = projectFile;
    p.replace_extension(".pcpdata");
    return p;
}

bool ProjectStore::write(const ProjectData& data, const fs::path& projectFile, std::string* error,
                         core::ProgressSink* progress) const
{
    std::string err;
    bool ok = false;
    try {
        ok = writeImpl(data, projectFile, err, progress);
    } catch (const std::exception& e) {
        err = std::string("Unerwarteter Fehler beim Speichern: ") + e.what();
    }
    if (!ok && error) *error = err;
    return ok;
}

bool ProjectStore::read(const fs::path& projectFile, ProjectData& out, std::string* error,
                        core::ProgressSink* progress) const
{
    std::string err;
    bool ok = false;
    try {
        ok = readImpl(projectFile, out, err, progress);
    } catch (const std::exception& e) {
        err = std::string("Unerwarteter Fehler beim Laden: ") + e.what();
    }
    if (!ok && error) *error = err;
    return ok;
}

}  // namespace pc::io
