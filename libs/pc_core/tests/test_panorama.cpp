#include <pc/core/Panorama.h>
#include <cassert>
#include <cmath>
#include <cstdio>
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)
using namespace pc::core;
int main()
{
    PanoramaBuilder b(360, 180);
    b.add(10, 0, 0, 255, 0, 0);       // vorn (+X): Bildmitte, rot
    b.add(0, 10, 0, 0, 255, 0);       // links (+Y): gruen
    b.add(0, 0, 10, 0, 0, 255);       // oben (+Z): blau
    b.add(5, 0, 0, 1, 2, 3);          // naeher, gleiche Richtung: gewinnt
    b.add(20, 0, 0, 9, 9, 9);         // weiter: verliert
    PanoramaImage im = b.finish(0);
    auto px = [&](int x, int y, int c) { return im.rgb[static_cast<size_t>(3 * (y * im.width + x) + c)]; };
    CHECK(im.width == 360 && im.height == 180);
    CHECK(px(180, 90, 0) == 1 && px(180, 90, 1) == 2 && px(180, 90, 2) == 3);   // +X in der Mitte, naechster Punkt
    CHECK(px(90, 90, 1) == 255);                                               // +Y: 90 Grad links der Mitte
    CHECK(px(180, 0, 2) == 255);                                               // +Z: oberste Zeile
    CHECK(px(0, 0, 0) == 40);                                                  // leer = Hintergrund
    // Lueckenfuellung
    PanoramaBuilder b2(64, 32);
    b2.add(1, 0, 0, 200, 100, 50);
    PanoramaImage f = b2.finish(2);
    const int cx = 32, cy = 16;
    CHECK(f.rgb[static_cast<size_t>(3 * ((cy) * 64 + cx + 1))] == 200);        // Nachbar wurde gefuellt
    // Ebene Wand vor dem Scanner (x = 10): Normale zeigt nach X, Intensitaet vorhanden
    {
        PanoramaBuilder w(720, 360);
        for (int iy = -60; iy <= 60; ++iy)
            for (int ix = -60; ix <= 60; ++ix) {
                const double y = ix * 0.1, z = iy * 0.1, r2 = 100 + y * y + z * z;
                w.add(10, y, z, 100, 100, 100, static_cast<float>(1000.0 / r2));
            }
        PanoramaLayers L = w.finishLayers(2);
        const size_t c = static_cast<size_t>((180 * 720 + 360) * 3);
        CHECK(L.hasIntensity);
        CHECK(L.normal.rgb[c] > 240 && L.normal.rgb[c + 1] < 60 && L.normal.rgb[c + 2] < 60);
        PanoramaBuilder none(64, 32);
        none.add(1, 0, 0, 1, 2, 3);
        CHECK(!none.finishLayers(0).hasIntensity);
    }
    std::printf("test_panorama OK\n");
    return 0;
}
