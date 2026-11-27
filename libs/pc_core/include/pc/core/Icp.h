#pragma once
#include <pc_core_export.h>
#include <pc/core/BestFit.h>
#include <array>
#include <functional>
#include <string>
#include <vector>

// Best-Fit direkt ueber die Punktwolken (ICP mit Punkt-zu-Ebene-Abstand), Qt-frei.
//
// Mehrere Scans werden gleichzeitig aufeinander ausgerichtet: jeder bewegliche Scan sucht zu seinen (unterabgetasteten)
// Punkten in allen anderen Scans den naechsten Punkt und minimiert den Abstand zur Ebene dort. Die Scans werden reihum
// verbessert, bis sich nichts mehr aendert. Der Suchradius schrumpft dabei vom Start- auf den Endwert.
//  - Festgehaltene Scans bleiben an ihrem Platz und dienen als Referenz.
//  - Scans mit horizontal = true drehen sich nur um Z (4 Parameter), die anderen frei (6 Parameter).
//  - Ohne festgehaltenen Scan wird der Block am Ende so gelegt, dass die Scans moeglichst nah an ihrer bisherigen Lage
//    bleiben (wie beim Best-Fit ueber Zielpunkte).
//  - Gebraucht wird eine grobe Startlage: Abweichungen bis in die Groessenordnung des Startradius werden ausgeglichen.
namespace pc::core::icp {

using bestfit::Mat4;
using bestfit::Vec3;

struct ScanCloud {
    std::vector<double> xyz;       // Punkte im Scan-Koordinatensystem (Original, mit Ursprung), 3 Werte je Punkt
    Mat4 pose = bestfit::identity();   // aktuelle Lage: Welt = pose * Scan
    bool fixed = false;
    bool horizontal = true;
    std::array<double, 3> station{0.0, 0.0, 0.0};   // Standpunkt des Scanners im Scan-Koordinatensystem (Standard: Ursprung)
};

struct Options {
    double spacing = 0.05;         // Meter: Abstand der unterabgetasteten Punkte (Voxelgroesse)
    double startRadius = 1.0;      // Meter: groesster Abstand, bis zu dem Punkte als zusammengehoerig gelten
    double endRadius = 0.10;       // Meter: kleinster Suchabstand am Ende
    int iterations = 40;
    int maxSourcePoints = 20000;   // je Scan und Durchlauf verwendete Punkte
    double convergence = 1e-4;     // Meter: groesste Bewegung eines Punkts zwischen zwei Durchlaeufen
    int minCorrespondences = 100;  // darunter gilt ein Scan als nicht ausreichend ueberlappend
    // Normalen zum Standpunkt ausrichten (sie zeigen zum Scanner hin): Zwei Stellen gehoeren nur zusammen, wenn ihre Normalen
    // gleich gerichtet sind. Gegenueberliegende Seiten einer Wand oder Decke (oben/unten, links/rechts) werden so nicht
    // aufeinandergelegt. Aus: Die Richtung der Normale zaehlt nicht (nur die Achse).
    bool orientNormals = true;
};

struct ScanResult {
    bool computed = false;
    bool fixed = false;
    std::string note;              // Begruendung bzw. Warnung
    Mat4 delta = bestfit::identity();   // Zusatzbewegung (Welt -> Welt) gegenueber der Startlage
    double rms = 0.0;              // Abstand zur Ebene der Gegenstelle am Ende (Meter), nur Paare innerhalb des Endradius
    double overlap = 0.0;          // Anteil der Punkte mit Gegenstelle innerhalb des Endradius (0..1)
    int correspondences = 0;
    double shift = 0.0;            // Verschiebung des Schwerpunkts (Meter)
    double angleDeg = 0.0;         // Drehwinkel der Zusatzbewegung (Grad)
};

struct Result {
    std::vector<ScanResult> scans;
    int iterations = 0;
    bool converged = false;
    bool cancelled = false;
    double rms = 0.0;              // ueber alle beweglichen Scans (Meter)
};

// progress(schritt, schritte, text) liefert false zum Abbrechen (dann sind die Scans auf dem Stand des letzten Durchlaufs).
using Progress = std::function<bool(int, int, const std::string&)>;

PC_CORE_EXPORT Result run(const std::vector<ScanCloud>& scans, const Options& options = {}, const Progress& progress = {});

}  // namespace pc::core::icp
