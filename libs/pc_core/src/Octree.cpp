#include <pc/core/Octree.h>
#include <pc/core/ClipBox.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <list>
#include <queue>
#include <unordered_map>

namespace fs = std::filesystem;

namespace pc::core {

namespace {

constexpr char kMagic[8] = {'P', 'F', 'O', 'C', 'T', '0', '0', '1'};
constexpr uint32_t kVersion = 1;
constexpr size_t kHeaderSize = 128;
constexpr size_t kNodeRecordSize = 72;
constexpr char kClsMagic[8] = {'P', 'F', 'C', 'L', 'S', '0', '0', '1'};
constexpr size_t kClsHeader = 16;
constexpr uint32_t kFlagRgb = 1, kFlagIntensity = 2, kFlagPerPointStation = 4;

// ---- Byte-Puffer (little endian, wie auf allen Zielplattformen) ----------------------------------
class ByteWriter {
public:
    template <class T> void put(T v)
    {
        const auto* p = reinterpret_cast<const char*>(&v);
        m_buf.insert(m_buf.end(), p, p + sizeof(T));
    }
    void pad(size_t total) { if (m_buf.size() < total) m_buf.resize(total, 0); }
    const std::vector<char>& data() const { return m_buf; }
private:
    std::vector<char> m_buf;
};

class ByteReader {
public:
    ByteReader(const char* p, size_t n) : m_p(p), m_n(n) {}
    template <class T> T get()
    {
        T v{};
        if (m_pos + sizeof(T) > m_n) { m_ok = false; return v; }
        std::memcpy(&v, m_p + m_pos, sizeof(T));
        m_pos += sizeof(T);
        return v;
    }
    bool ok() const { return m_ok; }
private:
    const char* m_p;
    size_t m_n, m_pos = 0;
    bool m_ok = true;
};

// ---- gemeinsamer Knoten-Cache -------------------------------------------------------------------
class NodeCache {
public:
    static NodeCache& instance() { static NodeCache c; return c; }

    std::shared_ptr<const PointCloudChunk> get(uint64_t key)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_map.find(key);
        if (it == m_map.end())
            return nullptr;
        m_lru.splice(m_lru.begin(), m_lru, it->second.pos);
        return it->second.chunk;
    }

    void put(uint64_t key, std::shared_ptr<const PointCloudChunk> chunk)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_map.count(key))
            return;
        const size_t bytes = bytesOf(*chunk);
        m_lru.push_front(key);
        m_map[key] = {std::move(chunk), m_lru.begin(), bytes};
        m_used += bytes;
        while (m_used > m_budget && m_lru.size() > 1) {
            const uint64_t victim = m_lru.back();
            auto it = m_map.find(victim);
            m_used -= it->second.bytes;
            m_map.erase(it);
            m_lru.pop_back();
        }
    }

    void dropFile(uint64_t uid)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (auto it = m_map.begin(); it != m_map.end();) {
            if ((it->first >> 32) == uid) {
                m_used -= it->second.bytes;
                m_lru.erase(it->second.pos);
                it = m_map.erase(it);
            } else {
                ++it;
            }
        }
    }

    void setBudget(size_t b) { std::lock_guard<std::mutex> lock(m_mutex); m_budget = b; }
    size_t budget() const { std::lock_guard<std::mutex> lock(m_mutex); return m_budget; }

private:
    static size_t bytesOf(const PointCloudChunk& c)
    {
        return c.xyz.size() * sizeof(float) + c.rgb.size() + c.intensity.size() * sizeof(float)
               + c.stationIdx.size() * sizeof(uint32_t) + 256;
    }
    struct Entry {
        std::shared_ptr<const PointCloudChunk> chunk;
        std::list<uint64_t>::iterator pos;
        size_t bytes = 0;
    };
    mutable std::mutex m_mutex;
    std::list<uint64_t> m_lru;
    std::unordered_map<uint64_t, Entry> m_map;
    size_t m_used = 0;
    size_t m_budget = size_t(512) * 1024 * 1024;
};

std::atomic<uint64_t> g_nextUid{1};

}  // namespace

// ======================================================================================
// OctreeFile
// ======================================================================================

std::shared_ptr<OctreeFile> OctreeFile::open(const fs::path& file, std::string* error, bool temporary)
{
    std::shared_ptr<OctreeFile> f(new OctreeFile());
    f->m_uid = g_nextUid++;
    if (!f->load(file, error))
        return nullptr;
    f->m_temporary = temporary;
    f->openClasses();
    return f;
}

OctreeFile::~OctreeFile()
{
    NodeCache::instance().dropFile(m_uid);
    if (m_in.is_open())
        m_in.close();
    if (m_cls.is_open())
        m_cls.close();
    if (m_temporary) {
        std::error_code ec;
        fs::remove(m_path, ec);
        fs::path cp = m_path;
        cp += ".pfc";
        fs::remove(cp, ec);
    }
}

