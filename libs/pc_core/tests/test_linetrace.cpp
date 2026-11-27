#include <pc/core/LineTrace.h>
#include <cmath>
#include <cstdio>
#include <random>

using namespace pc::core;
#define CHECK(c) do { if (!(c)) { std::printf("FEHLER Zeile %d: %s\n", __LINE__, #c); return 1; } } while (0)

static std::mt19937 g(3);
static void seg(std::vector<float>& v, double x0, double y0, double x1, double y1, double noise, double dens = 400)
{
    std::normal_distribution<double> nd(0, noise);
    const double L = std::hypot(x1 - x0, y1 - y0);
    const int n = static_cast<int>(L * dens);
    std::uniform_real_distribution<double> u(0, 1);
    for (int i = 0; i < n; ++i) {
        const double t = u(g);
        const double nx = -(y1 - y0) / L, ny = (x1 - x0) / L;
        const double o = nd(g);
        v.push_back(static_cast<float>(x0 + (x1 - x0) * t + nx * o));
        v.push_back(static_cast<float>(y0 + (y1 - y0) * t + ny * o));
    }
}
static bool near(const std::array<double, 2>& p, double x, double y, double tol) { return std::hypot(p[0] - x, p[1] - y) < tol; }

int main()
{
    TraceParams prm;
    prm.halfWidth = 0.05;
    // 1) L-Form 6 m + 4 m mit Rauschen 1,5 cm, plus Stoerer (parallele Wand 0,5 m entfernt)
    {
        std::vector<float> v;
        seg(v, 0, 0, 6, 0, 0.015);
        seg(v, 6, 0, 6, 4, 0.015);
        seg(v, 0, 0.6, 5, 0.6, 0.015);                     // andere Wand daneben
        auto r = traceLine(v, 3.0, 0.01, prm);
        CHECK(r.ok());
        CHECK(!r.closed);
        std::printf("L: %zu Punkte:", r.pts.size());
        for (auto& p : r.pts) std::printf(" (%.3f %.3f)", p[0], p[1]);
        std::printf("\n");
        CHECK(r.pts.size() == 3);
        const bool fwd = near(r.pts.front(), 0, 0, 0.06);
        CHECK(fwd ? (near(r.pts[0], 0, 0, 0.06) && near(r.pts[1], 6, 0, 0.03) && near(r.pts[2], 6, 4, 0.06))
                  : (near(r.pts[2], 0, 0, 0.06) && near(r.pts[1], 6, 0, 0.03) && near(r.pts[0], 6, 4, 0.06)));
    }
    // 2) geschlossenes Rechteck 5 x 3 mit Luecke von 0,3 m in einer Wand
    {
        std::vector<float> v;
        seg(v, 0, 0, 5, 0, 0.01);
        seg(v, 5, 0, 5, 3, 0.01);
        seg(v, 5, 3, 2.5, 3, 0.01);
        seg(v, 2.2, 3, 0, 3, 0.01);                         // Luecke 2,2 .. 2,5
        seg(v, 0, 3, 0, 0, 0.01);
        auto r = traceLine(v, 2.5, 0.0, prm);
        CHECK(r.ok());
        std::printf("Rechteck: %zu Punkte, geschlossen=%d\n", r.pts.size(), r.closed ? 1 : 0);
        CHECK(r.closed);
        CHECK(r.pts.size() == 4);
    }
    // 3) schraege Linie (senkrechter Schnitt: Hang), duenn, und ein Klick ins Leere
    {
        std::vector<float> v;
        seg(v, 0, 0, 8, 3, 0.01);
        auto r = traceLine(v, 4.0, 1.5, prm);
        CHECK(r.ok());
        CHECK(r.pts.size() == 2);
        CHECK(std::hypot(r.pts[1][0] - r.pts[0][0], r.pts[1][1] - r.pts[0][1]) > 8.0);
        auto bad = traceLine(v, 40.0, 40.0, prm);
        CHECK(!bad.ok());
        std::printf("Klick ins Leere: %s\n", bad.error.c_str());
    }
    std::printf("OK\n");
    return 0;
}
