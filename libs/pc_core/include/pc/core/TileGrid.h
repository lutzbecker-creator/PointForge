#pragma once
#include <pc/core/ClipBox.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace pc::core {

// Raster aus gleich grossen Quadern (Ausschnitte), ausgehend von einem Startquader. Das Raster liegt im Koordinatensystem des
// (um die Hochachse gedrehten) Startquaders: Kachel (i,j) ist um i*Schritt in Richtung der lokalen X-Achse und j*Schritt in Richtung
// der lokalen Y-Achse verschoben, Schritt = Groesse - Ueberlappung (angrenzend: Ueberlappung 0). Die Hoehe (Z) bleibt gleich.
// Kachel (0,0) ist der Startquader selbst. Negative Anzahl gibt es nicht; Reihenfolge: zuerst X, dann Y (zeilenweise).
struct TileGridParams {
    std::array<double, 6> box{};      // Startquader (Weltkoordinaten)
    double yaw = 0.0;                 // Drehung des Startquaders (Bogenmass)
    double overlapX = 0.0;            // Ueberlappung in lokaler X-Richtung (Laengeneinheit, 0 = angrenzend)
    double overlapY = 0.0;
    int    countX = 1;
    int    countY = 1;
};

// Gueltig, wenn der Quader Ausdehnung hat, die Ueberlappung kleiner als die Groesse und nicht negativ ist und mindestens eine
// Kachel entsteht.
inline bool tileGridValid(const TileGridParams& p)
{
    const double sx = p.box[1] - p.box[0], sy = p.box[3] - p.box[2], sz = p.box[5] - p.box[4];
    return sx > 0 && sy > 0 && sz > 0 && p.overlapX >= 0 && p.overlapY >= 0 && p.overlapX < sx && p.overlapY < sy &&
           p.countX >= 1 && p.countY >= 1;
}

inline std::vector<ClipRegion> tileGridTiles(const TileGridParams& p)
{
    std::vector<ClipRegion> out;
    if (!tileGridValid(p))
        return out;
    const double sx = p.box[1] - p.box[0], sy = p.box[3] - p.box[2];
    const double stepX = sx - p.overlapX, stepY = sy - p.overlapY;
    const double cx = 0.5 * (p.box[0] + p.box[1]), cy = 0.5 * (p.box[2] + p.box[3]);
    const double c = std::cos(p.yaw), s = std::sin(p.yaw);
    out.reserve(static_cast<size_t>(p.countX) * static_cast<size_t>(p.countY));
    for (int j = 0; j < p.countY; ++j)
        for (int i = 0; i < p.countX; ++i) {
            const double lx = i * stepX, ly = j * stepY;      // Verschiebung im Koordinatensystem des Quaders
            const double wx = cx + c * lx - s * ly;           // zurueck in Weltkoordinaten (Umkehrung von clipToLocal)
            const double wy = cy + s * lx + c * ly;
            ClipRegion r;
            r.yaw = p.yaw;
            r.box = {wx - 0.5 * sx, wx + 0.5 * sx, wy - 0.5 * sy, wy + 0.5 * sy, p.box[4], p.box[5]};
            out.push_back(r);
        }
    return out;
}

// Anzahl der Kacheln je Richtung, damit das Raster vom Startquader aus (in +X/+Y des Quaders) die Flaeche extent
// (xmin,xmax,ymin,ymax,..) bis zum Rand abdeckt. Mindestens 1; bei ungueltigen Parametern 1.
inline void tileGridCover(const TileGridParams& p, const std::array<double, 6>& extent, int& nx, int& ny)
{
    nx = ny = 1;
    if (!tileGridValid(p))
        return;
    const double sx = p.box[1] - p.box[0], sy = p.box[3] - p.box[2];
    double maxLx = -1e300, maxLy = -1e300;
    for (int k = 0; k < 4; ++k) {
        double x = extent[(k & 1) ? 1 : 0], y = extent[(k & 2) ? 3 : 2];
        clipToLocal(p.box, p.yaw, x, y);                      // in das System des Startquaders
        maxLx = std::max(maxLx, x - p.box[0]);                // Abstand von der linken/unteren Kante des Startquaders
        maxLy = std::max(maxLy, y - p.box[2]);
    }
    auto count = [](double reach, double size, double step) {
        if (reach <= size)
            return 1;
        const double n = std::ceil((reach - size) / step - 1e-9) + 1.0;
        return static_cast<int>(std::min(n, 10000.0));
    };
    nx = count(maxLx, sx, sx - p.overlapX);
    ny = count(maxLy, sy, sy - p.overlapY);
}

}  // namespace pc::core
