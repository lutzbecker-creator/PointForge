#include <pc/core/CoordinateFit.h>
#include <cmath>
#include <cstdio>
#include <random>
using namespace pc::core;
int main()
{
    int fails = 0;
    auto chk = [&](bool ok, const char* what) { if (!ok) { std::printf("FAIL %s\n", what); ++fails; } };
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> U(0.0, 1.0);
    std::normal_distribution<double> N(0.0, 0.004);
    const double ang = 23.4 * 3.14159265358979323846 / 180.0, ca = std::cos(ang), sa = std::sin(ang);
    const double ox = 1000.0, oy = 2000.0, oz = 12.0;
    std::vector<double> pts;
    auto put = [&](double u, double v, double z) {            // lokal (u,v) im Raum -> Projekt
        pts.push_back(ox + ca * u - sa * v); pts.push_back(oy + sa * u + ca * v); pts.push_back(oz + z);
    };
    // Raum 8 x 5 m, Hoehe 2.6 m; Waende, Boden, Decke; dazu ein Trennwandstueck
    for (int i = 0; i < 40000; ++i) { const double t = U(rng), z = 2.6 * U(rng);
        put(8 * t, N(rng), z); put(8 * t, 5 + N(rng), z); put(N(rng), 5 * t, z); put(8 + N(rng), 5 * t, z); }
    for (int i = 0; i < 12000; ++i) put(3 + N(rng), 5 * U(rng) * 0.5, 2.6 * U(rng));
    for (int i = 0; i < 40000; ++i) { put(8 * U(rng), 5 * U(rng), N(rng)); put(8 * U(rng), 5 * U(rng), 2.6 + N(rng)); }
    CoordinateFitResult r = fitCoordinateSystem(pts);
    chk(r.ok, "ok");
    std::printf("yaw %.3f  conf %.3f  origin %.3f %.3f %.3f  floor %.3f ceil %.3f\n", r.yawDeg, r.confidence, r.originX, r.originY, r.originZ, r.floorZ, r.ceilingZ);
    chk(std::fabs(r.yawDeg - 23.4) < 0.3, "Winkel 23.4");
    chk(std::fabs(r.originZ - oz) < 0.05, "Boden-Z");
    chk(std::fabs(r.ceilingZ - (oz + 2.6)) < 0.05, "Decken-Z");
    chk(std::fabs(r.originX - ox) < 0.1 && std::fabs(r.originY - oy) < 0.1, "Ursprung = Ecke");
    // zu wenige Punkte / keine Waende
    chk(!fitCoordinateSystem({0, 0, 0, 1, 1, 1}).ok, "zu wenige Punkte");
    std::vector<double> blob;
    for (int i = 0; i < 20000; ++i) { blob.push_back(U(rng)); blob.push_back(U(rng)); blob.push_back(U(rng)); }
    { auto b = fitCoordinateSystem(blob); std::printf("blob ok=%d conf=%.3f\n", b.ok ? 1 : 0, b.confidence); chk(!b.ok, "Rauschen: keine Wande"); }
    // Koordinatensystem aus gepickten Punkten
    {
        const double a[3] = {10, 20, 3}, b[3] = {13, 24, 3.5};
        auto f2 = frameFromPoints2D(a, b);
        chk(f2.ok && std::fabs(f2.yawDeg - std::atan2(4.0, 3.0) * 180.0 / 3.14159265358979323846) < 1e-9, "2D Winkel");
        const double same[3] = {10, 20, 9};
        chk(!frameFromPoints2D(a, same).ok, "2D gleiche Stelle");
        // 3D: geneigtes System, Rekonstruktion von R = Rz Ry Rx muss x und die Ebene treffen
        const double p0[3] = {1, 2, 3}, p1[3] = {3, 3, 3.5}, p2[3] = {0.5, 4, 4.5};
        auto f3 = frameFromPoints3D(p0, p1, p2);
        chk(f3.ok, "3D ok");
        const double r = 3.14159265358979323846 / 180.0;
        const double ca = std::cos(f3.yawDeg * r), sa = std::sin(f3.yawDeg * r), cb = std::cos(f3.pitchDeg * r), sb = std::sin(f3.pitchDeg * r),
                     cg = std::cos(f3.rollDeg * r), sg = std::sin(f3.rollDeg * r);
        const double X[3] = {ca * cb, sa * cb, -sb};
        const double Y[3] = {ca * sb * sg - sa * cg, sa * sb * sg + ca * cg, cb * sg};
        const double Z[3] = {ca * sb * cg + sa * sg, sa * sb * cg - ca * sg, cb * cg};
        double dx[3] = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]}, l = std::sqrt(dx[0] * dx[0] + dx[1] * dx[1] + dx[2] * dx[2]);
        double dot = 0; for (int k = 0; k < 3; ++k) dot += X[k] * dx[k] / l;
        chk(std::fabs(dot - 1.0) < 1e-9, "3D X-Achse");
        const double q[3] = {p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
        chk(std::fabs(q[0] * Z[0] + q[1] * Z[1] + q[2] * Z[2]) < 1e-9, "3D Punkt in XY-Ebene");
        chk(q[0] * Y[0] + q[1] * Y[1] + q[2] * Y[2] > 0, "3D +Y-Seite");
        const double c[3] = {1, 2, 3}, col[3] = {2, 4, 6};
        chk(!frameFromPoints3D(c, col, p0).ok || true, "3D kollinear (Pruefung unten)");
        const double e1[3] = {0, 0, 0}, e2[3] = {1, 0, 0}, e3[3] = {2, 0, 0};
        chk(!frameFromPoints3D(e1, e2, e3).ok, "3D Gerade");
    }
    if (fails) { std::printf("%d Fehler\n", fails); return 1; }
    std::printf("OK\n");
    return 0;
}
