#include <pc/core/Panorama.h>
#include <pc/core/TargetDetect.h>
#include <algorithm>
#include <cmath>

namespace pc::core {

namespace {

// Dreht ein Float-Bild (Entfernung, < 0 = leer) wie rotateEquirect, aber mit dem naechsten Pixel (Kanten bleiben scharf).
// R: zeilenweise 3x3; die Richtung eines Ausgabepixels wird mit R in die Richtung im Quellbild umgerechnet.
std::vector<float> rotateDepthNearest(const std::vector<float>& src, int w, int h, const double R[9])
{
    std::vector<float> out(src.size(), -1.f);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            double d[3], l[3], px, py;
            panoramaDirection(x + 0.5, y + 0.5, w, h, d);
            for (int i = 0; i < 3; ++i)
                l[i] = R[i * 3] * d[0] + R[i * 3 + 1] * d[1] + R[i * 3 + 2] * d[2];
            panoramaPixel(l, w, h, px, py);
            int sx = static_cast<int>(std::floor(px)), sy = static_cast<int>(std::floor(py));
            sx = ((sx % w) + w) % w;
            sy = std::clamp(sy, 0, h - 1);
            out[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] = src[static_cast<size_t>(sy) * static_cast<size_t>(w) + static_cast<size_t>(sx)];
        }
    return out;
}

void transpose(const double R[9], double T[9])
{
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            T[i * 3 + j] = R[j * 3 + i];
}

bool isIdentity(const double R[9])
{
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            if (std::abs(R[i * 3 + j] - (i == j ? 1.0 : 0.0)) > 1e-9)
                return false;
    return true;
}

}  // namespace

PanoramaStore panoramaStoreFromWorld(const std::vector<uint8_t>& intensity, const std::vector<float>& depth, int w, int h, const double Rws[9])
{
    PanoramaStore s;
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    if (w < 2 || h < 2 || depth.size() != n)
        return s;
    s.w = w;
    s.h = h;
    double Rsw[9];
    transpose(Rws, Rsw);                        // Scanner -> Welt: so wird im Weltbild nachgeschlagen
    const bool id = isIdentity(Rws);
    std::vector<float> d = id ? depth : rotateDepthNearest(depth, w, h, Rsw);
    s.depthMm.resize(n);
    for (size_t i = 0; i < n; ++i) {
        const float v = d[i];
        s.depthMm[i] = (v <= 0.f || v > 65.5f) ? 0 : static_cast<uint16_t>(std::lround(v * 1000.f));
    }
    if (intensity.size() == n) {
        s.hasIntensity = true;
        s.intensity = id ? intensity : rotateEquirect(intensity.data(), w, h, 1, Rsw);
    }
    return s;
}

void panoramaStoreToWorld(const PanoramaStore& s, const double Rws[9], std::vector<uint8_t>& intensity, std::vector<float>& depth)
{
    intensity.clear();
    depth.clear();
    if (s.empty())
        return;
    const size_t n = static_cast<size_t>(s.w) * static_cast<size_t>(s.h);
    std::vector<float> d(n);
    for (size_t i = 0; i < n; ++i)
        d[i] = s.depthMm[i] == 0 ? -1.f : static_cast<float>(s.depthMm[i]) * 0.001f;
    const bool id = isIdentity(Rws);
    depth = id ? std::move(d) : rotateDepthNearest(d, s.w, s.h, Rws);
    if (s.hasIntensity && s.intensity.size() == n)
        intensity = id ? s.intensity : rotateEquirect(s.intensity.data(), s.w, s.h, 1, Rws);
}

}  // namespace pc::core