bool OctreeFile::load(const fs::path& file, std::string* error)
{
    auto fail = [&](const std::string& msg) {
        if (error) *error = msg;
        return false;
    };
    m_in.open(file, std::ios::binary);
    if (!m_in)
        return fail("Octree-Datei kann nicht geöffnet werden: " + file.string());

    std::vector<char> head(kHeaderSize);
    m_in.read(head.data(), static_cast<std::streamsize>(head.size()));
    if (m_in.gcount() != static_cast<std::streamsize>(kHeaderSize) || std::memcmp(head.data(), kMagic, 8) != 0)
        return fail("Keine gültige Octree-Datei: " + file.string());
    ByteReader r(head.data() + 8, head.size() - 8);
    const uint32_t version = r.get<uint32_t>();
    const uint32_t flags = r.get<uint32_t>();
    m_uniformStation = r.get<uint32_t>();
    r.get<uint32_t>();
    for (int k = 0; k < 3; ++k) m_origin[k] = r.get<double>();
    for (int k = 0; k < 3; ++k) m_bmin[static_cast<size_t>(k)] = r.get<double>();
    for (int k = 0; k < 3; ++k) m_bmax[static_cast<size_t>(k)] = r.get<double>();
    m_pointCount = static_cast<int64_t>(r.get<uint64_t>());
    const uint64_t nodeCount = r.get<uint64_t>();
    const uint64_t indexOffset = r.get<uint64_t>();
    m_imin = r.get<float>();
    m_imax = r.get<float>();
    if (!r.ok() || version != kVersion)
        return fail("Octree-Datei hat ein unbekanntes Format (Version " + std::to_string(version) + ").");
    m_hasRgb = (flags & kFlagRgb) != 0;
    m_hasIntensity = (flags & kFlagIntensity) != 0;
    m_perPointStation = (flags & kFlagPerPointStation) != 0;
    if (nodeCount == 0 || nodeCount > 100'000'000ull)
        return fail("Octree-Datei ist beschädigt (Knotenzahl).");

    std::vector<char> idx(static_cast<size_t>(nodeCount) * kNodeRecordSize);
    m_in.seekg(static_cast<std::streamoff>(indexOffset));
    m_in.read(idx.data(), static_cast<std::streamsize>(idx.size()));
    if (m_in.gcount() != static_cast<std::streamsize>(idx.size()))
        return fail("Octree-Datei ist abgeschnitten (Knotenverzeichnis fehlt).");
    m_nodes.resize(static_cast<size_t>(nodeCount));
    ByteReader ir(idx.data(), idx.size());
    for (OctreeNodeInfo& n : m_nodes) {
        n.parent = ir.get<int32_t>();
        for (int c = 0; c < 8; ++c) n.children[c] = ir.get<int32_t>();
        n.level = ir.get<uint32_t>();
        for (int k = 0; k < 3; ++k) n.center[k] = ir.get<float>();
        n.half = ir.get<float>();
        n.spacing = ir.get<float>();
        n.pointCount = ir.get<uint32_t>();
        n.offset = ir.get<uint64_t>();
    }
    m_in.clear();
    m_path = file;
    return true;
}

std::shared_ptr<OctreeFile> OctreeFile::openReader(std::string* error) const
{
    auto f = OctreeFile::open(path(), error, /*temporary=*/false);
    if (f && !f->m_perPointStation)
        f->m_uniformStation = m_uniformStation;
    return f;
}

fs::path OctreeFile::path() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_path;
}

std::shared_ptr<const PointCloudChunk> OctreeFile::readNode(uint32_t nodeId, bool cache)
{
    if (nodeId >= m_nodes.size())
        return nullptr;
    const uint64_t key = (m_uid << 32) | nodeId;
    if (auto hit = NodeCache::instance().get(key))
        return hit;

    const OctreeNodeInfo& info = m_nodes[nodeId];
    const size_t n = info.pointCount;
    auto chunk = std::make_shared<PointCloudChunk>();
    chunk->origin = m_origin;
    chunk->xyz.resize(n * 3);
    if (m_hasRgb) chunk->rgb.resize(n * 3);
    if (m_hasIntensity) chunk->intensity.resize(n);
    chunk->stationIdx.assign(n, m_uniformStation);
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_in.clear();
        m_in.seekg(static_cast<std::streamoff>(info.offset));
        auto rd = [&](void* dst, size_t bytes) {
            if (bytes == 0) return true;
            m_in.read(static_cast<char*>(dst), static_cast<std::streamsize>(bytes));
            return m_in.gcount() == static_cast<std::streamsize>(bytes);
        };
        bool ok = rd(chunk->xyz.data(), n * 3 * sizeof(float));
        if (ok && m_hasRgb) ok = rd(chunk->rgb.data(), n * 3);
        if (ok && m_hasIntensity) ok = rd(chunk->intensity.data(), n * sizeof(float));
        if (ok && m_perPointStation) ok = rd(chunk->stationIdx.data(), n * sizeof(uint32_t));
        if (!ok)
            return nullptr;
    }
    for (int k = 0; k < 3; ++k) {
        chunk->bounds.min[k] = info.center[k] - info.half;
        chunk->bounds.max[k] = info.center[k] + info.half;
    }
    chunk->lodLevel = static_cast<int>(info.level);
    std::shared_ptr<const PointCloudChunk> result = chunk;
    if (cache)
        NodeCache::instance().put(key, result);
    return result;
}

bool OctreeFile::relocate(const fs::path& newPath, std::string* error)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::ifstream next(newPath, std::ios::binary);
    char magic[8] = {};
    if (!next || !next.read(magic, 8) || std::memcmp(magic, kMagic, 8) != 0) {
        if (error) *error = "Neue Octree-Datei nicht lesbar: " + newPath.string();
        return false;
    }
    m_in.close();
    m_in = std::move(next);
    m_path = newPath;
    m_temporary = false;
    openClasses();
    return true;
}

