#pragma once
#include <pc_core_export.h>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace pc::core {

struct PanoramaImage;

// Graustufenbild. Pixel (i, j) hat seine Mitte bei (i + 0.5, j + 0.5); alle Koordinaten hier sind "stetig" in diesem Sinn,
// passend zur Pixel-Richtung-Abbildung des Panoramas (u = x / Breite).
struct GrayImage {
    int w = 0, h = 0;
    std::vector<uint8_t> px;
    bool empty() const { return w <= 0 || h <= 0 || px.empty(); }
    uint8_t at(int x, int y) const { return px[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)]; }
};

// Helligkeit (Rec. 601) eines RGB-Bildes.
PC_CORE_EXPORT GrayImage grayFromRgb(const uint8_t* rgb, int w, int h);
PC_CORE_EXPORT GrayImage grayFromRgb(const PanoramaImage& im);

// Dreht ein equirektangulares Bild (Kanaele je Pixel verschachtelt) in ein anderes Achsensystem: Ausgabepixel zeigt in
// Richtung d, gelesen wird das Eingabebild in Richtung Rwl * d (Rwl: 3x3 zeilenweise, Welt -> Bild). Bilinear.
PC_CORE_EXPORT std::vector<uint8_t> rotateEquirect(const uint8_t* src, int w, int h, int channels, const double Rwl[9]);

// Kontrast spreizen: Grauwerte zwischen den Perzentilen lowPct und highPct werden auf 0..255 gedehnt.
PC_CORE_EXPORT GrayImage stretchContrast(const GrayImage& img, double lowPct = 0.5, double highPct = 99.5);

// Ausschnitt (x0, y0, w, h) eines Bildes; seitlich optional umlaufend (Panorama), oben/unten wird am Rand wiederholt.
PC_CORE_EXPORT GrayImage cropGray(const GrayImage& img, int x0, int y0, int w, int h, bool wrapX);
// Verkleinert um den ganzen Faktor f (Mittel ueber f x f Pixel).
PC_CORE_EXPORT GrayImage downscaleGray(const GrayImage& img, int f);

// Treffer: Mittelpunkt eines 2x2-Schachbrettmusters (zwei diagonale schwarze Felder, wie bei Papiertargets).
struct CheckerHit {
    double x = 0, y = 0;        // Mittelpunkt, stetige Koordinaten (Pixelmitte = +0.5)
    double sizePx = 0;          // Kantenlaenge eines Feldes in Pixeln (grob, Masstab der Suche)
    double score = 0;           // 0..1, je hoeher desto eindeutiger
    bool darkTopLeft = true;    // true: schwarz links oben und rechts unten
};

struct CheckerOptions {
    double minSquarePx = 3;     // kleinste gesuchte Feldkante
    double maxSquarePx = 40;    // groesste
    int scaleSteps = 10;        // Zahl der Massstaebe (geometrisch)
    double minContrast = 0.30;  // kleinster relativer Kontrast (hell - dunkel) / (hell + dunkel), 0..1
    double minAbsContrast = 10; // kleinster Helligkeitsunterschied in Grauwerten (gegen Rauschen in sehr dunklen Bereichen)
    double minScore = 0.45;     // Schwelle fuer Kandidaten
    bool wrapX = true;          // Bild laeuft seitlich um (360-Grad-Panorama)
    int maxHits = 500;
    bool refine = true;         // Mittelpunkt auf Bruchteile eines Pixels bestimmen
};

// Sucht Schachbrettmuster in allen Massstaeben. Beste zuerst; Nachbarn desselben Musters sind unterdrueckt.
PC_CORE_EXPORT std::vector<CheckerHit> detectCheckerboards(const GrayImage& img, const CheckerOptions& opt = {});

// Vergleich eines Treffers mit der Vorlage (normierte Kreuzkorrelation). Prueft nicht nur das Schachbrett, sondern das
// ganze Muster der Vorlage (Papierrand, Nummer ...) und weist Zufallstreffer in Rauschen und Punktraster ab.
// Das Vorlagenbild wird auf den Massstab des Treffers gebracht (Flaechenmittel, leicht geglaettet) und bei einigen
// Massstaeben und kleinen Verschiebungen verglichen.
struct TemplateMatch {
    double score = -1;          // -1..1, 1 = identisch
    double scale = 1;           // bester Faktor auf die Feldkante des Treffers
};
class PC_CORE_EXPORT TemplateMatcher {
public:
    // (cx, cy): Mittelpunkt des Musters im Vorlagenbild, squarePx: Feldkante dort (Pixel)
    TemplateMatcher(const GrayImage& tmpl, double cx, double cy, double squarePx);
    bool valid() const { return static_cast<bool>(m_); }
    // img: Bild, (x, y): Mittelpunkt des Treffers (stetig), sizePx: seine Feldkante in Pixeln
    TemplateMatch match(const GrayImage& img, double x, double y, double sizePx, bool wrapX = true) const;
private:
    struct Impl;
    std::shared_ptr<Impl> m_;
};

