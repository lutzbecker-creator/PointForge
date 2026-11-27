#pragma once
#include <pc_core_export.h>
#include <pc/core/Octree.h>
#include <pc/core/PointCloudChunk.h>
#include <pc/core/ProgressSink.h>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Entscheidet, welche Datensaetze im Arbeitsspeicher liegen und welche als Octree von der Platte nachgeladen werden.
// Das Projekt speichert grosse Scans immer als Octree (portabel); jeder Rechner waehlt beim Laden selbst. Kein Qt.
namespace pc::core {

enum class ResidencyMode {
    Auto   = 0,   // so viel wie in das Speicherbudget passt, der Rest als Octree
    Memory = 1,   // alles im Arbeitsspeicher (bis zur Sicherheitsgrenze des Rechners)
    Octree = 2    // alles als Octree von der Platte
};

struct ResidencyItem {
    int64_t points = 0;
    bool    hasOctree = false;     // false: Datensatz liegt nur im Speicher (kein Octree vorhanden)
    bool    hasRgb = false;
    bool    hasIntensity = false;
};

// Physischer Arbeitsspeicher des Rechners in Bytes (0, wenn nicht ermittelbar).
PC_CORE_EXPORT uint64_t systemMemoryBytes();

// Grobe Schaetzung des Speicherbedarfs eines Datensatzes im Speicher (xyz, Farbe, Intensitaet, Standpunktindex).
PC_CORE_EXPORT uint64_t residentBytes(const ResidencyItem& item);

// Speicherbudget fuer Punktdaten. budgetGB > 0: dieser Wert (hoechstens 90 % des Rechners); 0 = 55 % des Arbeitsspeichers.
PC_CORE_EXPORT uint64_t memoryBudgetBytes(double budgetGB);

// Ein Eintrag je Datensatz: true = im Speicher halten. Datensaetze ohne Octree liegen ohnehin im Speicher und werden
// vom Budget abgezogen. Memory: alles bis hoechstens 90 % des Rechners (Rest als Octree).
PC_CORE_EXPORT std::vector<bool> planResidency(const std::vector<ResidencyItem>& items, ResidencyMode mode,
                                              uint64_t budgetBytes, uint64_t systemBytes);

// Liest alle Knoten einer Octree-Datei und fasst sie zu Bloecken von etwa blockPoints Punkten zusammen.
// false bei Abbruch oder Lesefehler.
PC_CORE_EXPORT bool readAllNodes(OctreeFile& file, std::vector<std::shared_ptr<PointCloudChunk>>& out,
                                 ProgressSink* progress, std::string* error, size_t blockPoints = 1'000'000);

}  // namespace pc::core
