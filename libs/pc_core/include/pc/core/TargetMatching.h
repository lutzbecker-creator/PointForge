#pragma once
#include <pc_core_export.h>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace pc::core {

// Ein erkanntes Ziel fuer den Abgleich ueber mehrere Scans: Welt-Lage und (optional) der Intensitaetsausschnitt um das Ziel.
struct TargetObservation {
    std::string id;                 // Ziel-ID
    std::string scanId;
    std::string number;             // leer = noch keine Punktnummer
    double world[3] = {0, 0, 0};    // Lage im Projekt (Scan-Transformation angewendet)
    int thumbSize = 0;              // Kantenlaenge des quadratischen Ausschnitts in Pixeln, 0 = keiner
    std::vector<uint8_t> thumb;     // Graustufen, thumbSize^2
};

struct NumberSuggestion {
    std::string number;
    std::string fromId;             // Ziel, von dem die Nummer stammt
    double distance = 0;            // Abstand der beiden Ziele (Meter)
    double similarity = -1;         // Bildaehnlichkeit 0..1, -1 = nicht vergleichbar
};

// Aehnlichkeit zweier gleich grosser Graustufen-Ausschnitte (normierte Kreuzkorrelation der Mitte, mit kleiner Verschiebung); -1 = nicht vergleichbar.
PC_CORE_EXPORT double thumbSimilarity(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int size);

// Schlaegt fuer Ziele ohne Nummer die Nummer desselben physischen Ziels aus einem anderen Scan vor: Ziele mit Nummer in einem anderen Scan
// innerhalb von radius (Meter) gelten als dasselbe Ziel. Bei mehreren Kandidaten mit verschiedener Nummer entscheiden Abstand und
// Bildaehnlichkeit; ist es nicht eindeutig, gibt es keinen Vorschlag. Dieselbe Nummer wird in einem Scan nur einmal vorgeschlagen.
// Ergebnis: Ziel-ID -> Vorschlag.
PC_CORE_EXPORT std::map<std::string, NumberSuggestion> suggestNumbers(const std::vector<TargetObservation>& obs, double radius);

}  // namespace pc::core
