#pragma once
#include <array>
#include <cmath>
#include <vector>

namespace pc::core {

// Begrenzungsquader: achsenparalleler Kasten (xmin,xmax,ymin,ymax,zmin,zmax), der um seine Mitte um die Hochachse (Z)
// gedreht ist. yaw in Bogenmass, gegen den Uhrzeigersinn von oben gesehen. yaw = 0 ist ein achsenparalleler Quader.

// Dreht einen Punkt (x,y) in das Koordinatensystem des Quaders (dann gilt der einfache Kastentest).
inline void clipToLocal(const std::array<double, 6>& b, double yaw, double& x, double& y)
{
    if (yaw == 0.0)
        return;
    const double cx = 0.5 * (b[0] + b[1]), cy = 0.5 * (b[2] + b[3]);
    const double dx = x - cx, dy = y - cy;
    const double c = std::cos(yaw), s = std::sin(yaw);
    x = cx + c * dx + s * dy;
    y = cy - s * dx + c * dy;
}

inline bool clipContains(const std::array<double, 6>& b, double yaw, double x, double y, double z)
{
    clipToLocal(b, yaw, x, y);
    return x >= b[0] && x <= b[1] && y >= b[2] && y <= b[3] && z >= b[4] && z <= b[5];
}

// Ein Quader samt Drehwinkel.
struct ClipRegion {
    std::array<double, 6> box{};
    double yaw = 0.0;
};

// Liegt der Punkt in mindestens einem Quader? Eine leere Liste bedeutet: keine Begrenzung.
inline bool clipContainsAny(const std::vector<ClipRegion>& r, double x, double y, double z)
{
    if (r.empty())
        return true;
    for (const ClipRegion& c : r)
        if (clipContains(c.box, c.yaw, x, y, z))
            return true;
    return false;
}

}  // namespace pc::core
