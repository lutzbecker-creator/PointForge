#pragma once
#include <pc_core_export.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace pc::core {

// Equirektangulares Panorama (360 x 180 Grad), Zeilenmajor, RGB. Blickrichtung +X liegt in der Bildmitte,
// +Y (links) ist im Bild links, +Z oben.
struct PanoramaImage {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgb;     // 3 Bytes je Pixel
    bool empty() const { return width <= 0 || height <= 0 || rgb.empty(); }
};

// Farbverlauf blau - tuerkis - gruen - gelb - rot fuer t = 0..1 (Reflektivitaetsdarstellung, Anzeige und Panorama gleich).
inline void rampColor(float t, uint8_t* rgb)
{
    t = std::min(1.f, std::max(0.f, t));
    const float x = t * 4.f;
    float r = 0, g = 0, b = 0;
    if (x < 1.f)      { r = 0.f;     g = x;       b = 1.f; }
    else if (x < 2.f) { r = 0.f;     g = 1.f;     b = 2.f - x; }
    else if (x < 3.f) { r = x - 2.f; g = 1.f;     b = 0.f; }
    else              { r = 1.f;     g = 4.f - x; b = 0.f; }
    rgb[0] = static_cast<uint8_t>(30.f + 225.f * r);
    rgb[1] = static_cast<uint8_t>(30.f + 225.f * g);
    rgb[2] = static_cast<uint8_t>(30.f + 225.f * b);
}

// Alle Darstellungen eines Panoramas aus den Scanpunkten (gleiche Groesse, equirektangulaer).
struct PanoramaLayers {
    PanoramaImage rgb;            // Originalfarben der Punkte (grau, wenn die Punkte keine Farbe haben)
    PanoramaImage normal;         // Flaechennormale aus dem Entfernungsbild (Farbe wie im Hauptfenster)
    PanoramaImage intensity;      // Intensitaet als Graustufen (Perzentil-gedehnt)
    PanoramaImage reflectance;    // Reflektivitaet: Intensitaet x Entfernung^2, Perzentil-gedehnt, Graustufen
    bool hasIntensity = false;
    std::vector<float> depth;     // Entfernung je Pixel in Metern (nach dem Luecken fuellen), < 0 = leer; Zielerkennung
    bool empty() const { return rgb.empty(); }
};

// Rechnet Punkte um den Standpunkt in ein Panorama um. Je Pixel gewinnt der naechste Punkt; kleine Luecken
// zwischen den Punkten werden danach aus den Nachbarn gefuellt.
class PC_CORE_EXPORT PanoramaBuilder {
public:
    PanoramaBuilder(int width, int height);
    // dx,dy,dz: Punkt relativ zum Standpunkt (Meter)
    // intensity: NaN = keine Intensitaet vorhanden
    void add(double dx, double dy, double dz, uint8_t r, uint8_t g, uint8_t b,
             float intensity = std::numeric_limits<float>::quiet_NaN());
    // fillIterations: wie viele Pixel weit Luecken gefuellt werden
    PanoramaImage finish(int fillIterations = 6, uint8_t bgR = 40, uint8_t bgG = 40, uint8_t bgB = 46);
    // Wie finish(), liefert aber alle Darstellungen (RGB, Normale, Intensitaet, Reflektivitaet).
    PanoramaLayers finishLayers(int fillIterations = 6, uint8_t bgR = 40, uint8_t bgG = 40, uint8_t bgB = 46);
    size_t added() const { return m_added; }

private:
    void fillGaps(int iterations);
    int m_w, m_h;
    std::vector<float>   m_depth;    // Entfernung je Pixel, <0 = leer
    std::vector<uint8_t> m_rgb;
    std::vector<float>   m_int;      // Intensitaet je Pixel (NaN = keine)
    size_t m_added = 0;
};


// Zwischenspeicher eines Standpunkts: Intensitaet (8 Bit) und Entfernung (16 Bit, Millimeter, 0 = leer, hoechstens 65,5 m)
// im Scannersystem. Das Scannersystem aendert sich bei einer Registrierung nicht, das Weltsystem schon; deshalb wird hier
// in Scannerachsen gespeichert und bei der Verwendung in die aktuellen Weltachsen gedreht.
struct PanoramaStore {
    int w = 0, h = 0;
    bool hasIntensity = false;
    std::vector<uint8_t> intensity;     // w*h, leer ohne Intensitaet
    std::vector<uint16_t> depthMm;      // w*h
    bool empty() const { return w <= 0 || h <= 0 || depthMm.empty(); }
};

// Rws: Drehung Welt -> Scanner (zeilenweise 3x3, wie im Viewer worldToScanner). intensity darf leer sein.
PC_CORE_EXPORT PanoramaStore panoramaStoreFromWorld(const std::vector<uint8_t>& intensity, const std::vector<float>& depth, int w, int h,
                                                    const double Rws[9]);
// Ergebnis in Weltachsen: intensity (leer ohne Intensitaet) und depth (Meter, < 0 = leer).
PC_CORE_EXPORT void panoramaStoreToWorld(const PanoramaStore& s, const double Rws[9], std::vector<uint8_t>& intensity, std::vector<float>& depth);

}  // namespace pc::core
