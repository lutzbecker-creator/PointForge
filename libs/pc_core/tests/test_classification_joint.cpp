#include <pc/core/ClassificationRun.h>
#include <cstdio>
#include <filesystem>
#include <random>
using namespace pc::core;
static std::shared_ptr<OctreeFile> mk(std::vector<float> xyz, const char* name)
{
    auto ch = std::make_shared<PointCloudChunk>();
    ch->origin = pc::base::Vec3d(0, 0, 0);
    ch->xyz = std::move(xyz);
    ch->stationIdx.assign(ch->pointCount(), 0);
    std::vector<std::shared_ptr<PointCloudChunk>> v{ch};
    OctreeParams prm; prm.leafPoints = 20000;
    std::string err;
    const std::filesystem::path f = (std::filesystem::temp_directory_path() / name).string();
    std::filesystem::remove(f.string() + ".pfc");
    buildOctree(v, f, prm, nullptr, &err);
    return OctreeFile::open(f, &err);
}
int main()
{
    std::mt19937 g(9);
    std::uniform_real_distribution<float> u(0.f, 1.f);
    std::vector<float> a, b;
    for (int i = 0; i < 300000; ++i) a.insert(a.end(), {u(g) * 40, u(g) * 40, 0.f});          // Boden aussen und Erdgeschoss
    for (int i = 0; i < 60000; ++i) b.insert(b.end(), {u(g) * 8, 10 + u(g) * 6, 3.f});         // Zwischendecke in 3 m (Scan im Obergeschoss), Welt x 10..18
    auto A = mk(a, "ja.pfo"), B = mk(b, "jb.pfo");
    std::string err;
    auto ra = A->openReader(), rb = B->openReader();
    // einzeln: Zwischendecke = Boden (der Fehler aus der Praxis)
    ClassifyStats s1;
    classifyOctree(*rb, *B, ClassifyParams{}, nullptr, &s1, &err);
    std::printf("einzeln: Decke als Boden %.1f %%\n", 100.0 * s1.counts[2] / s1.total);
    std::vector<ClassifyInput> in(2);
    in[0].reader = ra.get(); in[0].target = A.get();
    in[1].reader = rb.get(); in[1].target = B.get();
    in[1].toWorld[3] = 10.0;
    std::vector<ClassifyStats> st;
    if (!classifyOctrees(in, ClassifyParams{}, nullptr, &st, &err)) { std::printf("Fehler %s\n", err.c_str()); return 1; }
    std::printf("gemeinsam: Decke Bauten %.1f %% Boden %.1f %%; Scan A Boden %.1f %%\n", 100.0 * st[1].counts[6] / st[1].total,
                100.0 * st[1].counts[2] / st[1].total, 100.0 * st[0].counts[2] / st[0].total);
    const bool ok = st[1].counts[6] > 0.8 * st[1].total && st[0].counts[2] > 0.95 * st[0].total && B->hasClasses();
    std::printf(ok ? "OK\n" : "FEHLER\n");
    return ok ? 0 : 1;
}
