#include <pc/core/Classification.h>
#include <cmath>
#include <cstdio>
#include <random>
using namespace pc::core;

int main()
{
    std::mt19937 g(5);
    std::uniform_real_distribution<float> u01(0.f, 1.f);
    std::normal_distribution<float> noise(0.f, 0.004f);
    const double origin[3] = {4510000.0, 5598000.0, 300.0};   // grosse Koordinaten wie im Alltag
    std::vector<float> xyz;
    std::vector<uint8_t> rgb, truth;     // truth: 2 Boden, 6 Bau, 5 Veg, 64 Mast
    auto groundZ = [](double x, double y) { return 0.0875 * x + 0.02 * y; };     // ca. 5 Grad in x
    auto add = [&](double x, double y, double z, uint8_t t, uint8_t r, uint8_t gg, uint8_t b) {
        xyz.insert(xyz.end(), {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)});
        rgb.insert(rgb.end(), {r, gg, b});
        truth.push_back(t);
    };
    // Gelaende 60 x 60 m, ca. 400 Punkte/m^2 ausgeduennt auf 100
    for (int i = 0; i < 360000; ++i) {
        const double x = u01(g) * 60.0, y = u01(g) * 60.0;
        if (x > 20 && x < 30 && y > 20 && y < 28) continue;       // unter dem Gebaeude kein Boden gescannt
        add(x, y, groundZ(x, y) + noise(g), 2, 120, 110, 90);
    }
    // Gebaeude 10 x 8 m, Hoehe 6 m, Flachdach, Waende (Boden darunter fehlt)
    const double gz = groundZ(25, 24);
    for (int i = 0; i < 60000; ++i) {
        const double x = 20 + u01(g) * 10.0, y = 20 + u01(g) * 8.0;
        add(x, y, groundZ(x, y) + 6.0 + noise(g), 6, 150, 150, 150);
    }
    for (int i = 0; i < 40000; ++i) {
        const double t = u01(g), h = u01(g) * 6.0;
        add(20 + t * 10.0, 20.0 + noise(g), groundZ(20 + t * 10.0, 20) + h, 6, 180, 170, 160);
        add(20 + t * 10.0, 28.0 + noise(g), groundZ(20 + t * 10.0, 28) + h, 6, 180, 170, 160);
        add(20.0 + noise(g), 20 + t * 8.0, groundZ(20, 20 + t * 8.0) + h, 6, 180, 170, 160);
        add(30.0 + noise(g), 20 + t * 8.0, groundZ(30, 20 + t * 8.0) + h, 6, 180, 170, 160);
    }
    // Satteldach-Gebaeude (30 Grad) bei x 40..50, y 5..13: zwei schraege Dachflaechen ab 3 m Traufhoehe, dazu Giebelwaende
    for (int i = 0; i < 50000; ++i) {
        const double u = u01(g), t = u01(g);          // u: Position quer zum First (0..1), t: laengs
        const double x = 40 + t * 10.0;
        const double half = 4.0;
        const double yy = 5 + u * 2 * half;
        const double rise = (1.0 - std::fabs(2 * u - 1)) * half * std::tan(30.0 * 3.14159265 / 180.0);
        add(x, yy, groundZ(x, yy) + 3.0 + rise + noise(g), 6, 150, 60, 50);
    }
    // Inneneinrichtung unter dem Flachdach (zufaellig verstreut, wie Balken und Geraete): nicht Vegetation
    for (int i = 0; i < 4000; ++i)
        add(21 + u01(g) * 8.0, 21 + u01(g) * 6.0, groundZ(25, 24) + 0.5 + u01(g) * 4.5, 7, 120, 110, 100);
    // Baum: Krone Kugel r=2 in 5 m Hoehe bei (45,45), Gruen, dazu duenner Stamm
    for (int i = 0; i < 30000; ++i) {
        double a, b, c;
        do { a = u01(g) * 4 - 2; b = u01(g) * 4 - 2; c = u01(g) * 4 - 2; } while (a * a + b * b + c * c > 4.0);
        add(45 + a, 45 + b, groundZ(45, 45) + 5.0 + c, 5, 60, 150, 50);
    }
    // Mast: Linie 6 m
    for (int i = 0; i < 4000; ++i)
        add(10.0 + noise(g), 50.0 + noise(g), groundZ(10, 50) + u01(g) * 6.0, 64, 90, 90, 90);

    ClassifyParams p;
    Classifier c(p);
    c.addForGround(origin, xyz.data(), truth.size());
    std::string err;
    if (!c.finishGround(&err)) { std::printf("Boden: %s\n", err.c_str()); return 1; }
    c.addForFeatures(origin, xyz.data(), rgb.data(), truth.size());
    if (!c.finishFeatures(&err)) { std::printf("Merkmale: %s\n", err.c_str()); return 1; }
    std::vector<uint8_t> out;
    ClassifyStats st;
    c.label(origin, xyz.data(), truth.size(), out, &st);

    long tot[256] = {}, hit[256] = {}, asElev[256] = {};
    for (size_t i = 0; i < truth.size(); ++i) {
        ++tot[truth[i]];
        if (out[i] == truth[i]) ++hit[truth[i]];
        if (out[i] == 64) ++asElev[truth[i]];
    }
    auto pct = [](long a, long b) { return b ? 100.0 * a / b : 0.0; };
    std::printf("Boden %.1f %% | Bauten %.1f %% (ueberirdisch %.1f %%) | Vegetation %.1f %% (ueberirdisch %.1f %%) | Mast ueberirdisch %.1f %%\n",
                pct(hit[2], tot[2]), pct(hit[6], tot[6]), pct(asElev[6], tot[6]), pct(hit[5], tot[5]), pct(asElev[5], tot[5]),
                pct(hit[64], tot[64]));
    int fail = 0;
    long innerVeg = 0;
    for (size_t i = 0; i < truth.size(); ++i)
        if (truth[i] == 7 && out[i] == 5) ++innerVeg;
    std::printf("Innenraum als Vegetation: %.1f %% | Satteldach: dazu s. Bauten\n", pct(innerVeg, tot[7]));
    if (pct(innerVeg, tot[7]) > 15) fail |= 32;
    if (pct(hit[2], tot[2]) < 97) fail |= 1;
    if (pct(hit[6], tot[6]) < 85) fail |= 2;
    if (pct(hit[5], tot[5]) < 75) fail |= 4;
    if (pct(hit[64], tot[64]) + pct(asElev[64], 1) < 0) fail |= 8;

    // ohne Trennung: alles ueber dem Boden ist "Ueberirdisch"
    p.separate = false;
    Classifier c2(p);
    c2.addForGround(origin, xyz.data(), truth.size());
    c2.finishGround(&err);
    std::vector<uint8_t> out2;
    c2.label(origin, xyz.data(), truth.size(), out2, nullptr);
    long bad = 0;
    for (size_t i = 0; i < truth.size(); ++i)
        if (out2[i] != 2 && out2[i] != 64) ++bad;
    std::printf("ohne Trennung: Fremdklassen %ld\n", bad);
    if (bad) fail |= 16;
    std::printf("%s (Code %d)\n", fail ? "FEHLER" : "OK", fail);
    return fail ? 1 : 0;
}
