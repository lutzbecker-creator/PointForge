#include <pc/core/CoordinateFit.h>
#include <algorithm>
#include <cmath>

namespace pc::core {

namespace {
constexpr double kPi = 3.14159265358979323846;

double percentile(std::vector<double>& v, double q)
{
    if (v.empty())
        return 0.0;
    const size_t k = std::min(v.size() - 1, static_cast<size_t>(q * static_cast<double>(v.size())));
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(k), v.end());
    return v[k];
}
}  // namespace

CoordinateFitResult fitCoordinateSystem(const std::vector<double>& xyz, const CoordinateFitOptions& opt)
{
    CoordinateFitResult R;
    const size_t n = xyz.size() / 3;
    if (n < opt.minPoints) {
        R.message = "Zu wenige Punkte für die automatische Erzeugung.";
        return R;
    }
    // ---- Hoehen: Boden und Decke als die unterste und oberste Haeufung
    std::vector<double> zs(n);
    for (size_t i = 0; i < n; ++i)
        zs[i] = xyz[3 * i + 2];
    std::vector<double> tmp = zs;
    const double zLo = percentile(tmp, 0.001), zHi = percentile(tmp, 0.999);
    const double binZ = 0.02;
    const int nb = std::max(1, static_cast<int>(std::ceil((zHi - zLo) / binZ)) + 1);
    std::vector<double> hist(static_cast<size_t>(nb), 0.0);
    for (double z : zs) {
        if (z < zLo || z > zHi)
            continue;
        hist[static_cast<size_t>(std::min(nb - 1, static_cast<int>((z - zLo) / binZ)))] += 1.0;
    }
    std::vector<double> sm(hist.size(), 0.0);                     // glaetten (+-2 Klassen)
    for (int i = 0; i < nb; ++i) {
        double s = 0; int c = 0;
        for (int k = -2; k <= 2; ++k)
            if (i + k >= 0 && i + k < nb) { s += hist[static_cast<size_t>(i + k)]; ++c; }
        sm[static_cast<size_t>(i)] = s / c;
    }
    const double peak = *std::max_element(sm.begin(), sm.end());
    int iFloor = 0, iCeil = nb - 1;
    while (iFloor < nb - 1 && sm[static_cast<size_t>(iFloor)] < 0.3 * peak) ++iFloor;
    while (iCeil > 0 && sm[static_cast<size_t>(iCeil)] < 0.3 * peak) --iCeil;
    R.floorZ = zLo + iFloor * binZ;
    R.ceilingZ = zLo + iCeil * binZ;
    double wLo, wHi;
    if (R.ceilingZ - R.floorZ > 2.0 * opt.wallMargin + 0.5) {
        wLo = R.floorZ + opt.wallMargin;
        wHi = R.ceilingZ - opt.wallMargin;
    } else {                                                        // kein Boden/Decke erkennbar: mittleres Drittel der Hoehen
        R.floorZ = R.ceilingZ = zLo;
        wLo = zLo + 0.33 * (zHi - zLo);
        wHi = zLo + 0.66 * (zHi - zLo);
        R.message = "Boden und Decke nicht erkennbar; Z-Ursprung auf die tiefsten Punkte gesetzt.";
    }
    // ---- Wandpunkte (Stichprobe) und Richtung: Waende liegen in Richtung der Achsen, wenn die Histogramme der Koordinaten u und v
    // scharfe Spitzen haben (viele Punkte in derselben Klasse). Grobsuche 0..90 Grad, dann Verfeinerung.
    std::vector<double> wx, wy;
    {
        size_t cnt = 0;
        for (size_t i = 0; i < n; ++i) {
            const double z = xyz[3 * i + 2];
            if (z >= wLo && z <= wHi)
                ++cnt;
        }
        const size_t step = std::max<size_t>(1, cnt / 400000);
        size_t k = 0;
        for (size_t i = 0; i < n; ++i) {
            const double z = xyz[3 * i + 2];
            if (z < wLo || z > wHi)
                continue;
            if ((k++ % step) == 0) {
                wx.push_back(xyz[3 * i]);
                wy.push_back(xyz[3 * i + 1]);
            }
        }
    }
    if (wx.size() < 200) {
        R.message = "Keine Punkte im Wandbereich gefunden.";
        return R;
    }
    double mx = 0, my = 0;
    for (size_t i = 0; i < wx.size(); ++i) { mx += wx[i]; my += wy[i]; }
    mx /= static_cast<double>(wx.size()); my /= static_cast<double>(wx.size());
    double ext = 1e-6;
    for (size_t i = 0; i < wx.size(); ++i)
        ext = std::max(ext, std::max(std::fabs(wx[i] - mx), std::fabs(wy[i] - my)));
    const double bin = std::max(0.03, 2.0 * ext * 1.5 / 20000.0);
    const size_t nbin = static_cast<size_t>(std::ceil(2.0 * ext * 1.5 / bin)) + 4;
    std::vector<double> hu(nbin), hv(nbin);
    auto score = [&](double a) {
        std::fill(hu.begin(), hu.end(), 0.0);
        std::fill(hv.begin(), hv.end(), 0.0);
        const double c = std::cos(a), sn = std::sin(a), off = ext * 1.5;
        for (size_t i = 0; i < wx.size(); ++i) {
            const double dx = wx[i] - mx, dy = wy[i] - my;
            const double u = c * dx + sn * dy, v = -sn * dx + c * dy;
            hu[static_cast<size_t>((u + off) / bin)] += 1.0;
            hv[static_cast<size_t>((v + off) / bin)] += 1.0;
        }
        double sc = 0;
        for (size_t b = 0; b < nbin; ++b)
            sc += hu[b] * hu[b] + hv[b] * hv[b];
        return sc;
    };
    std::vector<double> coarse;
    double best = -1, bestA = 0;
    for (int d = 0; d < 90; ++d) {
        const double a = (d - 45) * kPi / 180.0;               // -45..44 Grad
        const double sc = score(a);
        coarse.push_back(sc);
        if (sc > best) { best = sc; bestA = a; }
    }
    // Verfeinern: +-1.5 Grad in 0.1-Schritten, dann +-0.1 Grad in 0.01-Schritten
    double a0 = bestA;
    for (int pass = 0; pass < 2; ++pass) {
        const double span = pass == 0 ? 1.5 : 0.1, stp = pass == 0 ? 0.1 : 0.01;
        double bA = a0, bS = -1;
        for (double d = -span; d <= span + 1e-9; d += stp) {
            const double a = a0 + d * kPi / 180.0;
            const double sc = score(a);
            if (sc > bS) { bS = sc; bA = a; }
        }
        a0 = bA;
        best = std::max(best, bS);
    }
    std::vector<double> sorted = coarse;
    std::sort(sorted.begin(), sorted.end());
    const double median = sorted[sorted.size() / 2];
    R.confidence = best > 0 ? std::clamp((best - median) / best, 0.0, 1.0) : 0.0;
    double yaw = a0;
    while (yaw > kPi / 4.0) yaw -= kPi / 2.0;
    while (yaw <= -kPi / 4.0) yaw += kPi / 2.0;
    R.yawDeg = yaw * 180.0 / kPi;
    if (R.confidence < 0.25) {
        R.message = "Die Wandrichtungen sind nicht eindeutig (vermutlich keine rechtwinkligen Räume).";
        R.ok = false;
        return R;
    }
    // ---- Ursprung: linke untere Ecke des Grundrisses im neuen System
    const double ca = std::cos(yaw), sa = std::sin(yaw);
    std::vector<double> us(n), vs(n);
    for (size_t i = 0; i < n; ++i) {
        us[i] = ca * xyz[3 * i] + sa * xyz[3 * i + 1];
        vs[i] = -sa * xyz[3 * i] + ca * xyz[3 * i + 1];
    }
    const double u0 = percentile(us, 0.005), v0 = percentile(vs, 0.005);
    R.originX = u0 * ca - v0 * sa;
    R.originY = u0 * sa + v0 * ca;
    R.originZ = R.floorZ;
    R.ok = true;
    return R;
}

