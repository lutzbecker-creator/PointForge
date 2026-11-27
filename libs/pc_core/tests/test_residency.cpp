// Test der Speicherplanung und des Zurueckladens eines Octrees in Bloecke. Mit -DPF_LOCAL_TEST ohne Qt Test.
#include <pc/core/Residency.h>
#include <cstdio>
#include <filesystem>
#include <random>
#include <set>

#ifndef PF_LOCAL_TEST
#include <QtTest>
#endif

using namespace pc::core;

namespace {
int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

void testPlan()
{
    const uint64_t GB = 1024ull * 1024 * 1024;
    // 3 Scans zu je 100 Mio. Punkte mit Farbe: 19 Byte -> je ca. 1,77 GB
    std::vector<ResidencyItem> items(3);
    for (auto& i : items) { i.points = 100'000'000; i.hasOctree = true; i.hasRgb = true; }
    CHECK(residentBytes(items[0]) == 100'000'000ull * 19);

    auto p = planResidency(items, ResidencyMode::Auto, 4 * GB, 16 * GB);   // passt nur einer? 1,77*2=3,5 <= 4
    CHECK(p[0] && p[1] && !p[2]);
    p = planResidency(items, ResidencyMode::Auto, 1 * GB, 16 * GB);
    CHECK(!p[0] && !p[1] && !p[2]);
    p = planResidency(items, ResidencyMode::Octree, 100 * GB, 16 * GB);
    CHECK(!p[0] && !p[1] && !p[2]);
    p = planResidency(items, ResidencyMode::Memory, 1 * GB, 16 * GB);       // Memory ignoriert das Budget, nicht den Rechner
    CHECK(p[0] && p[1] && p[2]);
    p = planResidency(items, ResidencyMode::Memory, 1 * GB, 4 * GB);        // 90 % von 4 GB = 3,6 GB -> zwei
    CHECK(p[0] && p[1] && !p[2]);
    // Datensaetze ohne Octree zaehlen gegen das Budget
    items[0].hasOctree = false;
    p = planResidency(items, ResidencyMode::Auto, 4 * GB, 16 * GB);
    CHECK(p[0] && p[1] && !p[2]);
    p = planResidency(items, ResidencyMode::Octree, 4 * GB, 16 * GB);
    CHECK(p[0] && !p[1] && !p[2]);
}

void testReadAll()
{
    namespace fs = std::filesystem;
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> u(0.f, 50.f);
    auto chunk = std::make_shared<PointCloudChunk>();
    const size_t n = 400'000;
    chunk->origin = pc::base::Vec3d(1000, 2000, 30);
    for (size_t i = 0; i < n; ++i) {
        chunk->xyz.push_back(u(rng)); chunk->xyz.push_back(u(rng)); chunk->xyz.push_back(u(rng) * 0.2f);
        chunk->rgb.push_back(uint8_t(i)); chunk->rgb.push_back(1); chunk->rgb.push_back(2);
        chunk->stationIdx.push_back(3);
    }
    std::vector<std::shared_ptr<PointCloudChunk>> in{chunk};
    const fs::path f = fs::temp_directory_path() / "pf_res_test.pfo";
    std::string err;
    OctreeParams prm; prm.leafPoints = 5000;
    CHECK(buildOctree(in, f, prm, nullptr, &err));
    auto oct = OctreeFile::open(f, &err, true);
    CHECK(oct != nullptr);
    if (!oct) return;
    std::vector<std::shared_ptr<PointCloudChunk>> out;
    CHECK(readAllNodes(*oct, out, nullptr, &err, 100'000));
    size_t total = 0;
    for (auto& c : out) {
        total += c->pointCount();
        CHECK(c->rgb.size() == c->pointCount() * 3);
        CHECK(c->stationIdx.size() == c->pointCount());
        CHECK(c->bounds.max[0] >= c->bounds.min[0]);
        CHECK(c->origin[0] == oct->origin()[0] && c->origin[2] == oct->origin()[2]);
    }
    CHECK(total == n);
    CHECK(out.size() >= 4 && out.size() <= 12);
}
}  // namespace

#ifdef PF_LOCAL_TEST
int main()
{
    testPlan();
    testReadAll();
    std::printf(g_fail ? "FAILED (%d)\n" : "OK\n", g_fail);
    return g_fail ? 1 : 0;
}
#else
class TestResidency : public QObject {
    Q_OBJECT
private slots:
    void plan() { testPlan(); QCOMPARE(g_fail, 0); }
    void readAll() { testReadAll(); QCOMPARE(g_fail, 0); }
};
QTEST_APPLESS_MAIN(TestResidency)
#include "test_residency.moc"
#endif