bool OctreeFile::storeAt(const fs::path& target, std::string* error)
{
    auto fail = [&](const std::string& msg) {
        if (error) *error = msg;
        return false;
    };
    std::error_code ec;
    fs::path src;
    bool temp = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        src = m_path;
        temp = m_temporary;
    }
    if (!temp && fs::exists(target, ec) && fs::equivalent(src, target, ec))
        return true;
    fs::create_directories(target.parent_path(), ec);

    if (temp) {
        // Zuerst der schnelle Weg: umbenennen (gleicher Datentraeger). Dazu muss die Datei kurz geschlossen sein.
        std::lock_guard<std::mutex> lock(m_mutex);
        m_in.close();
        std::error_code rec;
        fs::rename(src, target, rec);
        if (!rec) {
            m_in.clear();
            m_in.open(target, std::ios::binary);
            if (!m_in)
                return fail("Octree-Datei nicht lesbar: " + target.string());
            if (m_cls.is_open())
                m_cls.close();
            fs::path scSrc = src, scDst = target;
            scSrc += ".pfc";
            scDst += ".pfc";
            std::error_code sec;
            if (fs::exists(scSrc, sec))
                fs::rename(scSrc, scDst, sec);
            else
                fs::remove(scDst, sec);
            m_path = target;
            m_temporary = false;
            openClasses();
            return true;
        }
        m_in.clear();
        m_in.open(src, std::ios::binary);          // zurueck zur alten Datei, dann kopieren
    }

    // Kopieren ausserhalb der Sperre: die Quelle aendert sich nicht, die Anzeige liest weiter.
    fs::path part = target;
    part += ".part";
    fs::copy_file(src, part, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        fs::remove(part, ec);
        return fail("Octree-Datei konnte nicht kopiert werden (Datenträger voll?): " + target.string());
    }
    std::error_code rec;
    fs::rename(part, target, rec);
    if (rec) {
        fs::remove(part, ec);
        return fail("Octree-Datei konnte nicht abgelegt werden: " + target.string());
    }
    // Zusatzdatei mit den Klassen mitnehmen (oder eine veraltete am Ziel entfernen).
    {
        fs::path scSrc = src, scDst = target;
        scSrc += ".pfc";
        scDst += ".pfc";
        std::error_code sec;
        if (fs::exists(scSrc, sec)) {
            fs::path scPart = scDst;
            scPart += ".part";
            fs::copy_file(scSrc, scPart, fs::copy_options::overwrite_existing, sec);
            if (!sec) {
                std::lock_guard<std::mutex> lock(m_clsMutex);
                if (m_cls.is_open())
                    m_cls.close();
                fs::rename(scPart, scDst, sec);
            }
            if (sec)
                return fail("Klassendatei konnte nicht kopiert werden: " + scDst.string());
        } else {
            std::lock_guard<std::mutex> lock(m_clsMutex);
            if (m_cls.is_open())
                m_cls.close();
            fs::remove(scDst, sec);
        }
    }
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        std::ifstream next(target, std::ios::binary);
        if (!next)
            return fail("Octree-Datei nicht lesbar: " + target.string());
        m_in.close();
        m_in = std::move(next);
        m_path = target;
        m_temporary = false;
        openClasses();
    }
    if (temp) {
        fs::remove(src, ec);
        fs::path scSrc = src;
        scSrc += ".pfc";
        fs::remove(scSrc, ec);
    }
    return true;
}

// ---- Klassen (Zusatzdatei) ------------------------------------------------------------------------

fs::path OctreeFile::classPath() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    fs::path p = m_path;
    p += ".pfc";
    return p;
}

bool OctreeFile::writeClassHeader(std::ostream& out, uint64_t pointCount)
{
    out.write(kClsMagic, 8);
    out.write(reinterpret_cast<const char*>(&pointCount), sizeof(pointCount));
    return static_cast<bool>(out);
}

// Der Aufrufer sorgt dafuer, dass m_path nicht gleichzeitig geaendert wird (open, relocate und storeAt halten m_mutex bzw. sind einzeln).
bool OctreeFile::openClasses()
{
    std::lock_guard<std::mutex> lock(m_clsMutex);
    if (m_cls.is_open())
        m_cls.close();
    m_cls.clear();
    m_clsOffsets.clear();
    m_cntValid = false;
    fs::path cp = m_path;
    cp += ".pfc";
    std::error_code ec;
    if (!fs::exists(cp, ec))
        return false;
    m_cls.open(cp, std::ios::binary);
    char magic[8] = {};
    uint64_t total = 0;
    if (!m_cls || !m_cls.read(magic, 8) || std::memcmp(magic, kClsMagic, 8) != 0 ||
        !m_cls.read(reinterpret_cast<char*>(&total), sizeof(total)) || total != static_cast<uint64_t>(m_pointCount)) {
        m_cls.close();
        return false;
    }
    const auto size = fs::file_size(cp, ec);
    if (ec || size != kClsHeader + total) {
        m_cls.close();
        return false;
    }
    m_clsOffsets.resize(m_nodes.size() + 1);
    uint64_t acc = 0;
    for (size_t i = 0; i < m_nodes.size(); ++i) {
        m_clsOffsets[i] = acc;
        acc += m_nodes[i].pointCount;
    }
    m_clsOffsets[m_nodes.size()] = acc;
    if (acc != total) {            // Knotenverzeichnis und Klassendatei passen nicht zusammen
        m_clsOffsets.clear();
        m_cls.close();
        return false;
    }
    m_cls.clear();
    return true;
}

bool OctreeFile::hasClasses() const
{
    std::lock_guard<std::mutex> lock(m_clsMutex);
    return !m_clsOffsets.empty();
}

std::vector<uint8_t> OctreeFile::readClasses(uint32_t nodeId) const
{
    std::lock_guard<std::mutex> lock(m_clsMutex);
    if (m_clsOffsets.empty() || nodeId >= m_nodes.size())
        return {};
    const size_t n = m_nodes[nodeId].pointCount;
    std::vector<uint8_t> out(n);
    if (n == 0)
        return out;
    m_cls.clear();
    m_cls.seekg(static_cast<std::streamoff>(kClsHeader + m_clsOffsets[nodeId]));
    m_cls.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(n));
    if (m_cls.gcount() != static_cast<std::streamsize>(n))
        return {};
    return out;
}

