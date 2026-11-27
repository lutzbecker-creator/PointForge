#include <pc/core/DemoData.h>
#include <algorithm>
#include <cstdint>
#include <random>

namespace pc::core {

PointCloudChunk makeDemoChunk()
{
    std::mt19937 rng(42);
    std::uniform_real_distribution<float> uni(0.f, 1.f);
    std::normal_distribution<float> noise(0.f, 0.01f);

    PointCloudChunk c;
    c.origin = {500000.0, 5400000.0, 500.0};     // grosse Koordinaten testen die float-Genauigkeit
    const int perStation = 100000;
    c.xyz.reserve(3u * 3u * perStation);

    for (uint32_t s = 0; s < 3; ++s) {
        for (int i = 0; i < perStation; ++i) {
            const float x = -5.f + 10.f * uni(rng) + 4.f * static_cast<float>(s);   // Standpunkte ueberlappen
            float y, z;
            if (i % 2 == 0) { y = -5.f + 10.f * uni(rng); z = noise(rng); }       // Boden
            else            { y = 5.f + noise(rng);       z = 3.f * uni(rng); }   // Wand
            c.xyz.insert(c.xyz.end(), {x, y, z});
            c.intensity.push_back(uni(rng));
            c.stationIdx.push_back(s);
        }
    }

    // Begrenzungsbox in Originalkoordinaten
    float mn[3] = {1e30f, 1e30f, 1e30f};
    float mx[3] = {-1e30f, -1e30f, -1e30f};
    for (size_t i = 0; i < c.pointCount(); ++i)
        for (int k = 0; k < 3; ++k) {
            mn[k] = std::min(mn[k], c.xyz[3 * i + k]);
            mx[k] = std::max(mx[k], c.xyz[3 * i + k]);
        }
    for (int k = 0; k < 3; ++k) {
        c.bounds.min[k] = c.origin[k] + mn[k];
        c.bounds.max[k] = c.origin[k] + mx[k];
    }
    return c;
}

}  // namespace pc::core
