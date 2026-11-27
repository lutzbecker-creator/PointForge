// Octree-Test. Mit -DPF_LOCAL_TEST ein einfaches Programm ohne Qt Test (fuer die Entstehungsumgebung).
#include <pc/core/Octree.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <random>
#include <set>

#ifndef PF_LOCAL_TEST
#include <QtTest>
#endif

using namespace pc::core;
namespace fs = std::filesystem;

namespace {

int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

struct Cancel : ProgressSink {
    int last = -1;
    int cancelAt = 101;
    void report(int p) override { last = p; }
    bool isCancelled() const override { return last >= cancelAt; }
};

std::vector<std::shared_ptr<PointCloudChunk>> makeChunks(size_t perChunk, int count, bool rgb, bool inten, bool twoStations)
{
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> u(-50.f, 50.f);
    std::vector<std::shared_ptr<PointCloudChunk>> out;
    for (int c = 0; c < count; ++c) {
        auto ch = std::make_shared<PointCloudChunk>();
        ch->origin = pc::base::Vec3d(500000.0, 5400000.0, 300.0);
        for (size_t i = 0; i < perChunk; ++i) {
            const float x = u(rng), y = u(rng);
            const float z = 0.05f * std::sin(x * 0.2f);   // Flaeche wie ein Scan
            ch->xyz.insert(ch->xyz.end(), {x, y, z});
            ch->stationIdx.push_back(twoStations && (i % 2) ? 5u : 4u);
            if (rgb) ch->rgb.insert(ch->rgb.end(), {static_cast<uint8_t>(i), static_cast<uint8_t>(c), 7});
            if (inten) ch->intensity.push_back(static_cast<float>(i % 100) / 100.f);
        }
        out.push_back(ch);
    }
    return out;
}

void testRoundTrip(bool rgb, bool inten, bool twoStations)
{
    const fs::path file = fs::temp_directory_path() / "pf_test.pfo";
    auto chunks = makeChunks(120000, 3, rgb, inten, twoStations);   // 360000 Punkte
    OctreeParams prm;
    prm.leafPoints = 20000;
    std::string err;
    Cancel prog;
    CHECK(buildOctree(chunks, file, prm, &prog, &err));
    CHECK(chunks.empty());
    CHECK(prog.last == 100);

    auto f = OctreeFile::open(file, &err);
    CHECK(f != nullptr);
    if (!f) return;
    CHECK(f->pointCount() == 360000);
    CHECK(f->hasRgb() == rgb);
    CHECK(f->hasIntensity() == inten);
    if (inten) { CHECK(f->intensityMin() == 0.f); CHECK(std::fabs(f->intensityMax() - 0.99f) < 1e-6f); }
    CHECK(std::fabs(f->origin()[0] - 500000.0) < 1e-9);

    // Jeder Punkt kommt genau einmal vor; Summe der Knotenpunkte == Gesamt
    size_t sum = 0;
    size_t leaves = 0, maxLevel = 0;
    for (size_t i = 0; i < f->nodes().size(); ++i) {
        const auto& n = f->nodes()[i];
        sum += n.pointCount;
        bool leaf = true;
        for (int c = 0; c < 8; ++c) if (n.children[c] >= 0) { leaf = false; CHECK(f->nodes()[static_cast<size_t>(n.children[c])].parent == static_cast<int>(i)); }
        if (leaf) ++leaves;
        maxLevel = std::max<size_t>(maxLevel, n.level);
        auto c = f->readNode(static_cast<uint32_t>(i));
        CHECK(c != nullptr);
        if (!c) continue;
        CHECK(c->pointCount() == n.pointCount);
        CHECK(c->rgb.size() == (rgb ? n.pointCount * 3 : 0));
        CHECK(c->intensity.size() == (inten ? n.pointCount : 0));
        CHECK(c->stationIdx.size() == n.pointCount);
        // alle Punkte liegen im Wuerfel des Knotens
        for (size_t k = 0; k < c->pointCount(); ++k) {
            for (int a = 0; a < 3; ++a) {
                const float v = c->xyz[3 * k + static_cast<size_t>(a)];
                CHECK(v >= n.center[a] - n.half - 1e-3f && v <= n.center[a] + n.half + 1e-3f);
            }
            if (twoStations) CHECK(c->stationIdx[k] == 4u || c->stationIdx[k] == 5u);
            else CHECK(c->stationIdx[k] == 4u);
        }
    }
    CHECK(sum == 360000);
    CHECK(f->nodes().size() > 8);
    CHECK(maxLevel >= 1);
    std::printf("  rgb=%d int=%d st2=%d: %zu Knoten, %zu Blaetter, Tiefe %zu\n", rgb, inten, twoStations,
                f->nodes().size(), leaves, maxLevel);

    // Die Wurzel ist eine duenne Stichprobe: deutlich weniger als alle Punkte
    CHECK(f->nodes()[0].pointCount < 40000);
    CHECK(f->nodes()[0].pointCount > 100);
    f.reset();
    fs::remove(file);
}

void testTemporaryAndRelocate()
{
    const fs::path a = fs::temp_directory_path() / "pf_tmp_a.pfo";
    const fs::path b = fs::temp_directory_path() / "pf_tmp_b.pfo";
    auto chunks = makeChunks(30000, 1, true, false, false);
    std::string err;
    CHECK(buildOctree(chunks, a, OctreeParams{}, nullptr, &err));
    {
        auto f = OctreeFile::open(a, &err, /*temporary=*/true);
        CHECK(f && f->isTemporary());
        fs::copy_file(a, b, fs::copy_options::overwrite_existing);
        CHECK(f->relocate(b, &err));
        CHECK(!f->isTemporary());
        fs::remove(a);                       // alte Datei weg, lesen muss von b gehen
        CHECK(f->readNode(0) != nullptr);
        CHECK(f->path() == b);
    }
    CHECK(fs::exists(b));                    // nicht mehr temporaer: bleibt bestehen
    fs::remove(b);

    // storeAt: temporaer = verschieben, sonst kopieren
    {
        const fs::path dir = fs::temp_directory_path() / "pf_store_dir";
        fs::remove_all(dir);
        chunks = makeChunks(20000, 1, true, true, false);
        CHECK(buildOctree(chunks, a, OctreeParams{}, nullptr, &err));
        auto f = OctreeFile::open(a, &err, true);
        CHECK(f != nullptr);
        const fs::path t1 = dir / "sub" / "x.pfo";
        CHECK(f->storeAt(t1, &err));
        CHECK(!f->isTemporary() && f->path() == t1 && fs::exists(t1) && !fs::exists(a));
        CHECK(f->readNode(0) != nullptr);
        CHECK(f->storeAt(t1, &err));                  // schon dort: nichts zu tun
        const fs::path t2 = dir / "y.pfo";
        CHECK(f->storeAt(t2, &err));                  // nicht temporaer: kopieren
        CHECK(fs::exists(t1) && fs::exists(t2) && f->path() == t2);
        CHECK(f->readNode(0) != nullptr);
        CHECK(!fs::exists(t2.string() + ".part"));
        f.reset();
        CHECK(fs::exists(t2));                        // bleibt bestehen
        fs::remove_all(dir);
    }

    // temporaer: wird beim Zerstoeren geloescht
    chunks = makeChunks(5000, 1, false, false, false);
    CHECK(buildOctree(chunks, a, OctreeParams{}, nullptr, &err));
    { auto f = OctreeFile::open(a, &err, true); CHECK(f != nullptr); }
    CHECK(!fs::exists(a));
}

void testCancelAndErrors()
{
    const fs::path file = fs::temp_directory_path() / "pf_cancel.pfo";
    auto chunks = makeChunks(200000, 2, false, false, false);
    Cancel prog;
    prog.cancelAt = 30;
    std::string err;
    CHECK(!buildOctree(chunks, file, OctreeParams{}, &prog, &err));
    CHECK(!fs::exists(file));

    std::vector<std::shared_ptr<PointCloudChunk>> none;
    CHECK(!buildOctree(none, file, OctreeParams{}, nullptr, &err));

    CHECK(OctreeFile::open(fs::temp_directory_path() / "gibt_es_nicht.pfo", &err) == nullptr);
    // Datei mit falschem Inhalt
    { std::FILE* f = std::fopen(file.string().c_str(), "wb"); std::fputs("das ist kein octree und viel zu kurz", f); std::fclose(f); }
    CHECK(OctreeFile::open(file, &err) == nullptr);
    fs::remove(file);
}

// Identische Punkte duerfen nicht endlos rekursieren
void testDuplicates()
{
    const fs::path file = fs::temp_directory_path() / "pf_dup.pfo";
    auto ch = std::make_shared<PointCloudChunk>();
    for (int i = 0; i < 100000; ++i) { ch->xyz.insert(ch->xyz.end(), {1.f, 2.f, 3.f}); ch->stationIdx.push_back(0); }
    std::vector<std::shared_ptr<PointCloudChunk>> chunks{ch};
    std::string err;
    CHECK(buildOctree(chunks, file, OctreeParams{}, nullptr, &err));
    auto f = OctreeFile::open(file, &err);
    CHECK(f != nullptr);
    if (f) { size_t sum = 0; for (auto& n : f->nodes()) sum += n.pointCount; CHECK(sum == 100000); }
    f.reset();
    fs::remove(file);
}

// Perspektivische Kamera ueber der Flaeche: Auswahl nach Bildschirmgroesse
std::array<double, 16> perspective(double fovy, double aspect, double zn, double zf)
{
    const double f = 1.0 / std::tan(fovy * 0.5);
    return {f / aspect, 0, 0, 0,
            0, f, 0, 0,
            0, 0, (zf + zn) / (zn - zf), 2 * zf * zn / (zn - zf),
            0, 0, -1, 0};
}
std::array<double, 16> mul(const std::array<double, 16>& a, const std::array<double, 16>& b)
{
    std::array<double, 16> r{};
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) for (int k = 0; k < 4; ++k) r[i * 4 + j] += a[i * 4 + k] * b[k * 4 + j];
    return r;
}
std::array<double, 16> translate(double x, double y, double z)
{
    return {1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z, 0, 0, 0, 1};
}

