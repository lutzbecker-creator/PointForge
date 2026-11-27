#pragma once
// Reine Umrechnungen fuer den E57-Import, ohne libE57Format, damit sie getestet werden koennen.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace pc::ioe57 {

// E57-Pose (Quaternion w x y z, Verschiebung) als 4x4-Matrix, spaltenweise (wie Eigen).
// Nicht normierte Quaternionen werden normiert, ein Nullquaternion gilt als Einheit.
inline std::array<double, 16> poseToMatrix(double w, double x, double y, double z,
                                           double tx, double ty, double tz)
{
    const double n = std::sqrt(w * w + x * x + y * y + z * z);
    if (n < 1e-12) { w = 1; x = y = z = 0; }
    else { w /= n; x /= n; y /= n; z /= n; }
    const double r00 = 1 - 2 * (y * y + z * z), r01 = 2 * (x * y - w * z), r02 = 2 * (x * z + w * y);
    const double r10 = 2 * (x * y + w * z), r11 = 1 - 2 * (x * x + z * z), r12 = 2 * (y * z - w * x);
    const double r20 = 2 * (x * z - w * y), r21 = 2 * (y * z + w * x), r22 = 1 - 2 * (x * x + y * y);
    return {r00, r10, r20, 0.0,
            r01, r11, r21, 0.0,
            r02, r12, r22, 0.0,
            tx,  ty,  tz,  1.0};
}

inline bool isIdentityPose(double w, double x, double y, double z, double tx, double ty, double tz)
{
    const double n = std::sqrt(w * w + x * x + y * y + z * z);
    if (n < 1e-12)
        return tx == 0 && ty == 0 && tz == 0;
    const double eps = 1e-12;
    return std::fabs(std::fabs(w) / n - 1.0) < eps && tx == 0 && ty == 0 && tz == 0;
}

// Kugelkoordinaten (Entfernung, Azimut, Elevation in Radiant) nach x y z (E57: x = r cos(el) cos(az)).
inline void sphericalToCartesian(double range, double azimuth, double elevation,
                                 double& x, double& y, double& z)
{
    const double ce = std::cos(elevation);
    x = range * ce * std::cos(azimuth);
    y = range * ce * std::sin(azimuth);
    z = range * std::sin(elevation);
}

// Farbwert auf 0..255 skalieren. maxValue ist das Maximum aus den Farbgrenzen der Datei (0 = unbekannt).
inline uint8_t scaleColor(double value, double maxValue)
{
    const double m = maxValue > 0.0 ? maxValue : 255.0;
    return static_cast<uint8_t>(std::clamp(value * 255.0 / m, 0.0, 255.0) + 0.5);
}

// Intensitaet auf 0..1 normieren, wenn die Datei Grenzen angibt, sonst unveraendert lassen.
inline float normalizeIntensity(double value, double lo, double hi)
{
    if (hi > lo)
        return static_cast<float>(std::clamp((value - lo) / (hi - lo), 0.0, 1.0));
    return static_cast<float>(value);
}

}  // namespace pc::ioe57
