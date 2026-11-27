#pragma once
#include <pc/core/ApplicationContext.h>
#include <pc/core/BestFit.h>
#include <QString>
#include <QStringList>
#include <cmath>
#include <map>
#include <vector>

// Best-Fit ueber Zielpunkte mit gleicher Nummer, optional mit Sollkoordinaten (Georeferenzierung), und die zugehoerigen
// Tabellen fuer Dialog und Bericht. Rechenkern: core/BestFit.h.
namespace pfreg {

// Ein Zielpunkt (Nummer) mit Messung, Sollkoordinaten und - nach einer Rechnung - den Restfehlern.
struct PointRow {
    QString number;
    int scans = 0;                          // Scans, die den Punkt sehen
    bool hasMeasured = false;
    double mx = 0, my = 0, mz = 0;          // Messung: Mittel der Lage in Projektkoordinaten (aktuelle Registrierung)

    bool hasSoll = false;
    double sx = 0, sy = 0, sz = 0;          // Sollkoordinaten
    pc::core::ControlRole role = pc::core::ControlRole::Transformation;
    bool use = true;                        // Verwenden (Sollpunkt: "aktiv"; Zielpunkt ohne Sollkoordinaten: nicht ausgeschlossen)
    QString description;
    double sigmaMm = 0;                     // Standardabweichung fuer die Gewichtung (0 = nicht angegeben: Standardwert)

    // Ergebnis einer Rechnung (nur gueltig, wenn computed)
    bool computed = false;
    bool hasAfter = false;
    double ax = 0, ay = 0, az = 0;          // Lage nach der Registrierung (Mittel)
    bool hasVector = false;                 // Restfehler gegen die Sollkoordinaten (sonst gegen das Mittel)
    double dx = 0, dy = 0, dz = 0;          // Meter: nachher minus Soll
    bool hasSd = false;                     // Standardabweichung der Beobachtungen aus den Scans (ab 2 Scans)
    double sdx = 0, sdy = 0, sdz = 0, sd3 = 0;   // Meter: je Richtung und gesamt
    bool hasMax = false;
    double maxM = 0;                        // groesster Abstand einer Beobachtung zu Soll bzw. Mittel (Meter)
    int rejected = 0;                       // als Ausreisser ausgeschlossene Beobachtungen
    bool scanNotComputed = false;           // ein beweglicher Scan dieses Punkts liess sich nicht berechnen: Restfehler gelten fuer die unveraenderte Lage
    bool inSolve = false;                   // ging in die Berechnung ein
    bool asTransformation = false;          // als Transformationspunkt gegen die Sollkoordinaten
    bool asCheck = false;                   // nur Kontrolle gegen die Sollkoordinaten
    double dist3() const { return std::sqrt(dx * dx + dy * dy + dz * dz); }
};

struct ScanRow {
    QString id, label;
    bool fixed = false, computed = false;
    QString note;
    int points = 0;
    int sollPoints = 0;                     // Transformationspunkte mit Sollkoordinaten, die der Scan sieht
    int observations = 0;                   // Ziele mit Nummer in diesem Scan (alle, auch nicht verwendete)
    double rmsM = 0, shiftM = 0, angleDeg = 0;
};

struct GroupStats {
    int points = 0, observations = 0;
    double rms3M = 0, rmsXyM = 0, rmsZM = 0, maxM = 0;
    double rmsXM = 0, rmsYM = 0;                       // Quadratmittel je Richtung
    double meanXM = 0, meanYM = 0, meanZM = 0;         // Mittelwert der Restfehler je Richtung (systematischer Anteil)
    double sdXM = 0, sdYM = 0, sdZM = 0, sd3M = 0;     // Standardabweichung der Restfehler je Richtung und gesamt (ab 2 Beobachtungen)
    bool hasSd = false;
};

struct TargetFit {
    QString error;                          // leer = in Ordnung
    bool useSoll = false;
    double toleranceM = 0;
    std::map<QString, pc::core::bestfit::Mat4> deltas;   // Zusatzbewegung je beweglichem Scan
    std::vector<PointRow> rows;
    std::vector<ScanRow> scans;
    QStringList notes;
    int movable = 0, held = 0, usedPoints = 0, usedObservations = 0, rejected = 0, iterations = 0, unnumbered = 0;
    bool converged = true;
    double rmsM = 0;                        // Restfehler der Zielpunkte untereinander
    int sollTransformation = 0, sollCheck = 0;
    GroupStats statTransformation, statCheck;
    bool blockApplied = false;              // alle Scans als starrer Block auf die Sollkoordinaten ausgerichtet (Scans einzeln nicht berechenbar)
    int blockPoints = 0;
    double blockShiftM = 0, blockAngleDeg = 0;
};

// Alle Zielpunkte des Projekts und alle Sollpunkte, ohne Ergebnis.
std::vector<PointRow> collectPointRows(const pc::core::ApplicationContext& ctx);

// Rechnet, ohne etwas zu veraendern. moving: Scans, die bewegt werden duerfen. useSoll: Sollkoordinaten verwenden.
// post: weitere Zusatzbewegung je Scan, die nach der Rechnung gilt (z. B. aus ICP); die Restfehler gelten fuer die Lage danach.
// block: lassen sich die Scans einzeln nicht berechnen (zu wenige Punkte je Scan), werden alle Scans als starrer Block
// (Lage untereinander unveraendert bzw. nach post) auf die Sollkoordinaten ausgerichtet.
TargetFit computeTargetFit(pc::core::ApplicationContext& ctx, const QStringList& moving, double toleranceM, bool useSoll,
                           const std::map<QString, pc::core::bestfit::Mat4>* post = nullptr, bool block = false);

// Text des Ergebnisses (Protokoll und Berichtsfenster)
QString formatTargetFit(const pc::core::ApplicationContext& ctx, const TargetFit& fit);

// Text einer Statistik: RMS (3D, Lage, Hoehe), groesster Wert, Standardabweichung gesamt und je Richtung, Mittelwerte.
// html: Zeilenumbruch als <br>, sonst \n.
QString formatGroupStats(const GroupStats& g, bool html = false);

// Anzeigename eines Scans: "D0001 (Name)"
QString scanLabel(const pc::core::ApplicationContext& ctx, const QString& id);

}  // namespace pfreg
