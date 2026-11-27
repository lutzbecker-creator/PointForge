#pragma once
// Setzt Pinhole-Bilder (z. B. die sechs Wuerfelseiten eines Scanners) zu einem equirektangularen 360-Grad-Bild zusammen.
// Reine Rechnung ohne Qt und libE57Format, damit sie getestet werden kann. Das Entschluesseln der JPEG-Daten und das
// Speichern uebernimmt das Plugin.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace pc::ioe57 {

struct CamFace {
    int w = 0, h = 0;
    std::vector<uint8_t> rgb;               // 3 Bytes je Pixel, Zeile fuer Zeile, oben links beginnend
    double fx = 1, fy = 1;                  // Brennweite in Pixeln
    double cx = 0, cy = 0;                  // Hauptpunkt in Pixeln (von oben links)
    std::array<double, 9> R{1, 0, 0, 0, 1, 0, 0, 0, 1};   // Kamera -> Scanner-System, zeilenweise
};

// MinusZ: Kamera blickt entlang -Z, +X rechts, +Y oben (E57-Norm). PlusZ: Blick entlang +Z, +X rechts, +Y unten (OpenCV).
enum class CamModel { MinusZ, PlusZ };

// Farbe in Richtung d (Scanner-System) lesen. Es gewinnt die Kamera, die am genauesten in diese Richtung blickt.
inline bool sampleFaces(const std::vector<CamFace>& faces, CamModel model, double dx, double dy, double dz, uint8_t* out)
{
    const double len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len < 1e-12)
        return false;
    dx /= len; dy /= len; dz /= len;
    const CamFace* best = nullptr;
    double bestFwd = 0, bu = 0, bv = 0;
    for (const CamFace& f : faces) {
        const auto& R = f.R;
        const double cxd = R[0] * dx + R[3] * dy + R[6] * dz;     // R^T * d
        const double cyd = R[1] * dx + R[4] * dy + R[7] * dz;
        const double czd = R[2] * dx + R[5] * dy + R[8] * dz;
        const double fwd = model == CamModel::MinusZ ? -czd : czd;
        if (fwd <= 1e-6 || fwd <= bestFwd)
            continue;
        const double u = f.cx + f.fx * cxd / fwd;
        const double v = model == CamModel::MinusZ ? f.cy - f.fy * cyd / fwd : f.cy + f.fy * cyd / fwd;
        if (u < 0 || v < 0 || u > f.w - 1 || v > f.h - 1)
            continue;
        best = &f; bestFwd = fwd; bu = u; bv = v;
    }
    if (!best)
        return false;
    const int u0 = std::min(static_cast<int>(bu), best->w - 1), v0 = std::min(static_cast<int>(bv), best->h - 1);
    const int u1 = std::min(u0 + 1, best->w - 1), v1 = std::min(v0 + 1, best->h - 1);
    const double tu = bu - u0, tv = bv - v0;
    auto px = [&](int x, int y, int c) {
        return static_cast<double>(best->rgb[(static_cast<size_t>(y) * static_cast<size_t>(best->w) + static_cast<size_t>(x)) * 3 + static_cast<size_t>(c)]);
    };
    for (int c = 0; c < 3; ++c) {
        const double a = (1 - tu) * px(u0, v0, c) + tu * px(u1, v0, c);
        const double b = (1 - tu) * px(u0, v1, c) + tu * px(u1, v1, c);
        out[c] = static_cast<uint8_t>((1 - tv) * a + tv * b + 0.5);
    }
    return true;
}

// Mittlere Farbabweichung (0..255) zwischen Scanpunkten (xyz im Scanner-System, rgb) und dem zusammengesetzten Bild.
// Gibt 1e9 zurueck, wenn zu wenige Punkte im Bild liegen.
inline double scoreFaces(const std::vector<CamFace>& faces, CamModel model, const std::vector<float>& xyz,
                         const std::vector<uint8_t>& rgb)
{
    double sum = 0;
    size_t n = 0;
    const size_t count = xyz.size() / 3;
    for (size_t i = 0; i < count; ++i) {
        uint8_t c[3];
        if (!sampleFaces(faces, model, xyz[3 * i], xyz[3 * i + 1], xyz[3 * i + 2], c))
            continue;
        sum += (std::abs(c[0] - rgb[3 * i]) + std::abs(c[1] - rgb[3 * i + 1]) + std::abs(c[2] - rgb[3 * i + 2])) / 3.0;
        ++n;
    }
    return n < 50 ? 1e9 : sum / static_cast<double>(n);
}

// Equirektangulares Bild: +X in der Bildmitte, +Y links, +Z oben (wie PanoramaBuilder/PanoramaWindow).
inline std::vector<uint8_t> composeEquirect(const std::vector<CamFace>& faces, CamModel model, int width, int height,
                                            uint8_t bgR = 40, uint8_t bgG = 40, uint8_t bgB = 46)
{
    constexpr double kPi = 3.14159265358979323846;
    std::vector<uint8_t> out(static_cast<size_t>(width) * static_cast<size_t>(height) * 3);
    for (int y = 0; y < height; ++y) {
        const double el = (0.5 - (y + 0.5) / height) * kPi;
        const double ce = std::cos(el), se = std::sin(el);
        for (int x = 0; x < width; ++x) {
            const double az = (0.5 - (x + 0.5) / width) * 2.0 * kPi;
            uint8_t c[3] = {bgR, bgG, bgB};
            sampleFaces(faces, model, ce * std::cos(az), ce * std::sin(az), se, c);
            uint8_t* p = &out[(static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 3];
            p[0] = c[0]; p[1] = c[1]; p[2] = c[2];
        }
    }
    return out;
}

}  // namespace pc::ioe57