bool OctreeFile::replaceClasses(const fs::path& tmpFile, std::string* error)
{
    fs::path cp;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        cp = m_path;
    }
    cp += ".pfc";
    {
        std::lock_guard<std::mutex> lock(m_clsMutex);
        if (m_cls.is_open())
            m_cls.close();
        m_clsOffsets.clear();
    }
    std::error_code ec;
    fs::rename(tmpFile, cp, ec);
    if (ec) {
        fs::copy_file(tmpFile, cp, fs::copy_options::overwrite_existing, ec);
        std::error_code rm;
        fs::remove(tmpFile, rm);
    }
    if (ec) {
        if (error) *error = "Klassendatei konnte nicht abgelegt werden: " + cp.string();
        std::lock_guard<std::mutex> lock(m_mutex);
        openClasses();
        return false;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    const bool ok = openClasses();
    if (!ok && error)
        *error = "Klassendatei ist ungueltig: " + cp.string();
    return ok;
}

void OctreeFile::releaseClasses()
{
    std::lock_guard<std::mutex> lock(m_clsMutex);
    if (m_cls.is_open())
        m_cls.close();
    m_clsOffsets.clear();
}

void OctreeFile::classByteCounts(uint64_t& trashed, uint64_t& purged) const
{
    std::lock_guard<std::mutex> lock(m_clsMutex);
    if (!m_cntValid) {
        m_cntTrash = m_cntPurged = 0;
        if (!m_clsOffsets.empty()) {
            m_cls.clear();
            m_cls.seekg(static_cast<std::streamoff>(kClsHeader));
            std::vector<char> buf(1 << 20);
            uint64_t left = static_cast<uint64_t>(m_pointCount);
            while (left > 0 && m_cls) {
                const auto n = static_cast<std::streamsize>(std::min<uint64_t>(left, buf.size()));
                m_cls.read(buf.data(), n);
                const auto got = m_cls.gcount();
                if (got <= 0)
                    break;
                for (std::streamsize i = 0; i < got; ++i) {
                    const auto b = static_cast<uint8_t>(buf[static_cast<size_t>(i)]);
                    if (b == 0xFF)
                        ++m_cntPurged;
                    else if (b & 0x80)
                        ++m_cntTrash;
                }
                left -= static_cast<uint64_t>(got);
            }
            m_cls.clear();
        }
        m_cntValid = true;
    }
    trashed = m_cntTrash;
    purged = m_cntPurged;
}

void OctreeFile::discardClasses()
{
    m_cntValid = false;
    fs::path cp;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        cp = m_path;
    }
    cp += ".pfc";
    {
        std::lock_guard<std::mutex> lock(m_clsMutex);
        if (m_cls.is_open())
            m_cls.close();
        m_clsOffsets.clear();
    }
    std::error_code ec;
    fs::remove(cp, ec);
}

void OctreeFile::setCacheBudget(size_t bytes) { NodeCache::instance().setBudget(bytes); }
size_t OctreeFile::cacheBudget() { return NodeCache::instance().budget(); }

// ======================================================================================
// Aufbau
// ======================================================================================

namespace {

struct Builder {
    const OctreeParams& prm;
    ProgressSink* progress;
    std::ofstream out;

    Builder(const OctreeParams& p, ProgressSink* pr) : prm(p), progress(pr) {}

    std::vector<float>    xyz;
    std::vector<uint8_t>  rgb;
    std::vector<float>    inten;
    std::vector<uint32_t> station;
    std::vector<uint8_t>  cls;           // optional: Klasse je Punkt; dann entsteht neben der Datei die Klassen-Zusatzdatei
    std::ofstream         clsOut;
    bool hasRgb = false, hasInt = false, perPointStation = false;
    uint32_t uniformStation = 0;
    size_t N = 0;

    std::vector<uint32_t> idx, scratch, own;
    std::vector<uint32_t> cellMark;
    uint32_t stamp = 0;
    std::vector<OctreeNodeInfo> nodes;
    size_t written = 0, lastReported = 0;
    bool aborted = false;

