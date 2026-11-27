#include <pc/core/Panorama.h>
#include <cmath>
#include <cstdio>
using namespace pc::core;
int main()
{
    const int W = 512, H = 256;
    std::vector<float> depth(static_cast<size_t>(W) * H);
    std::vector<uint8_t> gray(depth.size());
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {          // glatte Szene: Entfernung und Grau haengen weich von der Richtung ab
            const double az = (0.5 - (x + 0.5) / W) * 2 * 3.14159265358979, el = (0.5 - (y + 0.5) / H) * 3.14159265358979;
            depth[static_cast<size_t>(y) * W + x] = static_cast<float>(10.0 + 3.0 * std::cos(az) * std::cos(el) + 2.0 * std::sin(el));
            gray[static_cast<size_t>(y) * W + x] = static_cast<uint8_t>(128 + 100 * std::sin(el) * std::cos(2 * az));
        }
    const double c = std::cos(0.5), s = std::sin(0.5);
    const double R[9] = {c, -s, 0, s, c, 0, 0, 0, 1};     // 0,5 rad um Z
    int fails = 0;
    // identisch: unveraendert (bis auf Millimeter)
    {
        const double I[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        PanoramaStore st = panoramaStoreFromWorld(gray, depth, W, H, I);
        std::vector<uint8_t> g2; std::vector<float> d2;
        panoramaStoreToWorld(st, I, g2, d2);
        double maxd = 0;
        for (size_t i = 0; i < depth.size(); ++i) maxd = std::max<double>(maxd, std::abs(depth[i] - d2[i]));
        if (maxd > 0.0006 || g2 != gray) { std::printf("FAIL identity %.5f\n", maxd); ++fails; }
    }
    // Hin und zurueck mit Drehung: fast alle Pixel nahe am Original
    {
        PanoramaStore st = panoramaStoreFromWorld(gray, depth, W, H, R);
        std::vector<uint8_t> g2; std::vector<float> d2;
        panoramaStoreToWorld(st, R, g2, d2);
        size_t bad = 0, badg = 0;
        for (size_t i = 0; i < depth.size(); ++i) {
            if (std::abs(depth[i] - d2[i]) > 0.15) ++bad;
            if (std::abs(int(gray[i]) - int(g2[i])) > 20) ++badg;
        }
        std::printf("Hin und zurueck: Entfernung abweichend %.2f %%, Grau %.2f %%\n", 100.0 * bad / depth.size(), 100.0 * badg / depth.size());
        if (bad > depth.size() / 50 || badg > depth.size() / 50) { std::puts("FAIL roundtrip"); ++fails; }
        // gedrehte Fassung muss sich von der unveraenderten unterscheiden
        std::vector<uint8_t> g3; std::vector<float> d3;
        const double I[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        panoramaStoreToWorld(st, I, g3, d3);
        size_t diff = 0;
        for (size_t i = 0; i < depth.size(); ++i) if (std::abs(depth[i] - d3[i]) > 0.15) ++diff;
        if (diff < depth.size() / 10) { std::puts("FAIL rotation wirkungslos"); ++fails; }
    }
    // leer / zu weit
    {
        std::vector<float> d(static_cast<size_t>(W) * H, -1.f); d[5] = 70.f; d[6] = 12.345f;
        const double I[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        PanoramaStore st = panoramaStoreFromWorld({}, d, W, H, I);
        if (st.hasIntensity || st.depthMm[5] != 0 || st.depthMm[6] != 12345 || st.depthMm[0] != 0) { std::puts("FAIL leer/weit"); ++fails; }
    }
    std::puts(fails ? "FEHLER" : "OK");
    return fails ? 1 : 0;
}
