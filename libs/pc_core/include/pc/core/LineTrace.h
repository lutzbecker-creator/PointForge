#pragma once
#include <pc_core_export.h>
#include <array>
#include <string>
#include <vector>

namespace pc::core {

// Automatische Linienerkennung in einer Punktwolke, die in einer Ebene (2D) gezeigt wird (Schnittbild): Ein Klick auf eine
// linienhafte Struktur (Wandspur im waagerechten Schnitt, Boden-/Deckenkante im senkrechten Schnitt, Rohr, Kante ...) liefert die
// Mittellinie als Polylinie. Die Spur wird Schritt fuer Schritt verfolgt (auch um Ecken, ueber kleine Luecken, bis zur Verzweigung
// geradeaus), danach vereinfacht und an Ecken aus den Geradenstuecken neu geschnitten.
struct TraceParams {
    double halfWidth = 0.05;      // halbe Breite der Struktur (Meter): Punkte bis zu diesem Abstand zaehlen zur Linie
    double gap = 0.5;             // groesste Luecke (Meter), die ueberbrueckt wird
    double tolerance = 0.0;       // Abweichung bei der Vereinfachung (Meter); 0 = 0,4 * halfWidth
    int maxVertices = 20000;      // Schutz gegen Endlosschleifen
};

struct TraceResult {
    std::vector<std::array<double, 2>> pts;     // Eckpunkte in den Koordinaten der Eingabe
    bool closed = false;                        // Linie schliesst sich (letzter Punkt ist nicht wiederholt)
    std::string error;                          // leer = Erfolg
    bool ok() const { return error.empty() && pts.size() >= 2; }
};

// xy: 2 Werte je Punkt (x, y), Koordinaten relativ zu einem beliebigen Ursprung (float genuegt); (px, py) = Klickposition im selben System.
PC_CORE_EXPORT TraceResult traceLine(const std::vector<float>& xy, double px, double py, const TraceParams& params);

// Douglas-Peucker; bei closed wird der Ring als Schleife behandelt (kein wiederholter Endpunkt in pts)
PC_CORE_EXPORT std::vector<std::array<double, 2>> simplifyPolyline(const std::vector<std::array<double, 2>>& pts, double tol, bool closed);

}  // namespace pc::core