    int build(size_t b, size_t e, float cx, float cy, float cz, float half, uint32_t level, int parent)
    {
        if (aborted)
            return -1;
        const int id = static_cast<int>(nodes.size());
        nodes.emplace_back();
        {
            OctreeNodeInfo& n = nodes[static_cast<size_t>(id)];
            n.parent = parent;
            n.level = level;
            n.center[0] = cx; n.center[1] = cy; n.center[2] = cz;
            n.half = half;
            n.spacing = 2.f * half / static_cast<float>(prm.gridSize);
        }

        const size_t count = e - b;
        size_t restEnd = b;            // idx[b, restEnd) geht an die Kinder
        own.clear();
        if (count <= prm.leafPoints || level >= static_cast<uint32_t>(prm.maxDepth)) {
            own.assign(idx.begin() + static_cast<std::ptrdiff_t>(b), idx.begin() + static_cast<std::ptrdiff_t>(e));
        } else {
            const int G = prm.gridSize;
            const float cell = 2.f * half / static_cast<float>(G);
            const float ox = cx - half, oy = cy - half, oz = cz - half;
            ++stamp;
            size_t w = b;
            for (size_t i = b; i < e; ++i) {
                const uint32_t g = idx[i];
                const float* p = &xyz[3 * static_cast<size_t>(g)];
                const int ix = std::clamp(static_cast<int>((p[0] - ox) / cell), 0, G - 1);
                const int iy = std::clamp(static_cast<int>((p[1] - oy) / cell), 0, G - 1);
                const int iz = std::clamp(static_cast<int>((p[2] - oz) / cell), 0, G - 1);
                const size_t cellId = (static_cast<size_t>(iz) * static_cast<size_t>(G) + static_cast<size_t>(iy))
                                          * static_cast<size_t>(G) + static_cast<size_t>(ix);
                if (cellMark[cellId] != stamp) {
                    cellMark[cellId] = stamp;
                    own.push_back(g);
                } else {
                    idx[w++] = g;
                }
            }
            restEnd = w;
        }

        writeBlock(static_cast<size_t>(id));
        if (aborted)
            return id;

        if (restEnd > b) {
            // In die acht Oktanten sortieren (Zaehlsortierung ueber den Zwischenspeicher).
            size_t counts[8] = {};
            auto octant = [&](uint32_t g) {
                const float* p = &xyz[3 * static_cast<size_t>(g)];
                return (p[0] >= cx ? 1 : 0) | (p[1] >= cy ? 2 : 0) | (p[2] >= cz ? 4 : 0);
            };
            for (size_t i = b; i < restEnd; ++i)
                ++counts[octant(idx[i])];
            size_t start[8], pos[8];
            size_t acc = 0;
            for (int o = 0; o < 8; ++o) { start[o] = acc; pos[o] = acc; acc += counts[o]; }
            for (size_t i = b; i < restEnd; ++i) {
                const uint32_t g = idx[i];
                scratch[pos[octant(g)]++] = g;
            }
            std::copy(scratch.begin(), scratch.begin() + static_cast<std::ptrdiff_t>(restEnd - b),
                      idx.begin() + static_cast<std::ptrdiff_t>(b));
            const float q = half * 0.5f;
            for (int o = 0; o < 8; ++o) {
                if (counts[o] == 0)
                    continue;
                const float ncx = cx + ((o & 1) ? q : -q);
                const float ncy = cy + ((o & 2) ? q : -q);
                const float ncz = cz + ((o & 4) ? q : -q);
                const int child = build(b + start[o], b + start[o] + counts[o], ncx, ncy, ncz, q, level + 1, id);
                nodes[static_cast<size_t>(id)].children[o] = child;
                if (aborted)
                    return id;
            }
        }
        return id;
    }

    // Schreibt die Punkte in `own` als Datenblock des Knotens.
    void writeBlock(size_t id)
    {
        OctreeNodeInfo& n = nodes[id];
        n.offset = static_cast<uint64_t>(out.tellp());
        n.pointCount = static_cast<uint32_t>(own.size());
        const size_t cnt = own.size();
        std::vector<float> fb(cnt * 3);
        for (size_t i = 0; i < cnt; ++i)
            std::memcpy(&fb[3 * i], &xyz[3 * static_cast<size_t>(own[i])], 3 * sizeof(float));
        out.write(reinterpret_cast<const char*>(fb.data()), static_cast<std::streamsize>(fb.size() * sizeof(float)));
        if (hasRgb) {
            std::vector<uint8_t> cb(cnt * 3);
            for (size_t i = 0; i < cnt; ++i)
                std::memcpy(&cb[3 * i], &rgb[3 * static_cast<size_t>(own[i])], 3);
            out.write(reinterpret_cast<const char*>(cb.data()), static_cast<std::streamsize>(cb.size()));
        }
        if (hasInt) {
            std::vector<float> ib(cnt);
            for (size_t i = 0; i < cnt; ++i)
                ib[i] = inten[static_cast<size_t>(own[i])];
            out.write(reinterpret_cast<const char*>(ib.data()), static_cast<std::streamsize>(ib.size() * sizeof(float)));
        }
        if (perPointStation) {
            std::vector<uint32_t> sb(cnt);
            for (size_t i = 0; i < cnt; ++i)
                sb[i] = station[static_cast<size_t>(own[i])];
            out.write(reinterpret_cast<const char*>(sb.data()), static_cast<std::streamsize>(sb.size() * sizeof(uint32_t)));
        }
        if (clsOut.is_open()) {
            std::vector<uint8_t> kb(cnt);
            for (size_t i = 0; i < cnt; ++i)
                kb[i] = cls[static_cast<size_t>(own[i])];
            clsOut.write(reinterpret_cast<const char*>(kb.data()), static_cast<std::streamsize>(kb.size()));
            if (!clsOut)
                aborted = true;
        }
        if (!out)
            aborted = true;
        written += cnt;
        if (progress && (written - lastReported >= 500000 || written == N)) {
            lastReported = written;
            progress->report(static_cast<int>(100.0 * static_cast<double>(written) / static_cast<double>(N)));
            if (progress->isCancelled())
                aborted = true;
        }
    }
};

}  // namespace