CoordinateFrame frameFromPoints2D(const double p0[3], const double p1[3])
{
    CoordinateFrame f;
    const double dx = p1[0] - p0[0], dy = p1[1] - p0[1];
    if (std::hypot(dx, dy) < 1e-6) {
        f.message = "Die beiden Punkte liegen im Grundriss übereinander – keine Richtung.";
        return f;
    }
    f.yawDeg = std::atan2(dy, dx) * 180.0 / 3.14159265358979323846;
    f.ok = true;
    return f;
}

CoordinateFrame frameFromPoints3D(const double p0[3], const double p1[3], const double p2[3])
{
    CoordinateFrame f;
    auto sub = [](const double* a, const double* b, double* o) { for (int k = 0; k < 3; ++k) o[k] = a[k] - b[k]; };
    auto cross = [](const double* a, const double* b, double* o) {
        o[0] = a[1] * b[2] - a[2] * b[1]; o[1] = a[2] * b[0] - a[0] * b[2]; o[2] = a[0] * b[1] - a[1] * b[0];
    };
    auto norm = [](double* v) { const double l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); if (l > 1e-12) for (int k = 0; k < 3; ++k) v[k] /= l; return l; };
    double x[3], d2[3], z[3], y[3];
    sub(p1, p0, x);
    sub(p2, p0, d2);
    if (norm(x) < 1e-6) { f.message = "Ursprung und X-Punkt fallen zusammen."; return f; }
    cross(x, d2, z);
    if (norm(z) < 1e-3) { f.message = "Die drei Punkte liegen auf einer Geraden – keine Ebene."; return f; }
    cross(z, x, y);
    // R = [x y z] (Spalten); R = Rz(yaw) Ry(pitch) Rx(roll)
    const double rad = 180.0 / 3.14159265358979323846;
    f.yawDeg = std::atan2(x[1], x[0]) * rad;
    f.pitchDeg = std::asin(std::max(-1.0, std::min(1.0, -x[2]))) * rad;
    f.rollDeg = std::atan2(y[2], z[2]) * rad;
    f.ok = true;
    return f;
}

}  // namespace pc::core
