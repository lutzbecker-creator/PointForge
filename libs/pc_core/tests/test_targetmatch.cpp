#include <pc/core/TargetMatching.h>
#include <cstdio>
#include <random>
using namespace pc::core;
static TargetObservation mk(const char* id, const char* scan, const char* num, double x, double y, double z)
{
    TargetObservation o; o.id = id; o.scanId = scan; o.number = num; o.world[0] = x; o.world[1] = y; o.world[2] = z; return o;
}
int main()
{
    int fails = 0;
    auto chk = [&](bool ok, const char* what) { if (!ok) { std::printf("FAIL %s\n", what); ++fails; } };
    {   // dasselbe Ziel in drei Scans, eines mit Nummer; ein weiteres Ziel weit weg
        std::vector<TargetObservation> v = {mk("Z1", "D1", "002", 10, 5, 1.5), mk("Z2", "D2", "", 10.2, 5.1, 1.5), mk("Z3", "D3", "", 9.9, 4.9, 1.55),
                                            mk("Z4", "D2", "", 30, 5, 1.5)};
        auto s = suggestNumbers(v, 1.0);
        chk(s.count("Z2") && s["Z2"].number == "002", "Z2 bekommt 002");
        chk(s.count("Z3") && s["Z3"].number == "002", "Z3 bekommt 002");
        chk(!s.count("Z4"), "Z4 weit weg: kein Vorschlag");
        chk(!s.count("Z1"), "Z1 hat schon eine Nummer");
    }
    {   // gleicher Scan: die Nummer nur einmal, das naeheste Ziel gewinnt
        std::vector<TargetObservation> v = {mk("Z1", "D1", "002", 10, 5, 1.5), mk("Z2", "D2", "", 10.5, 5, 1.5), mk("Z3", "D2", "", 10.1, 5, 1.5)};
        auto s = suggestNumbers(v, 1.0);
        chk(s.size() == 1 && s.count("Z3"), "naeheres Ziel gewinnt");
    }
    {   // zwei Nummern in Reichweite, nicht eindeutig -> nichts; eindeutig durch Abstand -> Vorschlag
        std::vector<TargetObservation> v = {mk("Z1", "D1", "002", 10, 5, 1.5), mk("Z2", "D3", "003", 10.6, 5, 1.5), mk("Z4", "D2", "", 10.3, 5, 1.5)};
        chk(suggestNumbers(v, 1.0).empty(), "nicht eindeutig");
        v[1].world[0] = 11.5;
        auto s = suggestNumbers(v, 2.0);
        chk(s.count("Z4") && s["Z4"].number == "002", "eindeutig durch Abstand");
    }
    {   // Bildaehnlichkeit
        const int N = 160;
        std::mt19937 g(3);
        std::vector<uint8_t> a(N * N), b(N * N), c(N * N);
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x) {
                const bool ink = (x > 50 && x < 70) || (x > 90 && x < 110 && y > 60);
                a[y * N + x] = ink ? 20 : 220;
                b[y * N + x] = (x + 3 > 50 && x + 3 < 70) || (x + 3 > 90 && x + 3 < 110 && y > 60) ? 30 : 210;     // gleiche Zahl, leicht verschoben
                c[y * N + x] = static_cast<uint8_t>(g() % 256);
            }
        const double sab = thumbSimilarity(a, b, N), sac = thumbSimilarity(a, c, N);
        std::printf("Aehnlichkeit gleich %.2f, anders %.2f\n", sab, sac);
        chk(sab > 0.8 && sac < 0.3, "Bildaehnlichkeit");
    }
    std::puts(fails ? "FEHLER" : "OK");
    return fails ? 1 : 0;
}
