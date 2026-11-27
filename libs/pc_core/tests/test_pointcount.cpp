#include <pc/core/PointCount.h>
#include <cmath>
#include <cstdio>

using namespace pc::core;
#define CHECK(c) do { if (!(c)) { std::printf("FEHLER Zeile %d: %s\n", __LINE__, #c); return 1; } } while (0)

int main()
{
    // 10 x 10 Punkte im Abstand 1 m (z = 0..1), Ursprung der Datei bei (100, 200, 0), Datensatz um (5, 0, 0) verschoben
    auto chunk = std::make_shared<PointCloudChunk>();
    chunk->origin = pc::base::Vec3d(100, 200, 0);
    for (int i = 0; i < 10; ++i)
        for (int j = 0; j < 10; ++j) {
            chunk->xyz.push_back(static_cast<float>(i));
            chunk->xyz.push_back(static_cast<float>(j));
            chunk->xyz.push_back(0.5f);
        }
    CountSource s;
    s.T = pc::base::Matrix4d::Identity();
    s.T(0, 3) = 5.0;
    s.chunks.push_back(chunk);
    std::vector<CountSource> src{s};
    // Welt: x = 105..114, y = 200..209
    CHECK(countPointsInBox(src, {0, 1000, 0, 1000, -1, 1}, 0.0) == 100);
    CHECK(countPointsInBox(src, {104.5, 109.5, 199.5, 204.5, 0, 1}, 0.0) == 25);     // 5 x 5
    CHECK(countPointsInBox(src, {104.5, 109.5, 199.5, 204.5, 0.6, 1}, 0.0) == 0);    // zu hoch
    CHECK(countPointsInBox(src, {0, 10, 0, 10, 0, 1}, 0.0) == 0);                    // woanders
    // um 90 Grad gedreht um die eigene Mitte: gleiches Quadrat aus 5 x 5 Punkten, Mitte (107, 202)
    const double pi = 3.14159265358979323846;
    CHECK(countPointsInBox(src, {104.5, 109.5, 199.5, 204.5, 0, 1}, pi / 2) == 25);
    // schmales Rechteck 2 x 10 m (Mitte 109.5/204.5), um 90 Grad gedreht: wird 10 x 2
    CHECK(countPointsInBox(src, {108.5, 110.5, 199.5, 209.5, 0, 1}, 0.0) == 20);
    std::atomic<bool> stop{true};
    CHECK(countPointsInBox(src, {0, 1000, 0, 1000, -1, 1}, 0.0, &stop) == -1);
    std::puts("OK");
    return 0;
}
