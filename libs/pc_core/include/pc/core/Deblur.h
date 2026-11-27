#pragma once
#include <pc/core/TargetDetect.h>
#include <pc_core_export.h>
#include <cstdint>
#include <vector>

// Schaerfung eines Kamerabilds mit Hilfe eines scharfen Intensitaetsbilds desselben Standpunkts (Qt-frei).
// Ein drehender Scanner belichtet das Kamerabild waehrend der Bewegung: die Unschaerfe ist dann eine Streifen-Unschaerfe
// (Mittelung ueber L Pixel in einer Richtung). Die Laenge L wird aus dem Vergleich der Helligkeitsverlaeufe mit dem
// Intensitaetsbild geschaetzt und danach mit Richardson-Lucy herausgerechnet.
namespace pc::core {

struct BlurEstimate {
    enum Direction { None = 0, Horizontal = 1, Vertical = 2, Gaussian = 3 };   // Gaussian: allseitig weich, length = Sigma
    Direction direction = None;
    double length = 0;          // Laenge der Streifen-Unschaerfe in Pixeln des Kamerabilds (bei Gaussian: Sigma)
    double corrNone = 0;        // Uebereinstimmung der Kanten ohne Korrektur (-1..1)
    double corrBest = 0;        // Uebereinstimmung nach Weichzeichnen des Intensitaetsbilds um length
    int shiftX = 0, shiftY = 0; // gefundener Versatz des Intensitaetsbilds (Pixel des Kamerabilds)
    size_t samples = 0;         // Zahl der verglichenen Kantenpixel
    double widthH = 0, widthV = 0;   // mittlere Breite starker Kanten im Kamerabild (Pixel), waagerecht / senkrecht gemessen
    double guideLength = 0;     // Laenge nach dem Vergleich mit der Intensitaet (Gegenprobe), 0 = keine / andere Richtung
    bool reliable() const { return direction != None && samples >= 2000; }
};

// cam: Helligkeit des Kamerabilds; guide: Intensitaetsbild in derselben Groesse und Ausrichtung (equirektangular,
// waagerecht umlaufend); valid: je Pixel 1, wo das Intensitaetsbild echte Messpunkte hat (leer = ueberall).
// minRatio: um dieses Verhaeltnis muessen die Kanten in einer Richtung breiter sein als quer dazu, damit eine Streifen-Unschaerfe
// gemeldet wird (kleiner = empfindlicher). useGuide false: die Intensitaet wird nicht zur Gegenprobe benutzt.
PC_CORE_EXPORT BlurEstimate estimateBlur(const GrayImage& cam, const GrayImage& guide, const std::vector<uint8_t>& valid = {},
                                         double maxLength = 60.0, double minRatio = 1.6, bool useGuide = true);

// Allseitiges Weichzeichnen mit Gauss-Naeherung (dreimal Mittelung je Achse); Hilfsfunktion auch fuer Tests.
PC_CORE_EXPORT std::vector<float> gaussBlur(const std::vector<float>& src, int w, int h, double sigma);

// Kantenschaerfung (Unsharp Mask) auf der Helligkeit: Y + amount * (Y - weichgezeichnetes Y), Rauschen unter coring Grauwerten
// bleibt unberuehrt. amount 0 liefert das Bild unveraendert.
PC_CORE_EXPORT std::vector<uint8_t> unsharpRgb(const uint8_t* rgb, int w, int h, double amount, double sigma, double coring = 2.0);

// Breite starker Kanten im Bild, gemessen als Helligkeitsunterschied / steilster Anstieg (Pixel). Eine scharfe Kante ist
// ein bis drei Pixel breit, Streifen-Unschaerfe der Laenge L macht sie in dieser Richtung etwa L breit.
// Liefert die Mediane der staerksten Kanten; count = Zahl der gemessenen Kanten je Richtung (Minimum).
PC_CORE_EXPORT void measureEdgeWidths(const GrayImage& img, double& widthH, double& widthV, size_t& count);

// Rechnet die Unschaerfe aus einem RGB-Bild (3 Kanaele verschachtelt) heraus. strength 0..1 mischt zwischen Original (0)
// und voller Entfaltung (1). Bei direction None kommt das Bild unveraendert zurueck.
PC_CORE_EXPORT std::vector<uint8_t> deblurRgb(const uint8_t* rgb, int w, int h, const BlurEstimate& est, int iterations = 12,
                                              double strength = 1.0);

// Doppelbild (Geisterbild) in senkrechter Richtung: das Kamerabild ist die Ueberlagerung von zwei Aufnahmen, die um offset Pixel
// gegeneinander versetzt sind: Y = (1 - weight) * X(y) + weight * X(y -/+ offset). Das entsteht z. B., wenn zwei Einzelfotos beim
// Zusammensetzen ueberblendet werden. An Kanten zeigt sich das als Stufe (Schulter) statt eines glatten Verlaufs.
struct GhostEstimate {
    bool found = false;
    double offset = 0;      // Versatz in Pixeln des Kamerabilds
    double weight = 0;      // Anteil der zweiten Kopie (0..0.5)
    int sign = 0;           // +1: die Kopie liegt weiter oben (kleineres y), -1: weiter unten
    double score = 0;       // Hoehe der Spitze in der Autokorrelation der Kanten (0..1), Mass fuer die Sicherheit
};
// Sucht einen senkrechten Versatz zwischen 3 und maxOffset Pixeln. minScore: Mindesthoehe der Spitze (kleiner = empfindlicher).
PC_CORE_EXPORT GhostEstimate estimateGhost(const GrayImage& cam, double maxOffset = 80.0, double minScore = 0.04);
// Bestimmt zu gegebenem Versatz die Richtung der Kopie: oben (+1) oder unten (-1), jeweils die, die die Spitze besser entfernt.
// Mit bestWeight wird zusaetzlich der Anteil gesucht, bei dem die Spitze verschwindet (weight ist dann nur der Startwert).
PC_CORE_EXPORT int ghostSign(const GrayImage& cam, int offset, double weight, double* bestWeight = nullptr);
// Rechnet das Doppelbild aus einem RGB-Bild heraus (rekursiv, spaltenweise). strength 0..1 mischt zwischen Original und Ergebnis.
PC_CORE_EXPORT std::vector<uint8_t> deghostRgb(const uint8_t* rgb, int w, int h, int offset, double weight, int sign, double strength = 1.0);

// Mittelung ueber length Pixel (waagerecht mit Umlauf, sonst senkrecht mit Randfortsetzung); Hilfsfunktion, auch fuer Tests.
PC_CORE_EXPORT std::vector<float> boxBlur(const std::vector<float>& src, int w, int h, double length, bool horizontal);

// Bilinear auf neue Groesse (Verkleinern mit Flaechenmittelung).
PC_CORE_EXPORT GrayImage resizeGray(const GrayImage& src, int w, int h);

}  // namespace pc::core
