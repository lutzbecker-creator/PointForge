#pragma once
#include <pc_core_export.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace pc::core {

// Schaetzt Flaechennormalen der Punkte (xyz: 3 float je Punkt) und liefert Farben dazu (rgb: 3 Byte je Punkt).
// Verfahren: Voxelraster, dessen Zellgroesse aus der Punktdichte so gewaehlt wird, dass je Zelle etwa 20 Punkte liegen;
// je Zelle gibt die Hauptkomponentenanalyse die Normale (kleinster Eigenvektor). Die Richtung der Normalen ist
// nicht eindeutig, deshalb faerbt der Betrag: X-Richtung rot, Y-Richtung gruen, Z-Richtung (Boden, Daecher) blau.
// Zellen mit zu wenigen Punkten werden grau. Laufzeit linear in der Punktzahl, Thread-sicher (keine globalen Daten).
PC_CORE_EXPORT void estimateNormalColors(const std::vector<float>& xyz, std::vector<uint8_t>& rgb);

// Farben nach der Richtung der Normale, bezogen auf den Standpunkt: Die Normale jedes Punkts wird zum Scanner seines Standpunkts
// hin ausgerichtet (stationIdx[i] -> stationPos). Damit unterscheiden sich gegenueberliegende Seiten (Wand links/rechts,
// Boden/Decke). Je Hauptrichtung gibt es eine Farbe; dazwischen wird nach dem Quadrat des Richtungsanteils gemischt.
struct NormalColorOptions {
    // Reihenfolge der Richtungen, in die die ausgerichtete Normale zeigt: +X, -X, +Y, -Y, +Z, -Z
    std::array<std::array<uint8_t, 3>, 6> colors{{{224, 48, 48}, {224, 144, 48}, {48, 176, 48}, {48, 176, 176}, {48, 112, 224}, {224, 208, 48}}};
    // Standpunkte in den Koordinaten von xyz, Index wie stationIdx; NaN = unbekannt
    std::vector<std::array<float, 3>> stationPos;
};
// Ohne gueltigen Standpunkt eines Punkts wird die Normale so gedreht, dass ihre groesste Komponente positiv ist.
PC_CORE_EXPORT void estimateNormalColors(const std::vector<float>& xyz, const std::vector<uint32_t>& stationIdx,
                                         const NormalColorOptions& options, std::vector<uint8_t>& rgb);

// Markiert Punkte auf (annaehernd) horizontalen Flaechen (Boden, Decken, Tischplatten): horizontal[i] = 1. Gleiches
// Voxelraster wie oben; eine Zelle zaehlt, wenn sie eben ist (Kanten, Ecken und Bewuchs bleiben stehen) und ihre Normale
// hoechstens maxAngleDeg von der Senkrechten (Z-Achse) abweicht. Gibt die Zahl der markierten Punkte zurueck.
// Allgemeiner: blendet je nach Schalter horizontale Flaechen und/oder Punkte ohne Normale aus. "Ohne Normale" sind Punkte in
// Zellen mit weniger als 5 Punkten (vereinzelte Punkte, Streupunkte, Rauschen), fuer die sich keine Flaeche berechnen laesst -
// aber nur, wenn auch die groebere Umgebung (Zelle 2-, 4-, 8-fach) weniger als 5 Punkte hat: duenn besetzte Flaechen (weit weg,
// ausgeduennte Anzeige) bleiben sichtbar.
// hidden[i] = 1 fuer auszublendende Punkte; Rueckgabe: ihre Zahl. Mit zu wenigen Punkten (< 8) wird nichts ausgeblendet.
PC_CORE_EXPORT size_t estimateHidden(const std::vector<float>& xyz, bool hideHorizontal, double maxAngleDeg, bool hideNoNormal,
                                     std::vector<uint8_t>& hidden);

PC_CORE_EXPORT size_t estimateHorizontal(const std::vector<float>& xyz, double maxAngleDeg, std::vector<uint8_t>& horizontal);

}  // namespace pc::core