// ---- Schraeg gesehene Ziele --------------------------------------------------------------------------------------------
// Ein an der Wand haengendes Papiertarget sieht man selten frontal: die Felder werden gestaucht, zu Parallelogrammen
// geschert und ggf. gedreht. Der Kreuzungsfinder (ChESS, Bennett & Lasenby) reagiert auf jede X-Kreuzung unabhaengig von
// Drehung und Stauchung; mehrere Bildpyramidenstufen decken kleine bis sehr grosse Felder ab.
struct Junction {
    double x = 0, y = 0;        // stetige Koordinaten
    double response = 0;        // relativer Kontrast (etwa wie (hell - dunkel) / (hell + dunkel))
    int level = 0;              // Pyramidenstufe (Feldkante mindestens ca. 5 * 2^level Pixel)
};
PC_CORE_EXPORT std::vector<Junction> detectJunctions(const GrayImage& img, int maxJunctions = 400, double minRel = 0.25,
                                                     double minAbs = 8, bool wrapX = true);

// Vergleich mit der Vorlage unter einer affinen Abbildung (Streckung je Achse, Scherung, Drehung). Die Abbildung
// (a11 a12; a21 a22) bildet die Vorlage in Einheiten der Feldkante auf Bildpixel ab, relativ zum Mittelpunkt.
struct AffineMatch {
    double score = -1;          // normierte Kreuzkorrelation, -1..1 (negativ = Muster um 90 Grad gedreht, wird als Betrag gezaehlt)
    double cx = 0, cy = 0;      // verfeinerter Mittelpunkt
    double a11 = 1, a12 = 0, a21 = 0, a22 = 1;
    double sizePx() const { return std::sqrt(std::abs(a11 * a22 - a12 * a21)); }   // mittlere Feldkante (inline: kein DLL-Export noetig)
};
class PC_CORE_EXPORT AffineMatcher {
public:
    AffineMatcher(const GrayImage& tmpl, double cx, double cy, double squarePx);
    bool valid() const { return static_cast<bool>(m_); }
    // (x, y): Startpunkt, expectedPx: erwartete Feldkante bei frontaler Ansicht (aus der Entfernung), maxRollDeg: groesste
    // Drehung des Papiers in der Bildebene. Sucht Streckung, Scherung, Drehung und Mittelpunkt mit dem besten Vergleich.
    AffineMatch match(const GrayImage& img, double x, double y, double expectedPx, bool wrapX = true, double maxRollDeg = 45) const;
private:
    struct Impl;
    std::shared_ptr<Impl> m_;
};

// Aufbau des Musters unter der Abbildung eines Treffers: vier Felder um den Mittelpunkt, diagonal gleich hell, benachbart
// verschieden, jedes Feld einheitlich. Schuetzt vor Zufallstreffern auf Stoff, Gittern und Fensterflaechen.
struct QuadCheck {
    double contrast = 0;        // Helligkeitsunterschied zwischen den beiden Diagonalpaaren (Grauwerte)
    double michelson = 0;       // contrast relativ zur mittleren Helligkeit (0..1)
    double diagonal = 0;        // mittlere Abweichung innerhalb der Diagonalpaare relativ zu contrast (klein = gut)
    double spread = 0;          // mittlere Streuung in den Feldern relativ zu contrast (klein = gut)
    double surround = 0;        // Helligkeit des Umfelds (1,25 bis 1,6 Feldkanten) zwischen dunklem (0) und hellem (1) Feld
    bool ok = false;
};
PC_CORE_EXPORT QuadCheck checkQuadrants(const GrayImage& img, const AffineMatch& m, bool wrapX = true);

// Vergleicht viele Kandidaten (x, y, erwartete Feldkante) auf mehreren Threads; Ergebnis in derselben Reihenfolge.
struct AffineCandidate { double x, y, expectedPx; };
PC_CORE_EXPORT std::vector<AffineMatch> matchAffineMany(const AffineMatcher& matcher, const GrayImage& img,
                                                        const std::vector<AffineCandidate>& cands, bool wrapX = true, double maxRollDeg = 45);

// Verfeinert einen Mittelpunkt (Sattelpunkt der Helligkeit) ueber die Bildgradienten. Gibt false zurueck, wenn die
// Verschiebung unplausibel gross wird; x,y bleiben dann unveraendert.
PC_CORE_EXPORT bool refineSaddle(const GrayImage& img, double sizePx, double& x, double& y);

// Ort einer Zielmarke im Raum: In der Umgebung des Pixels (px, py) des Entfernungsbildes (equirektangulaer, depth < 0 =
// leer) wird eine Ebene durch die Punkte gelegt und der Sehstrahl des Pixels mit ihr geschnitten. Das ist genauer als der
// Entfernungswert eines einzelnen Pixels. Ergebnis relativ zum Standpunkt (Meter, Achsen wie das Panorama).
struct SurfacePoint {
    double xyz[3] = {0, 0, 0};
    double normal[3] = {0, 0, 0};
    double range = 0;           // Abstand zum Standpunkt
    double planeRms = 0;        // Abweichung der Punkte von der Ebene (Meter)
    int used = 0;               // Zahl der verwendeten Punkte
    bool plane = false;         // false: nur der Entfernungswert des Pixels (zu wenige Punkte oder streifender Strahl)
};
PC_CORE_EXPORT bool locateOnSurface(const std::vector<float>& depth, int w, int h, double px, double py, double radiusPx,
                                    SurfacePoint& out);

// Richtung eines Pixels (Einheitsvektor, Panorama-Achsen) und Gegenstueck.
PC_CORE_EXPORT void panoramaDirection(double px, double py, int w, int h, double dir[3]);
PC_CORE_EXPORT void panoramaPixel(const double dir[3], int w, int h, double& px, double& py);

}  // namespace pc::core