bool buildOctree(std::vector<std::shared_ptr<PointCloudChunk>>& chunks, const fs::path& outFile,
                 const OctreeParams& params, ProgressSink* progress, std::string* error)
{
    auto fail = [&](const std::string& msg) {
        if (error) *error = msg;
        return false;
    };
    OctreeParams prm = params;
    prm.gridSize = std::clamp(prm.gridSize, 4, 128);
    prm.leafPoints = std::max<uint32_t>(prm.leafPoints, 1000);

    size_t N = 0;
    bool anyRgb = false, anyInt = false, anyCls = false;
    const PointCloudChunk* first = nullptr;
    for (const auto& c : chunks) {
        if (!c || c->pointCount() == 0)
            continue;
        if (!first) first = c.get();
        N += c->pointCount();
        anyRgb = anyRgb || !c->rgb.empty();
        anyInt = anyInt || !c->intensity.empty();
        anyCls = anyCls || c->classId.size() == c->pointCount();
    }
    if (N == 0)
        return fail("Keine Punkte für den Octree.");
    if (N >= 0xFFFFFFFFull)
        return fail("Ein einzelner Scan darf höchstens 4 Milliarden Punkte haben.");

    Builder b(prm, progress);
    b.N = N;
    b.hasRgb = anyRgb;
    b.hasInt = anyInt;
    const base::Vec3d origin = first->origin;

    // Gleichmaessig oder je Punkt? Alle Punkte mit demselben Standpunkt brauchen keinen Index je Punkt.
    b.uniformStation = first->stationIdx.empty() ? 0u : first->stationIdx[0];
    for (const auto& c : chunks) {
        if (!c) continue;
        for (uint32_t s : c->stationIdx)
            if (s != b.uniformStation) { b.perPointStation = true; break; }
        if (b.perPointStation) break;
    }

    // Alles in flache Felder kopieren; Chunks danach freigeben.
    b.xyz.reserve(N * 3);
    if (anyRgb) b.rgb.reserve(N * 3);
    if (anyInt) b.inten.reserve(N);
    if (b.perPointStation) b.station.reserve(N);
    if (anyCls) b.cls.reserve(N);
    double bmin[3] = {1e300, 1e300, 1e300}, bmax[3] = {-1e300, -1e300, -1e300};
    float imin = 1e30f, imax = -1e30f;
    for (auto& cp : chunks) {
        if (!cp) continue;
        PointCloudChunk& c = *cp;
        const size_t n = c.pointCount();
        const double d[3] = {c.origin[0] - origin[0], c.origin[1] - origin[1], c.origin[2] - origin[2]};
        for (size_t i = 0; i < n; ++i) {
            for (int k = 0; k < 3; ++k) {
                const float v = d[k] == 0.0 ? c.xyz[3 * i + static_cast<size_t>(k)]
                                            : static_cast<float>(c.xyz[3 * i + static_cast<size_t>(k)] + d[k]);
                b.xyz.push_back(v);
                bmin[k] = std::min(bmin[k], static_cast<double>(v));
                bmax[k] = std::max(bmax[k], static_cast<double>(v));
            }
            if (anyRgb) {
                if (c.rgb.empty()) b.rgb.insert(b.rgb.end(), {200, 200, 200});
                else               b.rgb.insert(b.rgb.end(), c.rgb.begin() + static_cast<std::ptrdiff_t>(3 * i),
                                                 c.rgb.begin() + static_cast<std::ptrdiff_t>(3 * i + 3));
            }
            if (anyInt) {
                const float iv = c.intensity.empty() ? 0.f : c.intensity[i];
                b.inten.push_back(iv);
                imin = std::min(imin, iv);
                imax = std::max(imax, iv);
            }
            if (b.perPointStation)
                b.station.push_back(c.stationIdx.empty() ? 0u : c.stationIdx[i]);
            if (anyCls)
                b.cls.push_back(c.classId.size() == n ? c.classId[i] : uint8_t{0});
        }
        PointCloudChunk empty;
        c = std::move(empty);      // Speicher freigeben
    }
    chunks.clear();

    b.idx.resize(N);
    for (size_t i = 0; i < N; ++i) b.idx[i] = static_cast<uint32_t>(i);
    b.scratch.resize(N);
    b.cellMark.assign(static_cast<size_t>(prm.gridSize) * static_cast<size_t>(prm.gridSize)
                          * static_cast<size_t>(prm.gridSize), 0);

    b.out.open(outFile, std::ios::binary | std::ios::trunc);
    if (!b.out)
        return fail("Octree-Datei kann nicht angelegt werden: " + outFile.string());
    {
        std::vector<char> zero(kHeaderSize, 0);
        b.out.write(zero.data(), static_cast<std::streamsize>(zero.size()));
    }
    fs::path clsFile = outFile;
    clsFile += ".pfc";
    {
        std::error_code ec0;
        fs::remove(clsFile, ec0);                 // eine alte Zusatzdatei passt nicht zu neuen Punkten
    }
    if (anyCls) {
        b.clsOut.open(clsFile, std::ios::binary | std::ios::trunc);
        if (!b.clsOut || !OctreeFile::writeClassHeader(b.clsOut, static_cast<uint64_t>(N)))
            return fail("Klassendatei kann nicht angelegt werden: " + clsFile.string());
    }

    const float cx = static_cast<float>((bmin[0] + bmax[0]) * 0.5);
    const float cy = static_cast<float>((bmin[1] + bmax[1]) * 0.5);
    const float cz = static_cast<float>((bmin[2] + bmax[2]) * 0.5);
    float half = static_cast<float>(std::max({bmax[0] - bmin[0], bmax[1] - bmin[1], bmax[2] - bmin[2]}) * 0.5);
    half = std::max(half * 1.001f, 1e-3f);

    b.build(0, N, cx, cy, cz, half, 0, -1);

    auto cleanup = [&] {
        b.out.close();
        b.clsOut.close();
        std::error_code ec;
        fs::remove(outFile, ec);
        fs::remove(clsFile, ec);
    };
    if (b.aborted) {
        const bool cancelled = progress && progress->isCancelled();
        cleanup();
        return fail(cancelled ? "Abgebrochen." : "Fehler beim Schreiben der Octree-Datei (Datenträger voll?).");
    }

    // Knotenverzeichnis und Kopfzeile
    const uint64_t indexOffset = static_cast<uint64_t>(b.out.tellp());
    {
        ByteWriter w;
        for (const OctreeNodeInfo& n : b.nodes) {
            w.put<int32_t>(n.parent);
            for (int c = 0; c < 8; ++c) w.put<int32_t>(n.children[c]);
            w.put<uint32_t>(n.level);
            for (int k = 0; k < 3; ++k) w.put<float>(n.center[k]);
            w.put<float>(n.half);
            w.put<float>(n.spacing);
            w.put<uint32_t>(n.pointCount);
            w.put<uint64_t>(n.offset);
        }
        b.out.write(w.data().data(), static_cast<std::streamsize>(w.data().size()));
    }
    {
        ByteWriter h;
        for (char c : kMagic) h.put<char>(c);
        h.put<uint32_t>(kVersion);
        h.put<uint32_t>((anyRgb ? kFlagRgb : 0u) | (anyInt ? kFlagIntensity : 0u)
                        | (b.perPointStation ? kFlagPerPointStation : 0u));
        h.put<uint32_t>(b.uniformStation);
        h.put<uint32_t>(0);
        for (int k = 0; k < 3; ++k) h.put<double>(origin[k]);
        for (int k = 0; k < 3; ++k) h.put<double>(bmin[k]);
        for (int k = 0; k < 3; ++k) h.put<double>(bmax[k]);
        h.put<uint64_t>(N);
        h.put<uint64_t>(b.nodes.size());
        h.put<uint64_t>(indexOffset);
        h.put<float>(anyInt ? imin : 0.f);
        h.put<float>(anyInt ? imax : 1.f);
        h.pad(kHeaderSize);
        b.out.seekp(0);
        b.out.write(h.data().data(), static_cast<std::streamsize>(h.data().size()));
    }
    b.out.flush();
    if (!b.out) {
        cleanup();
        return fail("Fehler beim Schreiben der Octree-Datei (Datenträger voll?).");
    }
    b.out.close();
    if (b.clsOut.is_open()) {
        b.clsOut.flush();
        if (!b.clsOut) {
            cleanup();
            return fail("Fehler beim Schreiben der Klassendatei (Datenträger voll?).");
        }
        b.clsOut.close();
    }
    if (progress)
        progress->report(100);
    return true;
}

