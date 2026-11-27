#include <pc/core/TileGrid.h>
#include <cmath>
#include <cstdio>

using namespace pc::core;
#define CHECK(c) do { if (!(c)) { std::printf("FEHLER Zeile %d: %s\n", __LINE__, #c); return 1; } } while (0)
static bool eq(double a, double b) { return std::fabs(a - b) < 1e-9; }

int main()
{
    TileGridParams p;
    p.box = {0, 10, 0, 5, -1, 4};
    p.countX = 3;
    p.countY = 2;
    // angrenzend
    auto t = tileGridTiles(p);
    CHECK(t.size() == 6);
    CHECK(eq(t[0].box[0], 0) && eq(t[0].box[1], 10));
    CHECK(eq(t[1].box[0], 10) && eq(t[1].box[1], 20) && eq(t[1].box[2], 0));
    CHECK(eq(t[3].box[0], 0) && eq(t[3].box[2], 5) && eq(t[3].box[3], 10));
    CHECK(eq(t[5].box[0], 20) && eq(t[5].box[3], 10) && eq(t[5].box[4], -1) && eq(t[5].box[5], 4));
    // Ueberlappung
    p.overlapX = 2;
    p.overlapY = 1;
    t = tileGridTiles(p);
    CHECK(eq(t[1].box[0], 8) && eq(t[2].box[0], 16) && eq(t[3].box[2], 4));
    // ungueltig
    p.overlapX = 10;
    CHECK(!tileGridValid(p) && tileGridTiles(p).empty());
    p.overlapX = -1;
    CHECK(!tileGridValid(p));
    // gedreht um 90 Grad: lokale +X zeigt nach +Y (Welt)
    TileGridParams q;
    q.box = {0, 10, 0, 4, 0, 1};
    q.yaw = 1.57079632679489661923;
    q.countX = 2;
    q.countY = 1;
    t = tileGridTiles(q);
    CHECK(t.size() == 2);
    const double cx0 = 5, cy0 = 2;
    // Kachel 1: Mittelpunkt = Mitte + 10 * (cos90 , sin90) = (5, 12)
    const double c1x = 0.5 * (t[1].box[0] + t[1].box[1]), c1y = 0.5 * (t[1].box[2] + t[1].box[3]);
    CHECK(eq(c1x, cx0) && eq(c1y, cy0 + 10));
    // Nachbarkachel liegt im lokalen System genau neben der ersten (gleiche Drehung)
    double x = c1x, y = c1y;
    clipToLocal(q.box, q.yaw, x, y);
    CHECK(eq(x, 15) && eq(y, 2));
    // Abdeckung
    TileGridParams r;
    r.box = {0, 10, 0, 10, 0, 1};
    int nx, ny;
    tileGridCover(r, {0, 35, 0, 10, 0, 1}, nx, ny);
    CHECK(nx == 4 && ny == 1);
    r.overlapX = 5;
    tileGridCover(r, {0, 35, 0, 25, 0, 1}, nx, ny);     // Schritt X 5: Reichweite 35 -> (35-10)/5+1 = 6
    CHECK(nx == 6 && ny == 3);
    tileGridCover(r, {0, 5, 0, 5, 0, 1}, nx, ny);
    CHECK(nx == 1 && ny == 1);
    std::printf("test_tilegrid OK\n");
    return 0;
}
