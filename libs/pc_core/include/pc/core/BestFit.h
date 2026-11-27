#pragma once
#include <pc_core_export.h>
#include <array>
#include <string>
#include <vector>

// Best-Fit-Registrierung ueber gemeinsame Zielpunkte (Qt-frei, nur Standardbibliothek).
//
// Eingang sind Beobachtungen: "Scan s sieht Zielpunkt p an der Stelle w" (w in Projektkoordinaten, mit der aktuellen
// Lage des Scans). Gesucht ist je beweglichem Scan eine Zusatzbewegung D (Welt -> Welt), sodass alle Beobachtungen eines
// Zielpunkts moeglichst zusammenfallen (kleinste Quadrate). Die neue Lage eines Scans ist D * aktuelle Lage.
//
//  - Festgehaltene Scans (fixed) bleiben, wo sie sind. Zielpunkte, die ein festgehaltener Scan sieht, liegen fest
//    (Mittel der festgehaltenen Beobachtungen); die beweglichen Scans werden darauf ausgerichtet.
//  - Ohne festgehaltenen Scan (in einem zusammenhaengenden Teil des Netzes) gibt es eine freie Ausgleichung: das
//    Ergebnis wird so gelegt, dass die Scans moeglichst nah an ihrer bisherigen Lage bleiben (kleinste Verschiebung).
//  - Scans mit horizontal = true duerfen sich nur um die Z-Achse drehen und beliebig verschieben (4 Parameter),
//    die anderen frei (6 Parameter).
//  - Scans ohne ausreichend gemeinsame Zielpunkte werden nicht bewegt und mit Begruendung gemeldet.
//  - Sollkoordinaten: ein zusaetzlicher Eintrag in scans mit absolute = true (und fixed = true) nimmt die bekannten
//    Koordinaten als Beobachtungen auf; so zaehlt auch ein Punkt, den nur ein Scan sieht (siehe ScanInfo::absolute).
//  - Ausreisser: ist tolerance > 0, wird die Beobachtung mit dem groessten Restfehler ueber der Toleranz ausgeschlossen
//    und neu gerechnet, bis alle darunter liegen (oder ein Ausschluss die Berechnung unmoeglich machte).
namespace pc::core::bestfit {

using Vec3 = std::array<double, 3>;
using Mat4 = std::array<double, 16>;      // zeilenweise

struct Observation {
    int scan = 0;          // Index in der Scanliste
    int point = 0;         // Index des Zielpunkts (gleiche Nummer = gleicher Punkt)
    Vec3 world{};          // aktuelle Lage in Projektkoordinaten
    double weight = 1.0;   // Gewicht (1 / Standardabweichung zum Quadrat, nur das Verhaeltnis zaehlt); groesser = mehr Einfluss
};

struct ScanInfo {
    bool fixed = false;        // festgehalten (Referenz)
    bool horizontal = true;    // nur Drehung um Z erlaubt
    // Sollwerte: Die Beobachtungen dieses (gedachten, festgehaltenen) Scans sind bekannte Koordinaten (Sollkoordinaten).
    // Ein Zielpunkt mit solcher Beobachtung liegt genau dort; Beobachtungen echter festgehaltener Scans zaehlen dann
    // nicht mehr fuer seine Lage. Die Beobachtungen dieses Scans gehen nicht in die Restfehler ein.
    bool absolute = false;
};

struct Options {
    double tolerance = 0.0;        // Meter; 0 = keine automatische Ausreisser-Entfernung
    int maxIterations = 1000;
    double convergence = 1e-10;    // Meter: groesste Aenderung einer Beobachtung zwischen zwei Durchlaeufen
    int maxRejections = 100;
};

struct ScanResult {
    bool computed = false;         // false: Scan unveraendert (festgehalten, nicht verbunden oder nicht genug Punkte)
    bool fixed = false;
    std::string note;              // Begruendung, wenn nicht berechnet
    Mat4 delta{};                  // Zusatzbewegung D (Einheitsmatrix, wenn nicht berechnet)
    int points = 0;                // Zielpunkte, die in die Rechnung eingingen
    double rms = 0.0;              // Restfehler der Beobachtungen dieses Scans (Meter)
    double shift = 0.0;            // Verschiebung des Schwerpunkts seiner Zielpunkte (Meter)
    double angleDeg = 0.0;         // Drehwinkel der Zusatzbewegung (Grad)
};

struct ObservationResult {
    int scan = 0;
    int point = 0;
    double residual = 0.0;         // Abstand zur ausgeglichenen Lage des Zielpunkts (Meter)
    bool rejected = false;         // als Ausreisser ausgeschlossen
    bool used = false;             // ging in die Rechnung ein (Zielpunkt hat mindestens zwei aktive Beobachtungen)
};

struct Result {
    std::vector<ScanResult> scans;
    std::vector<ObservationResult> observations;
    std::vector<Vec3> points;          // ausgeglichene Lage der Zielpunkte (nur gueltig, wenn pointValid)
    std::vector<bool> pointValid;
    int iterations = 0;                // groesste Zahl von Durchlaeufen
    bool converged = true;
    double rms = 0.0;                  // Restfehler aller benutzten Beobachtungen
    int rejected = 0;
};

// Rechnet. scans: Eigenschaften je Scan; pointCount: Anzahl der Zielpunkte (Indizes 0..pointCount-1).
PC_CORE_EXPORT Result solve(const std::vector<ScanInfo>& scans, int pointCount, const std::vector<Observation>& obs,
                            const Options& options = {});

// Bausteine (auch fuer Tests): beste starre Abbildung dst ~ R*src + t. zOnly: nur Drehung um Z.
// false bei zu wenigen oder entarteten Punkten (note erklaert).
// weights (optional, gleiche Zahl wie Punkte): gewichtete kleinste Quadrate.
PC_CORE_EXPORT bool fitRigid(const std::vector<Vec3>& src, const std::vector<Vec3>& dst, bool zOnly, Mat4& out, std::string* note,
                             const std::vector<double>* weights = nullptr);

PC_CORE_EXPORT Mat4 identity();
PC_CORE_EXPORT Mat4 multiply(const Mat4& a, const Mat4& b);
PC_CORE_EXPORT Vec3 transformPoint(const Mat4& m, const Vec3& p);

}  // namespace pc::core::bestfit