// ======================================================================================
// Auswahl
// ======================================================================================

namespace {

struct Visible {
    bool visible = false;
    double wNear = 1.0;
};

// Prueft den Wuerfel eines Knotens gegen das Sichtvolumen und liefert die kleinste Tiefe (w) fuer die Bildschirmgroesse.
Visible testNode(const std::array<double, 16>& m, const OctreeNodeInfo& n)
{
    Visible v;
    int andMask = 0x0f;
    double wMin = 1e300;
    bool anyBehind = false;
    int  inFront = 0;
    for (int corner = 0; corner < 8; ++corner) {
        const double x = n.center[0] + ((corner & 1) ? n.half : -n.half);
        const double y = n.center[1] + ((corner & 2) ? n.half : -n.half);
        const double z = n.center[2] + ((corner & 4) ? n.half : -n.half);
        const double cx = m[0] * x + m[1] * y + m[2] * z + m[3];
        const double cy = m[4] * x + m[5] * y + m[6] * z + m[7];
        const double cw = m[12] * x + m[13] * y + m[14] * z + m[15];
        int mask = 0;
        if (cx > cw) mask |= 1;
        if (cx < -cw) mask |= 2;
        if (cy > cw) mask |= 4;
        if (cy < -cw) mask |= 8;
        // Nah- und Fernebene bleiben unberuecksichtigt: VTK passt sie an die gerade geladenen Punkte an,
        // damit wuerden noch nicht geladene Teile nie nachgeladen. Hinter der Kamera (w <= 0) wird unten behandelt.
        andMask &= mask;
        if (cw > 0) { wMin = std::min(wMin, cw); ++inFront; }
        else        anyBehind = true;
    }
    if (inFront == 0)
        return v;                           // ganz hinter der Kamera
    if (andMask != 0)
        return v;                           // ausserhalb des Sichtvolumens
    v.visible = true;
    v.wNear = anyBehind || wMin > 1e299 ? 1e-3 : std::max(wMin, 1e-3);
    return v;
}

// Beruehrt der Wuerfel des Knotens (nach Abbildung in Szenenkoordinaten, umschliessender Quader) den Begrenzungsquader?
bool touchesClip(const std::array<double, 16>& toScene, const OctreeNodeInfo& n, const std::array<double, 6>& box,
                 double yaw)
{
    double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
    for (int corner = 0; corner < 8; ++corner) {
        const double x = n.center[0] + ((corner & 1) ? n.half : -n.half);
        const double y = n.center[1] + ((corner & 2) ? n.half : -n.half);
        const double z = n.center[2] + ((corner & 4) ? n.half : -n.half);
        double vv[3];
        for (int r = 0; r < 3; ++r) {
            const double v = toScene[static_cast<size_t>(r * 4)] * x + toScene[static_cast<size_t>(r * 4 + 1)] * y
                           + toScene[static_cast<size_t>(r * 4 + 2)] * z + toScene[static_cast<size_t>(r * 4 + 3)];
            vv[r] = v;
        }
        // In das Koordinatensystem des gedrehten Quaders (konservativ: umschliessender Kasten der Ecken)
        clipToLocal(box, yaw, vv[0], vv[1]);
        for (int r = 0; r < 3; ++r) {
            lo[r] = std::min(lo[r], vv[r]);
            hi[r] = std::max(hi[r], vv[r]);
        }
    }
    for (int r = 0; r < 3; ++r)
        if (hi[r] < box[static_cast<size_t>(2 * r)] || lo[r] > box[static_cast<size_t>(2 * r + 1)])
            return false;
    return true;
}

bool touchesAnyClip(const std::array<double, 16>& toScene, const OctreeNodeInfo& n, const std::vector<ClipRegion>& regions)
{
    for (const ClipRegion& r : regions)
        if (touchesClip(toScene, n, r.box, r.yaw))
            return true;
    return regions.empty();
}

struct QueueItem {
    double priority;
    uint32_t source;
    uint32_t node;
    bool operator<(const QueueItem& o) const { return priority < o.priority; }
};

}  // namespace

