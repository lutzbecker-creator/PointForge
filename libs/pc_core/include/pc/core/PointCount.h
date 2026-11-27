#pragma once
#include <pc_core_export.h>
#include <pc/base/Types.h>
#include <pc/core/Octree.h>
#include <pc/core/PointCloudChunk.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace pc::core {

class DataManager;
class TransformationManager;

// Unveraenderliche Momentaufnahme eines Datensatzes zum Zaehlen in einem Hintergrund-Thread.
struct CountSource {
    base::Matrix4d T = base::Matrix4d::Identity();                 // Datensatz -> Projektkoordinaten
    std::vector<std::shared_ptr<PointCloudChunk>> chunks;          // Punkte im Speicher
    std::shared_ptr<OctreeFile> octree;                            // Punkte auf der Platte (nur wenn chunks leer)
};

std::vector<CountSource> PC_CORE_EXPORT makeCountSources(const DataManager& data, const TransformationManager& transforms);

// Anzahl der Punkte in einem (um die Hochachse durch seine Mitte gedrehten) Quader in Projektkoordinaten.
// box: xmin, xmax, ymin, ymax, zmin, zmax vor dem Drehen, yaw im Bogenmass. Octree-Knoten, die ganz im Quader liegen, werden ohne
// Lesen gezaehlt, Knoten ausserhalb uebersprungen; nur Knoten am Rand werden gelesen. cancel (optional): bei true wird abgebrochen
// (Ergebnis dann -1).
int64_t PC_CORE_EXPORT countPointsInBox(const std::vector<CountSource>& sources, const std::array<double, 6>& box, double yaw,
                                         const std::atomic<bool>* cancel = nullptr);

}  // namespace pc::core