void testSelection()
{
    const fs::path file = fs::temp_directory_path() / "pf_sel.pfo";
    auto chunks = makeChunks(250000, 4, false, false, false);    // 1 Mio Punkte auf 100x100 m
    OctreeParams prm; prm.leafPoints = 20000;
    std::string err;
    CHECK(buildOctree(chunks, file, prm, nullptr, &err));
    auto f = OctreeFile::open(file, &err);
    CHECK(f != nullptr);
    if (!f) return;

    const double fovy = 60.0 * 3.14159265358979 / 180.0;
    const double H = 1000, focal = (H / 2) / std::tan(fovy / 2);
    const auto proj = perspective(fovy, 1.6, 0.1, 5000);

    auto run = [&](double camZ, double camX, size_t budget, double minPx) {
        // Kamera blickt entlang -z; die Welt wird um (-camX, 0, -camZ) verschoben
        const auto view = translate(-camX, 0, -camZ);
        OctreeSource src{f.get(), mul(proj, view)};
        SelectionParams sp;
        sp.focalPx = focal; sp.pointBudget = budget; sp.minSpacingPx = minPx;
        auto sel = selectNodes({src}, sp);
        size_t pts = 0;
        std::set<uint32_t> seen;
        for (auto& s : sel) {
            pts += f->nodes()[s.node].pointCount;
            // Vorfahren kommen vor ihren Kindern
            const int p = f->nodes()[s.node].parent;
            if (p >= 0) CHECK(seen.count(static_cast<uint32_t>(p)) == 1);
            seen.insert(s.node);
        }
        return std::pair<size_t, size_t>(sel.size(), pts);
    };

    const auto far = run(400, 0, 10'000'000, 1.5);     // weit weg: wenig Detail
    const auto near = run(15, 0, 10'000'000, 1.5);     // nah: nur ein Ausschnitt, mehr Detail
    const auto all = run(100, 0, 10'000'000, 0.0001);   // alles verfeinern
    const auto capped = run(100, 0, 50'000, 0.0001);    // Budget begrenzt
    std::printf("  weit: %zu Knoten %zu Punkte | nah: %zu / %zu | alles: %zu / %zu | Budget 50k: %zu / %zu\n",
                far.first, far.second, near.first, near.second, all.first, all.second, capped.first, capped.second);
    {
        // Abstand in Pixeln: aus der Ferne groesser als aus der Naehe (gleiche Stichprobe, mehr Pixel je Meter)
        const auto sel = [&](double camZ) {
            OctreeSource src{f.get(), mul(proj, translate(0, 0, -camZ))};
            SelectionParams sp; sp.focalPx = focal; sp.pointBudget = 10'000'000; sp.minSpacingPx = 1.5;
            const auto picked = selectNodes({src}, sp);
            return estimateSpacingPx({src}, picked, focal);
        };
        const double nearPx = sel(15), farPx = sel(400);
        std::printf("  Abstand px: nah %.2f weit %.2f\n", nearPx, farPx);
        CHECK(nearPx > 0 && farPx > 0);
        CHECK(estimateSpacingPx({}, {}, focal) == 0);
    }
    CHECK(far.second < all.second);
    CHECK(all.second <= 1'000'000);
    CHECK(all.second > 900'000);                      // alles sichtbar aus 100 m (fovy 60, 160 x 100 m Sicht) - nahezu alles
    CHECK(capped.second <= 50'000 + 40'000);          // Budget plus hoechstens ein Knoten Ueberlauf
    CHECK(capped.first >= 1);
    // Blick weg von der Wolke: nichts sichtbar
    {
        const auto view = translate(-10000, 0, -100);
        OctreeSource src{f.get(), mul(proj, view)};
        SelectionParams sp; sp.focalPx = focal;
        CHECK(selectNodes({src}, sp).empty());
    }
    // Hinter der Kamera: Kamera steht bei z=-100 und blickt weg
    {
        const auto view = translate(0, 0, 100);
        OctreeSource src{f.get(), mul(proj, view)};
        SelectionParams sp; sp.focalPx = focal;
        CHECK(selectNodes({src}, sp).empty());
    }
    // Begrenzung durch einen Quader: nur Knoten, die ihn beruehren
    {
        const auto& root = f->nodes()[0];
        const double cx = root.center[0], cy = root.center[1], cz = root.center[2], h = root.half;
        auto runClip = [&](const std::array<double, 6>& box) {
            OctreeSource src{f.get(), mul(proj, translate(0, 0, -100))};
            src.toScene = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            SelectionParams sp;
            sp.focalPx = focal; sp.pointBudget = 10'000'000; sp.minSpacingPx = 0.0001;
            sp.clip = true; sp.clipRegions = {{box, 0.0}};
            size_t pts = 0;
            for (const auto& sel : selectNodes({src}, sp))
                pts += f->nodes()[sel.node].pointCount;
            return pts;
        };
        const size_t full = runClip({cx - h, cx + h, cy - h, cy + h, cz - h, cz + h});
        const size_t quarter = runClip({cx - h, cx, cy - h, cy, cz - h, cz + h});
        const size_t none = runClip({cx + h + 10, cx + h + 20, cy - h, cy + h, cz - h, cz + h});
        std::printf("  Quader: voll %zu | Viertel %zu | ausserhalb %zu\n", full, quarter, none);
        CHECK(full * 10 >= all.second * 9);
        CHECK(quarter > 0 && quarter * 10 < full * 7);
        CHECK(none == 0);
        // Gedrehter Quader: um 90 Grad gedreht ist ein schmaler Streifen entlang X ein Streifen entlang Y
        auto runYaw = [&](const std::array<double, 6>& box, double yaw) {
            OctreeSource src{f.get(), mul(proj, translate(0, 0, -100))};
            src.toScene = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            SelectionParams sp;
            sp.focalPx = focal; sp.pointBudget = 10'000'000; sp.minSpacingPx = 0.0001;
            sp.clip = true; sp.clipRegions = {{box, yaw}};
            size_t pts = 0;
            for (const auto& sel : selectNodes({src}, sp))
                pts += f->nodes()[sel.node].pointCount;
            return pts;
        };
        const std::array<double, 6> strip = {cx - h, cx + h, cy - h * 0.1, cy + h * 0.1, cz - h, cz + h};
        const size_t s0 = runYaw(strip, 0.0), s90 = runYaw(strip, 1.5707963267948966);
        std::printf("  Streifen: Yaw 0 %zu | Yaw 90 Grad %zu\n", s0, s90);
        CHECK(s0 > 0 && s90 > 0 && s0 * 10 < full * 8);
        // Mehrere Quader: die Vereinigung beruehrt mindestens so viele Knoten wie jeder einzelne
        {
            OctreeSource src{f.get(), mul(proj, translate(0, 0, -100))};
            src.toScene = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            SelectionParams sp;
            sp.focalPx = focal; sp.pointBudget = 10'000'000; sp.minSpacingPx = 0.0001;
            sp.clip = true; sp.clipRegions = {{strip, 0.0}, {strip, 1.5707963267948966}};
            size_t pts = 0;
            for (const auto& sel : selectNodes({src}, sp))
                pts += f->nodes()[sel.node].pointCount;
            std::printf("  Zwei Quader: %zu\n", pts);
            CHECK(pts >= s0 && pts >= s90);
        }
    }
    f.reset();
    fs::remove(file);
}

}  // namespace

#ifdef PF_LOCAL_TEST
int main()
{
    std::puts("RoundTrip");
    testRoundTrip(false, false, false);
    testRoundTrip(true, true, true);
    testRoundTrip(true, false, false);
    std::puts("Temporaer/Relocate"); testTemporaryAndRelocate();
    std::puts("Abbruch/Fehler"); testCancelAndErrors();
    std::puts("Doppelte Punkte"); testDuplicates();
    std::puts("Auswahl"); testSelection();
    std::printf(g_fail ? "%d FEHLER\n" : "alles ok\n", g_fail);
    return g_fail ? 1 : 0;
}
#else
class TestOctree : public QObject {
    Q_OBJECT
private slots:
    void roundTrip() { g_fail = 0; testRoundTrip(false, false, false); testRoundTrip(true, true, true); QCOMPARE(g_fail, 0); }
    void temporaryAndRelocate() { g_fail = 0; testTemporaryAndRelocate(); QCOMPARE(g_fail, 0); }
    void cancelAndErrors() { g_fail = 0; testCancelAndErrors(); QCOMPARE(g_fail, 0); }
    void duplicates() { g_fail = 0; testDuplicates(); QCOMPARE(g_fail, 0); }
    void selection() { g_fail = 0; testSelection(); QCOMPARE(g_fail, 0); }
};
QTEST_APPLESS_MAIN(TestOctree)
#include "test_octree.moc"
#endif