std::vector<SelectedNode> selectNodes(const std::vector<OctreeSource>& sources, const SelectionParams& params)
{
    std::vector<SelectedNode> result;
    std::priority_queue<QueueItem> queue;
    for (uint32_t s = 0; s < sources.size(); ++s) {
        if (!sources[s].file || sources[s].file->nodes().empty())
            continue;
        const Visible v = testNode(sources[s].toClip, sources[s].file->nodes()[0]);
        if (v.visible && (!params.clip || touchesAnyClip(sources[s].toScene, sources[s].file->nodes()[0], params.clipRegions)))
            queue.push({1e30, s, 0});       // die Wurzel ist immer dabei, wenn sie sichtbar ist
    }
    size_t used = params.alreadyUsed;
    while (!queue.empty()) {
        const QueueItem item = queue.top();
        queue.pop();
        const OctreeSource& src = sources[item.source];
        const auto& nodes = src.file->nodes();
        const OctreeNodeInfo& node = nodes[item.node];
        if (used + node.pointCount > params.pointBudget && !result.empty())
            break;
        used += node.pointCount;
        result.push_back({item.source, item.node});

        for (int c = 0; c < 8; ++c) {
            const int32_t child = node.children[c];
            if (child < 0)
                continue;
            const OctreeNodeInfo& cn = nodes[static_cast<size_t>(child)];
            const Visible v = testNode(src.toClip, cn);
            if (!v.visible)
                continue;
            if (params.clip && !touchesAnyClip(src.toScene, cn, params.clipRegions))
                continue;                   // liegt ausserhalb des Begrenzungsquaders
            // Dichte ohne dieses Kind = Punktabstand des Vaters in Pixeln
            const double parentPx = static_cast<double>(node.spacing) * params.focalPx / v.wNear;
            if (parentPx <= params.minSpacingPx)
                continue;                   // dicht genug, das Kind bringt nichts Sichtbares mehr
            queue.push({parentPx, item.source, static_cast<uint32_t>(child)});
        }
    }
    return result;
}

double estimateSpacingPx(const std::vector<OctreeSource>& sources, const std::vector<SelectedNode>& selected,
                          double focalPx)
{
    std::vector<std::pair<double, double>> items;     // (Abstand in Pixeln, Gewicht)
    double totalWeight = 0;
    for (const SelectedNode& sel : selected) {
        if (sel.source >= sources.size() || !sources[sel.source].file)
            continue;
        const auto& nodes = sources[sel.source].file->nodes();
        if (sel.node >= nodes.size())
            continue;
        const OctreeNodeInfo& n = nodes[sel.node];
        if (n.pointCount == 0 || n.spacing <= 0)
            continue;
        const Visible v = testNode(sources[sel.source].toClip, n);
        // Innere Knoten sind eine Stichprobe mit einem Punkt je Gitterzelle: ihr Abstand ist die Zellgroesse.
        // Blaetter halten alle ihre Punkte; dort steht die tatsaechliche Dichte der Daten, nicht die Zellgroesse
        // (nahe heranzoomen zeigt den echten Punktabstand der Messung). Flaechenhafte Punkte im Wuerfel angenommen.
        bool leaf = true;
        for (int c = 0; c < 8; ++c)
            if (n.children[c] >= 0) { leaf = false; break; }
        double spacing = static_cast<double>(n.spacing);
        if (leaf)
            spacing = 2.0 * static_cast<double>(n.half) * 0.7 / std::sqrt(static_cast<double>(n.pointCount));
        const double px = spacing * focalPx / v.wNear;
        items.emplace_back(px, static_cast<double>(n.pointCount));
        totalWeight += static_cast<double>(n.pointCount);
    }
    if (items.empty())
        return 0;
    std::sort(items.begin(), items.end());
    double acc = 0;
    for (const auto& it : items) {
        acc += it.second;
        if (acc >= 0.5 * totalWeight)
            return it.first;
    }
    return items.back().first;
}

double estimateSelectionDepth(const std::vector<OctreeSource>& sources, const std::vector<SelectedNode>& selected, double q)
{
    std::vector<std::pair<double, double>> items;     // (Tiefe, Gewicht)
    double total = 0;
    for (const SelectedNode& sel : selected) {
        if (sel.source >= sources.size() || !sources[sel.source].file)
            continue;
        const auto& nodes = sources[sel.source].file->nodes();
        if (sel.node >= nodes.size() || nodes[sel.node].pointCount == 0)
            continue;
        const Visible v = testNode(sources[sel.source].toClip, nodes[sel.node]);
        if (!v.visible)
            continue;
        const double w = static_cast<double>(nodes[sel.node].pointCount);
        items.emplace_back(v.wNear, w);
        total += w;
    }
    if (items.empty())
        return 0;
    std::sort(items.begin(), items.end());
    double acc = 0;
    for (const auto& it : items) {
        acc += it.second;
        if (acc >= q * total)
            return it.first;
    }
    return items.back().first;
}

}  // namespace pc::core
