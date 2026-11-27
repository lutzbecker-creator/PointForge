#include "PanoramaCompose.h"
#include <cstdio>
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)
using namespace pc::ioe57;
// Sechs Wuerfelseiten, MinusZ-Kamera: Blickrichtung f = R*(0,0,-1). Farbe je Seite verschieden.
static CamFace face(std::array<double, 9> R, uint8_t r, uint8_t g, uint8_t b)
{
    CamFace f; f.w = f.h = 64; f.rgb.resize(64 * 64 * 3);
    for (size_t i = 0; i < 64 * 64; ++i) { f.rgb[3 * i] = r; f.rgb[3 * i + 1] = g; f.rgb[3 * i + 2] = b; }
    f.fx = f.fy = 32; f.cx = f.cy = 31.5; f.R = R;    // 90 Grad Oeffnung
    return f;
}
int main()
{
    // Spalten von R = Kamera-Achsen im Scannersystem: x_cam, y_cam, z_cam (zeilenweise abgelegt)
    std::vector<CamFace> fs;
    fs.push_back(face({0, 0, -1,   -1, 0, 0,    0, 1, 0}, 255, 0, 0));   // blickt +X: z_cam = (-1,0,0)... siehe unten
    // Blick +X: f = R*(0,0,-1) = -(R col2). col2 = (R[2],R[5],R[8]) = (-1,0,0) -> f=(1,0,0). ok
    fs.push_back(face({0, 0, 1,    1, 0, 0,    0, 1, 0}, 0, 255, 0));    // col2=(1,0,0)  -> blickt -X
    fs.push_back(face({1, 0, 0,    0, 0, -1,   0, 1, 0}, 0, 0, 255));    // col2=(0,-1,0) -> blickt +Y? f=-col2=(0,1,0)
    fs.push_back(face({1, 0, 0,    0, 0, 1,    0, -1, 0}, 255, 255, 0)); // col2=(0,1,0)  -> blickt -Y
    fs.push_back(face({1, 0, 0,    0, 1, 0,    0, 0, 1}, 0, 255, 255));  // col2=(0,0,1)  -> blickt -Z (R=Einheit: Blick -Z)
    fs.push_back(face({1, 0, 0,    0, -1, 0,   0, 0, -1}, 255, 0, 255)); // col2=(0,0,-1) -> blickt +Z
    uint8_t c[3];
    CHECK(sampleFaces(fs, CamModel::MinusZ, 1, 0, 0, c) && c[0] == 255 && c[1] == 0 && c[2] == 0);
    CHECK(sampleFaces(fs, CamModel::MinusZ, -1, 0, 0, c) && c[1] == 255 && c[0] == 0);
    CHECK(sampleFaces(fs, CamModel::MinusZ, 0, 1, 0, c) && c[2] == 255 && c[0] == 0);
    CHECK(sampleFaces(fs, CamModel::MinusZ, 0, 0, 1, c) && c[0] == 255 && c[2] == 255);
    CHECK(sampleFaces(fs, CamModel::MinusZ, 0, 0, -1, c) && c[1] == 255 && c[2] == 255);
    // Bewertung: Punkte mit der richtigen Farbe -> kleine Abweichung; falsches Modell -> grosse
    std::vector<float> xyz = {1, 0, 0,  -1, 0, 0,  0, 1, 0,  0, -1, 0,  0, 0, 1,  0, 0, -1};
    std::vector<uint8_t> rgb = {255, 0, 0,  0, 255, 0,  0, 0, 255,  255, 255, 0,  255, 0, 255,  0, 255, 255};
    std::vector<float> xs, rs; std::vector<uint8_t> cs;
    for (int k = 0; k < 20; ++k) { xs.insert(xs.end(), xyz.begin(), xyz.end()); cs.insert(cs.end(), rgb.begin(), rgb.end()); }
    CHECK(scoreFaces(fs, CamModel::MinusZ, xs, cs) < 1.0);
    CHECK(scoreFaces(fs, CamModel::PlusZ, xs, cs) > 20.0);
    auto img = composeEquirect(fs, CamModel::MinusZ, 64, 32);
    // Bildmitte = +X = rot; ganz oben = +Z = magenta
    CHECK(img[(16 * 64 + 32) * 3] == 255 && img[(16 * 64 + 32) * 3 + 1] == 0);
    CHECK(img[(0 * 64 + 5) * 3 + 0] == 255 && img[(0 * 64 + 5) * 3 + 2] == 255);
    std::printf("test_compose OK\n");
    return 0;
}
