// Tests fuer die Projektdatei. Mit -DPF_LOCAL_TEST auch ohne Qt als einfaches Programm baubar.
#include <pc/io/ProjectStore.h>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>

#ifdef PF_LOCAL_TEST
#include <sqlite3.h>
static int g_fails = 0;
#define CHECK(c) do { if (!(c)) { std::cout << "FAIL " << __FILE__ << ":" << __LINE__ << "  " #c "\n"; ++g_fails; } } while (0)
#else
#include <QtTest>
#include <QTemporaryDir>
#define CHECK(c) QVERIFY(c)
#endif

using namespace pc;
namespace fs = std::filesystem;

namespace {

std::shared_ptr<core::PointCloudChunk> makeChunk(size_t n, bool rgb, bool intensity, bool station, double ox)
{
    auto c = std::make_shared<core::PointCloudChunk>();
    c->origin = {ox, 500000.5, 120.25};
    c->bounds.min = {ox, 500000.5, 120.25};
    c->bounds.max = {ox + 10, 500010.5, 130.25};
    c->lodLevel = 2;
    for (size_t i = 0; i < n; ++i) {
        c->xyz.insert(c->xyz.end(), {float(i) * 0.5f, float(i % 7), float(i % 3) - 1.f});
        if (station) c->stationIdx.push_back(uint32_t(i % 3));
        if (rgb) c->rgb.insert(c->rgb.end(), {uint8_t(i), uint8_t(i * 2), uint8_t(i * 3)});
        if (intensity) c->intensity.push_back(float(i) - 100.f);
    }
    return c;
}

io::ProjectData makeProject()
{
    io::ProjectData d;
    d.projectId = "0f3c-test";
    d.name = "Gebäude Süd";                        // Umlaute
    d.coordinateSystem = "EPSG:25832";
    d.stationCounter = 3;
    d.datasetCounter = 2;
    io::StationRecord s1;
    s1.internalId = "S0001"; s1.sourceId = "Station_001"; s1.sourceName = "Scan 1"; s1.sourceFile = "C:/Daten/ü.e57";
    s1.position = {1.5, 2.5, 3.5}; s1.hasPosition = true; s1.r = 230; s1.g = 60; s1.b = 60;
    s1.scanIds = {"D0001", "D0002"};
    s1.panorama = {1, 2, 3, 250, 0, 7};
    s1.panoramaFormat = "jpg";
    s1.panoramaEnhanced = {9, 8, 7, 6};
    s1.panoramaEnhancedFormat = "jpg";
    s1.panoramaEnhancedInfo = "waagerecht 9.0 px";
    s1.panoramaShown = 1;
    s1.panoCacheW = 4096; s1.panoCacheH = 2048; s1.panoCacheSig = "n=123"; s1.panoCacheIntensity = {5, 4, 3}; s1.panoCacheDepth = {1, 1, 2, 3, 5};
    io::StationRecord s2;
    s2.internalId = "S0002"; s2.visible = false; s2.r = 1; s2.g = 2; s2.b = 3;
    d.stations = {s1, s2};
    d.cadLines.push_back({"L0001", "LINIE 1", "LINIE", "C0001", true, true, {0, 0, 1.5, 4, 0, 1.5, 4, 3, 1.5}});
    d.cadLines.push_back({"L0002", "Kante", "LINIE", "C0002", false, false, {1.25, 2.5, -3.5, 7.75, 2.5, 0.125}});
    d.cadCounter = 2;
    d.sections = {{"C0001", "Schnitt 1", 0, 12.5, 0.15, true, true, 1.0, 21.5, -3.0, 8.25}, {"C0002", "Decke", 0, 3.25, 0.05, false}};
    {   // senkrechter Schnitt (Format 19)
        io::SectionRecord v;
        v.id = "C0003"; v.name = "Wand"; v.kind = 1; v.z = 1.5; v.width = 0.1; v.cx = 100.5; v.cy = -20.25; v.azimuth = 37.5;
        v.u0 = -4.5; v.u1 = 6.25; v.z0 = -0.5; v.z1 = 3.5;
        d.sections.push_back(v);
    }
    d.sectionCounter = 3;
    {   // Koordinatensysteme (Format 20)
        io::CoordinateSystemRecord c;
        c.id = "KS0001"; c.name = "Haus"; c.ox = 5400000.5; c.oy = 3300000.25; c.oz = 12.5; c.yawDeg = 23.4; c.pitchDeg = -1.25; c.rollDeg = 0.5; c.automatic = true;
        d.coordinateSystems.push_back(c);
        d.coordinateSystemCounter = 1;
        d.activeCoordinateSystem = "KS0001";
    }
    io::DatasetRecord a;
    a.id = "D0001"; a.displayName = "Scan Süd"; a.sourceFile = "a.xyz"; a.sourceFormat = "ASCII"; a.pointCount = 1500;
    a.chunks = {makeChunk(1000, true, true, true, 5400000.123), makeChunk(500, false, false, true, 5400000.123)};
    io::DatasetRecord b;
    b.id = "D0002"; b.sourceFile = "b.ply"; b.sourceFormat = "PLY"; b.pointCount = 10;
    b.chunks = {makeChunk(10, false, true, false, 0.0)};
    b.lodFile = "projekt.pcplod/D0002.pfo";
    b.visible = false;
    d.datasets = {a, b};
    d.treeCounter = 2;
    d.viewCounter = 2;
    d.views = {{"V0001", "Haus Nord", {1.5, 20.25, -3.0, 8.5, 0.0, 12.75}}, {"V0002", "Garage", {30, 40, 0, 10, -1, 5}, 0.5, "G0001"}};
    d.viewGroups = {{"G0001", "Nebengebaeude"}};
    d.viewGroupCounter = 1;
    d.tree = {{"N0001", "root.pointclouds", 0, 0, "Aussen", ""},
              {"N0002", "N0001", 1, 0, "Scan Süd", "D0001"}};
    io::TransformRecord t;
    t.scanId = "D0001";
    for (size_t i = 0; i < 16; ++i) t.matrix[i] = double(i) + 0.125;
    d.transforms = {t};
    io::RegistrationRecord rr;
    rr.scanId = "D0001";
    for (size_t i = 0; i < 16; ++i) rr.base[i] = double(i) * 0.5;
    rr.model = "rigid6";
    rr.params = {1.5, -2.5, 0.25, 0.01, 0.02, 0.03};
    rr.group = "R0001";
    rr.keepHorizontal = false;
    d.regScans = {rr};
    d.regGroups = {{"R0001", "Block A", "four", {10.0, 20.0, 30.0, 0.5}}};
    d.regGroupCounter = 1;
    {
        pc::io::TargetTemplateRecord t;
        t.id = "T0001"; t.name = "A5 Schachbrett"; t.imageFormat = "png"; t.image = {1, 2, 3, 250};
        t.centerX = 120.5; t.centerY = 80.25; t.squarePx = 64; t.squareM = 0.06;
        t.hasNumberRect = true; t.numX = 10; t.numY = 200; t.numW = 90; t.numH = 40;
        d.templates.push_back(t);
        d.templateCounter = 3;
    }
    {
        pc::io::DetectedTargetRecord t;
        t.id = "Z0004"; t.number = "001"; t.stationId = "S0001"; t.scanId = "D0001"; t.templateId = "T0001";
        t.local[0] = 1.5; t.local[1] = -2.25; t.local[2] = 0.75; t.normal[0] = 1;
        t.score = 0.93; t.byPoints = true; t.byCamera = true; t.hasPlane = true;
        t.deviationM = 0.004; t.rangeM = 8.5; t.planeRmsM = 0.0013;
        d.targets.push_back(t);
        d.targetCounter = 4;
    }
    d.controlPoints = {{"P1", "Ecke \"links\"", 5400100.125, 5600200.5, 312.75, true, 0}, {"P2", "", 1, 2, 3, false, 1}};
    d.excludedPoints = {"7", "A,8"};
    d.pointSigmas = {{"1", 2.5}, {"P2", 0.75}};
    d.reportCounter = 3;
    d.reports.push_back({"B0003", "Registrierung 21.11.2026", "registration", "2026-11-21T14:00:00Z", {0x25, 0x50, 0x44, 0x46, 0x00, 0xFF, 0x10}});
    d.hiddenTargets = {"Z0004"};
    d.regFixedScans = {"D0001", "D0002"};
    d.regFixedGroups = {"R0001"};
    return d;
}

bool sameChunk(const core::PointCloudChunk& a, const core::PointCloudChunk& b)
{
    return a.xyz == b.xyz && a.rgb == b.rgb && a.intensity == b.intensity && a.stationIdx == b.stationIdx
        && a.lodLevel == b.lodLevel && a.origin[0] == b.origin[0] && a.origin[1] == b.origin[1]
        && a.origin[2] == b.origin[2] && a.bounds.min[0] == b.bounds.min[0] && a.bounds.max[2] == b.bounds.max[2];
}

struct CancelAfter : core::ProgressSink {
    int calls = 0;
    void report(int) override {}
    bool isCancelled() const override { return true; }
};

void roundTrip(const fs::path& dir)
{
    const fs::path file = dir / "projekt.pcp";
    io::ProjectStore store;
    const io::ProjectData in = makeProject();
    std::string err;
    CHECK(store.write(in, file, &err));
    CHECK(err.empty());
    CHECK(fs::exists(file));
    CHECK(fs::exists(io::ProjectStore::dataFileFor(file)));
    CHECK(!fs::exists(fs::path(file).concat(".tmp")));

    io::ProjectData out;
    CHECK(store.read(file, out, &err));
    CHECK(out.name == in.name && out.projectId == in.projectId && out.coordinateSystem == in.coordinateSystem);
    CHECK(out.stationCounter == 3 && out.datasetCounter == 2);
    CHECK(out.stations.size() == 2);
    if (out.stations.size() == 2) {
        CHECK(out.stations[0].sourceFile == "C:/Daten/ü.e57" && out.stations[0].sourceId == "Station_001");
        CHECK(out.stations[0].hasPosition && out.stations[0].position[2] == 3.5);
        CHECK(out.stations[0].r == 230 && out.stations[0].visible);
        CHECK((out.stations[0].scanIds == std::vector<std::string>{"D0001", "D0002"}));
        CHECK((out.stations[0].panorama == std::vector<uint8_t>{1, 2, 3, 250, 0, 7}) && out.stations[0].panoramaFormat == "jpg");
        CHECK(out.stations[1].panorama.empty());
        CHECK((out.stations[0].panoramaEnhanced == std::vector<uint8_t>{9, 8, 7, 6}) && out.stations[0].panoramaEnhancedInfo == "waagerecht 9.0 px"
              && out.stations[0].panoramaShown == 1 && out.stations[1].panoramaEnhanced.empty());
        CHECK(out.stations[0].panoCacheW == 4096 && out.stations[0].panoCacheH == 2048 && out.stations[0].panoCacheSig == "n=123"
              && (out.stations[0].panoCacheIntensity == std::vector<uint8_t>{5, 4, 3}) && (out.stations[0].panoCacheDepth == std::vector<uint8_t>{1, 1, 2, 3, 5})
              && out.stations[1].panoCacheDepth.empty());
        CHECK(out.sections.size() == 3 && out.sections[0].id == "C0001" && out.sections[0].z == 12.5 && out.sections[0].width == 0.15 && out.sections[0].visible
              && out.sections[0].hasExtent && out.sections[0].x1 == 21.5 && out.sections[0].y0 == -3.0 && !out.sections[1].hasExtent
              && out.sections[1].name == "Decke" && !out.sections[1].visible && out.sectionCounter == 3);
        CHECK(out.cadLines.size() == 2 && out.cadCounter == 2 && out.cadLines[0].id == "L0001" && out.cadLines[0].closed && out.cadLines[0].automatic
              && out.cadLines[0].pts.size() == 9 && out.cadLines[0].pts[8] == 1.5 && out.cadLines[1].name == "Kante" && !out.cadLines[1].closed
              && out.cadLines[1].pts.size() == 6 && out.cadLines[1].pts[2] == -3.5 && out.cadLines[1].sectionId == "C0002");
        CHECK(out.sections.size() == 3 && out.sections[2].kind == 1 && out.sections[2].cx == 100.5 && out.sections[2].cy == -20.25
              && out.sections[2].azimuth == 37.5 && out.sections[2].u0 == -4.5 && out.sections[2].u1 == 6.25 && out.sections[2].z0 == -0.5
              && out.sections[2].z1 == 3.5);
        CHECK(out.coordinateSystems.size() == 1 && out.coordinateSystems[0].id == "KS0001" && out.coordinateSystems[0].name == "Haus"
              && out.coordinateSystems[0].ox == 5400000.5 && out.coordinateSystems[0].oy == 3300000.25 && out.coordinateSystems[0].oz == 12.5
              && out.coordinateSystems[0].yawDeg == 23.4 && out.coordinateSystems[0].pitchDeg == -1.25 && out.coordinateSystems[0].rollDeg == 0.5 && out.coordinateSystems[0].automatic && out.coordinateSystemCounter == 1
              && out.activeCoordinateSystem == "KS0001");
        CHECK(!out.stations[1].visible && out.stations[1].scanIds.empty());
    }
    CHECK(out.datasets.size() == 2);
    if (out.datasets.size() == 2) {
        CHECK(out.datasets[0].id == "D0001" && out.datasets[0].sourceFormat == "ASCII" && out.datasets[0].pointCount == 1500);
        CHECK(out.datasets[0].visible && !out.datasets[1].visible);
        CHECK(out.datasets[0].lodFile.empty() && out.datasets[1].lodFile == "projekt.pcplod/D0002.pfo");
        CHECK(out.datasets[0].chunks.size() == 2 && out.datasets[1].chunks.size() == 1);
        if (out.datasets[0].chunks.size() == 2 && out.datasets[1].chunks.size() == 1) {
            CHECK(sameChunk(*out.datasets[0].chunks[0], *in.datasets[0].chunks[0]));
            CHECK(sameChunk(*out.datasets[0].chunks[1], *in.datasets[0].chunks[1]));
            CHECK(sameChunk(*out.datasets[1].chunks[0], *in.datasets[1].chunks[0]));
            CHECK(out.datasets[0].chunks[1]->rgb.empty() && out.datasets[1].chunks[0]->stationIdx.empty());
            CHECK(out.datasets[0].chunks[0]->origin[0] == 5400000.123);
        }
    }
    CHECK(out.datasets.size() == 2 && out.datasets[0].displayName == "Scan Süd" && out.datasets[1].displayName.empty());
    CHECK(out.treeCounter == 2 && out.tree.size() == 2);
    if (out.tree.size() == 2) {
        CHECK(out.tree[0].id == "N0001" && out.tree[0].parentId == "root.pointclouds" && out.tree[0].kind == 0);
        CHECK(out.tree[1].parentId == "N0001" && out.tree[1].kind == 1 && out.tree[1].objectId == "D0001"
              && out.tree[1].name == "Scan Süd");
    }
    CHECK(out.formatVersion == io::ProjectStore::kCurrentFormatVersion);
    CHECK(out.regScans.size() == 1 && out.regGroups.size() == 1 && out.regGroupCounter == 1);
    CHECK(out.templates.size() == 1 && out.templateCounter == 3);
    CHECK(out.templates[0].name == "A5 Schachbrett" && out.templates[0].image.size() == 4 && out.templates[0].image[3] == 250);
    CHECK(out.templates[0].centerX == 120.5 && out.templates[0].squareM == 0.06 && out.templates[0].hasNumberRect && out.templates[0].numH == 40);
    CHECK(out.targets.size() == 1 && out.targetCounter == 4 && out.hiddenTargets.size() == 1 && out.hiddenTargets[0] == "Z0004");
    CHECK(out.targets[0].number == "001" && out.targets[0].local[1] == -2.25 && out.targets[0].byCamera && out.targets[0].hasPlane);
    CHECK(out.targets[0].deviationM == 0.004 && out.targets[0].planeRmsM == 0.0013 && out.targets[0].templateId == "T0001");
    CHECK(out.controlPoints.size() == 2 && out.controlPoints[0].number == "P1" && out.controlPoints[0].x == 5400100.125 && out.controlPoints[0].description == "Ecke \"links\"");
    CHECK(out.controlPoints[0].active && !out.controlPoints[1].active && out.controlPoints[1].z == 3);
    CHECK(out.excludedPoints.size() == 2 && out.excludedPoints[1] == "A,8");
    CHECK(out.pointSigmas.size() == 2 && out.pointSigmas[0].first == "1" && out.pointSigmas[0].second == 2.5 && out.pointSigmas[1].second == 0.75);
    CHECK(out.controlPoints[0].role == 0 && out.controlPoints[1].role == 1);
    CHECK(out.reportCounter == 3 && out.reports.size() == 1 && out.reports[0].id == "B0003" && out.reports[0].kind == "registration");
    CHECK(out.reports[0].pdf.size() == 7 && out.reports[0].pdf[5] == 0xFF && out.reports[0].created == "2026-11-21T14:00:00Z");
    CHECK(out.regFixedScans.size() == 2 && out.regFixedScans[1] == "D0002" && out.regFixedGroups.size() == 1);
    if (out.regScans.size() == 1 && out.regGroups.size() == 1) {
        CHECK(out.regScans[0].scanId == "D0001" && out.regScans[0].model == "rigid6" && out.regScans[0].group == "R0001");
        CHECK(out.regScans[0].params.size() == 6 && out.regScans[0].params[1] == -2.5 && out.regScans[0].base[3] == 1.5);
        CHECK(!out.regScans[0].keepHorizontal);
        CHECK(out.regGroups[0].name == "Block A" && out.regGroups[0].model == "four" && out.regGroups[0].params.size() == 4
              && out.regGroups[0].params[3] == 0.5);
    }
    CHECK(out.viewCounter == 2 && out.views.size() == 2);
    if (out.views.size() == 2) {
        CHECK(out.views[0].id == "V0001" && out.views[0].name == "Haus Nord");
        CHECK(out.views[0].box[0] == 1.5 && out.views[0].box[1] == 20.25 && out.views[0].box[2] == -3.0 && out.views[0].box[5] == 12.75);
        CHECK(out.views[1].name == "Garage" && out.views[1].box[4] == -1 && out.views[1].yaw == 0.5 && out.views[0].yaw == 0.0
          && out.views[1].group == "G0001" && out.views[0].group.empty()
          && out.viewGroups.size() == 1 && out.viewGroups[0].name == "Nebengebaeude" && out.viewGroupCounter == 1);
    }
    CHECK(out.transforms.size() == 1);
    if (out.transforms.size() == 1)
        CHECK(out.transforms[0].scanId == "D0001" && out.transforms[0].matrix[15] == 15.125);
}

void overwriteKeepsLatest(const fs::path& dir)
{
    const fs::path file = dir / "ueber.pcp";
    io::ProjectStore store;
    io::ProjectData d = makeProject();
    CHECK(store.write(d, file));
    d.name = "Zweiter Stand";
    d.datasets.pop_back();
    CHECK(store.write(d, file));
    io::ProjectData out;
    CHECK(store.read(file, out));
    CHECK(out.name == "Zweiter Stand" && out.datasets.size() == 1);
}

void emptyProject(const fs::path& dir)
{
    const fs::path file = dir / "leer.pcp";
    io::ProjectStore store;
    io::ProjectData d;
    d.name = "leer";
    CHECK(store.write(d, file));
    io::ProjectData out;
    CHECK(store.read(file, out));
    CHECK(out.datasets.empty() && out.stations.empty() && out.name == "leer");
}

void errorCases(const fs::path& dir)
{
    io::ProjectStore store;
    io::ProjectData out;
    std::string err;
    CHECK(!store.read(dir / "gibt_es_nicht.pcp", out, &err));
    CHECK(!err.empty());

    // keine Projektdatei
    { std::ofstream(dir / "text.pcp") << "das ist kein SQLite"; }
    CHECK(!store.read(dir / "text.pcp", out, &err));

    // Datendatei fehlt
    const fs::path f1 = dir / "e1.pcp";
    CHECK(store.write(makeProject(), f1));
    fs::remove(io::ProjectStore::dataFileFor(f1));
    CHECK(!store.read(f1, out, &err));
    CHECK(err.find("Datendatei") != std::string::npos);

    // Datendatei abgeschnitten
    const fs::path f2 = dir / "e2.pcp";
    CHECK(store.write(makeProject(), f2));
    fs::resize_file(io::ProjectStore::dataFileFor(f2), fs::file_size(io::ProjectStore::dataFileFor(f2)) - 100);
    CHECK(!store.read(f2, out, &err));

    // Datendatei eines anderen Speicherstands
    const fs::path f3 = dir / "e3.pcp", f4 = dir / "e4.pcp";
    CHECK(store.write(makeProject(), f3));
    CHECK(store.write(makeProject(), f4));
    fs::copy_file(io::ProjectStore::dataFileFor(f4), io::ProjectStore::dataFileFor(f3), fs::copy_options::overwrite_existing);
    CHECK(!store.read(f3, out, &err));
    CHECK(err.find("Speicherstand") != std::string::npos);

    // Abbruch beim Schreiben: vorhandenes Projekt bleibt lesbar, keine Reste
    const fs::path f5 = dir / "e5.pcp";
    io::ProjectData d = makeProject();
    CHECK(store.write(d, f5));
    d.name = "soll nicht erscheinen";
    CancelAfter cancel;
    CHECK(!store.write(d, f5, &err, &cancel));
    CHECK(!fs::exists(fs::path(f5).concat(".tmp")) && !fs::exists(fs::path(io::ProjectStore::dataFileFor(f5)).concat(".tmp")));
    CHECK(store.read(f5, out) && out.name != "soll nicht erscheinen");

    // Inkonsistenter Chunk wird abgelehnt
    io::ProjectData bad = makeProject();
    bad.datasets[0].chunks[0]->rgb.pop_back();
    CHECK(!store.write(bad, dir / "bad.pcp", &err));
    CHECK(!fs::exists(dir / "bad.pcp"));
}

#ifdef PF_LOCAL_TEST
// Eine Datei im Format 1 (ohne Anzeigenamen und Baum) muss sich weiter lesen lassen.
void legacyVersion1(const fs::path& dir)
{
    const fs::path file = dir / "alt.pcp";
    const std::string dataId = "0123456789abcdef";
    {
        std::ofstream out(io::ProjectStore::dataFileFor(file), std::ios::binary);
        out.write("PFDATA01", 8);
        out.write(dataId.data(), 16);
    }
    sqlite3* db = nullptr;
    CHECK(sqlite3_open(file.string().c_str(), &db) == SQLITE_OK);
    const std::string sql =
        "CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT);"
        "CREATE TABLE stations(idx INTEGER PRIMARY KEY, internal_id TEXT, source_id TEXT, source_name TEXT, source_file TEXT,"
        " pos_x REAL, pos_y REAL, pos_z REAL, has_position INTEGER, r INTEGER, g INTEGER, b INTEGER, visible INTEGER, scan_ids TEXT);"
        "CREATE TABLE datasets(seq INTEGER PRIMARY KEY, id TEXT UNIQUE, source_file TEXT, source_format TEXT, point_count INTEGER);"
        "CREATE TABLE chunks(id INTEGER PRIMARY KEY, dataset_id TEXT, seq INTEGER, point_count INTEGER, lod INTEGER, flags INTEGER,"
        " origin_x REAL, origin_y REAL, origin_z REAL, min_x REAL, min_y REAL, min_z REAL, max_x REAL, max_y REAL, max_z REAL,"
        " data_offset INTEGER, data_size INTEGER);"
        "CREATE TABLE transforms(scan_id TEXT PRIMARY KEY, matrix BLOB);"
        "INSERT INTO meta VALUES('format_version','1');"
        "INSERT INTO meta VALUES('data_id','" + dataId + "');"
        "INSERT INTO meta VALUES('name','Altes Projekt');"
        "INSERT INTO datasets VALUES(0,'D0001','x.xyz','ASCII',0);";
    CHECK(sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(db);

    io::ProjectData out;
    std::string err;
    CHECK(io::ProjectStore().read(file, out, &err));
    CHECK(out.formatVersion == 1 && out.name == "Altes Projekt");
    CHECK(out.datasets.size() == 1 && out.datasets[0].displayName.empty());
    CHECK(out.tree.empty());
}
#endif

}  // namespace

#ifdef PF_LOCAL_TEST
int main(int argc, char** argv)
{
    const fs::path dir = argc > 1 ? argv[1] : "pf_test_dir";
    fs::remove_all(dir);
    fs::create_directories(dir);
    roundTrip(dir); overwriteKeepsLatest(dir); emptyProject(dir); errorCases(dir); legacyVersion1(dir);
    std::cout << (g_fails ? "FEHLER\n" : "alle Tests bestanden\n");
    return g_fails ? 1 : 0;
}
#else
class TestProjectStore : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    fs::path dir() const { return fs::path(m_dir.path().toStdWString()); }
private slots:
    void initTestCase() { QVERIFY(m_dir.isValid()); }
    void roundTripKeepsEverything() { roundTrip(dir()); }
    void overwriteKeepsLatestState() { overwriteKeepsLatest(dir()); }
    void emptyProjectWorks() { emptyProject(dir()); }
    void brokenFilesAreRejected() { errorCases(dir()); }
};
QTEST_APPLESS_MAIN(TestProjectStore)
#include "test_projectstore.moc"
#endif
