#include <algorithm>
#include <pc/core/NormalEstimation.h>
#include <cmath>
#include <cstdio>
#include <random>
using namespace pc::core;
int main() {
    std::mt19937 g(1); std::uniform_real_distribution<float> u(0.f, 10.f), nz(-0.005f, 0.005f);
    std::vector<float> xyz;
    for (int i = 0; i < 100000; ++i) { xyz.insert(xyz.end(), {u(g), u(g), nz(g)}); }          // Boden: n = z
    for (int i = 0; i < 100000; ++i) { xyz.insert(xyz.end(), {20.f + nz(g), u(g), u(g)}); }  // Wand: n = x
    for (int i = 0; i < 100000; ++i) { xyz.insert(xyz.end(), {u(g), 30.f + nz(g), u(g)}); }  // Wand: n = y
    std::vector<uint8_t> rgb;
    estimateNormalColors(xyz, rgb);
    long ok[3] = {0, 0, 0};
    for (int s = 0; s < 3; ++s) for (int i = s * 100000; i < (s + 1) * 100000; ++i) {
        int r = rgb[3*i], gg = rgb[3*i+1], b = rgb[3*i+2];
        int mx = std::max({r, gg, b});
        if ((s == 2 && b == mx && b > 200) || (s == 1 && r == mx && r > 200) || (s == 0 && gg == mx && gg > 200)) {}
        // Reihenfolge der Bloecke: 0 Boden(z=blau), 1 x-Wand(rot), 2 y-Wand(gruen)
        if (s == 0 && b == mx && b > 200) ++ok[0];
        if (s == 1 && r == mx && r > 200) ++ok[1];
        if (s == 2 && gg == mx && gg > 200) ++ok[2];
    }
    std::printf("Boden blau %ld | Wand-x rot %ld | Wand-y gruen %ld (je von 100000)\n", ok[0], ok[1], ok[2]);
    int fail = (ok[0] > 90000 && ok[1] > 90000 && ok[2] > 90000) ? 0 : 1;

    // Horizontale Flaechen ausblenden: Boden und Rampe von 10 Grad ja, Waende und Rampe von 30 Grad nein
    {
        std::mt19937 h(7);
        std::uniform_real_distribution<float> uu(0.f, 10.f), noise(-0.003f, 0.003f);
        std::vector<float> p;
        auto ramp = [&](float deg, float x0) {
            const float t = std::tan(deg * 3.14159265f / 180.f);
            for (int i = 0; i < 100000; ++i) {
                const float x = uu(h);
                p.insert(p.end(), {x0 + x, uu(h), x * t + noise(h)});
            }
        };
        for (int i = 0; i < 100000; ++i) p.insert(p.end(), {uu(h), uu(h), noise(h)});                 // 0: Boden
        for (int i = 0; i < 100000; ++i) p.insert(p.end(), {20.f + noise(h), uu(h), uu(h)});          // 1: Wand
        ramp(10.f, 40.f);                                                                             // 2: Rampe 10 Grad
        ramp(30.f, 60.f);                                                                             // 3: Rampe 30 Grad
        std::vector<uint8_t> mask;
        const size_t cnt = estimateHorizontal(p, 15.0, mask);
        long hid[4] = {0, 0, 0, 0};
        for (int b = 0; b < 4; ++b)
            for (int i = b * 100000; i < (b + 1) * 100000; ++i)
                hid[b] += mask[i];
        std::printf("ausgeblendet (von je 100000): Boden %ld | Wand %ld | Rampe 10 Grad %ld | Rampe 30 Grad %ld | gesamt %zu\n", hid[0], hid[1], hid[2], hid[3], cnt);
        if (!(hid[0] > 90000 && hid[1] < 5000 && hid[2] > 80000 && hid[3] < 10000))
            fail = 1;
        std::vector<uint8_t> m2;
        estimateHorizontal(p, 35.0, m2);                     // 35 Grad Toleranz: auch die 30-Grad-Rampe
        long r30 = 0;
        for (int i = 300000; i < 400000; ++i) r30 += m2[i];
        std::printf("mit 35 Grad Toleranz: Rampe 30 Grad %ld\n", r30);
        if (r30 < 80000) fail = 1;
        // Punkte ohne Normale: 300 verstreute Einzelpunkte in einem grossen Raum neben dem Boden
        {
            std::vector<float> q(p.begin(), p.begin() + 3 * 100000);          // Boden
            std::uniform_real_distribution<float> far(0.f, 10.f);
            for (int i = 0; i < 300; ++i) q.insert(q.end(), {far(h), far(h), 5.f + far(h)});
            std::vector<uint8_t> mn;
            estimateHidden(q, false, 15.0, true, mn);
            long floorHid = 0, strayHid = 0;
            for (size_t i = 0; i < 100000; ++i) floorHid += mn[i];
            for (size_t i = 100000; i < q.size() / 3; ++i) strayHid += mn[i];
            std::printf("ohne Normale: Boden ausgeblendet %ld (soll ~0), Streupunkte %ld von 300\n", floorHid, strayHid);
            if (floorHid > 1000 || strayHid < 250) fail = 1;
            std::vector<uint8_t> none;
            if (estimateHidden(q, false, 15.0, false, none) != 0) fail = 1;      // beide Schalter aus: nichts
            // duenn besetzte Wand (ausgeduennt, weit weg): bleibt sichtbar, Streupunkte nicht
            std::vector<float> w(p.begin(), p.begin() + 3 * 100000);              // dichter Boden
            std::uniform_real_distribution<float> wall(0.f, 10.f), wn(-0.003f, 0.003f);
            for (int i = 0; i < 1500; ++i) w.insert(w.end(), {20.f + wn(h), wall(h), wall(h)});   // 15 Punkte je m2
            for (int i = 0; i < 300; ++i) w.insert(w.end(), {far(h), far(h), 5.f + far(h)});
            std::vector<uint8_t> mw;
            estimateHidden(w, false, 15.0, true, mw);
            long wallHid = 0, strayHid2 = 0;
            for (size_t i = 100000; i < 101500; ++i) wallHid += mw[i];
            for (size_t i = 101500; i < w.size() / 3; ++i) strayHid2 += mw[i];
            std::printf("duenne Wand: ausgeblendet %ld von 1500 (soll ~0), Streupunkte %ld von 300\n", wallHid, strayHid2);
            if (wallHid > 150 || strayHid2 < 250) fail = 1;
        }
        std::vector<float> tiny(9, 0.f);
        std::vector<uint8_t> m3;
        if (estimateHorizontal(tiny, 15.0, m3) != 0 || m3.size() != 3) fail = 1;     // zu wenige Punkte: nichts ausblenden
    }
    // Normalenfarben nach Richtung zum Standpunkt: Boden (Scanner darueber) und Decke (Scanner darunter) bekommen verschiedene Farben,
    // ebenso die beiden Seiten einer Wand
    {
        std::mt19937 h(3);
        std::uniform_real_distribution<float> uu(0.f, 10.f), noise(-0.003f, 0.003f);
        std::vector<float> p;
        std::vector<uint32_t> idx;
        auto add = [&](int count, int which, float fixedVal, uint32_t st) {
            for (int i = 0; i < count; ++i) {
                float c[3] = {uu(h), uu(h), uu(h)};
                c[which] = fixedVal + noise(h);
                p.insert(p.end(), {c[0], c[1], c[2]});
                idx.push_back(st);
            }
        };
        add(50000, 2, 0.f, 0);      // 0: Boden, Scanner 0 bei z = 1,5 darueber -> Normale +Z
        add(50000, 2, 3.f, 0);      // 1: Decke bei z = 3, Scanner 0 darunter -> Normale -Z
        add(50000, 0, 20.f, 1);     // 2: Wand x = 20, Scanner 1 bei x = 15 (links davon) -> Normale -X
        add(50000, 0, 20.f, 2);     // 3: gleiche Wand, Scanner 2 bei x = 25 (rechts davon) -> Normale +X
        NormalColorOptions o;
        o.stationPos = {{5.f, 5.f, 1.5f}, {15.f, 5.f, 5.f}, {25.f, 5.f, 5.f}};
        std::vector<uint8_t> rgb;
        estimateNormalColors(p, idx, o, rgb);
        auto avg = [&](int block, int c) { double s = 0; for (int i = block * 50000; i < (block + 1) * 50000; ++i) s += rgb[3 * i + c]; return s / 50000.0; };
        auto close = [&](int block, const std::array<uint8_t, 3>& want) {
            for (int c = 0; c < 3; ++c) if (std::fabs(avg(block, c) - want[c]) > 12.0) return false;
            return true;
        };
        std::printf("Richtungsfarben: Boden (%.0f,%.0f,%.0f) Decke (%.0f,%.0f,%.0f) Wand links (%.0f,%.0f,%.0f) Wand rechts (%.0f,%.0f,%.0f)\n",
                    avg(0, 0), avg(0, 1), avg(0, 2), avg(1, 0), avg(1, 1), avg(1, 2), avg(2, 0), avg(2, 1), avg(2, 2), avg(3, 0), avg(3, 1), avg(3, 2));
        if (!close(0, o.colors[4]) || !close(1, o.colors[5]) || !close(2, o.colors[1]) || !close(3, o.colors[0]))
            fail = 1;
        // Standpunkt unbekannt (NaN): Normale mit positiver Hauptkomponente -> Boden und Decke gleich (+Z)
        o.stationPos.assign(3, {std::nanf(""), std::nanf(""), std::nanf("")});
        estimateNormalColors(p, idx, o, rgb);
        if (!close(0, o.colors[4]) || !close(1, o.colors[4])) fail = 1;
    }
    return fail;
}
