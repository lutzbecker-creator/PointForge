#pragma once
#include <pc/base/Types.h>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace pc::core {

// Ein Block Punkte. Positionen liegen als float relativ zu origin,
// damit grosse Koordinaten (UTM, Landeskoordinaten) nicht an Genauigkeit verlieren.
struct PointCloudChunk {
    std::vector<float>    xyz;         // 3 Werte je Punkt
    std::vector<uint8_t>  rgb;         // optional: 3 Bytes je Punkt
    std::vector<float>    intensity;   // optional
    std::vector<uint32_t> stationIdx;  // Index in ScanStationManager
    std::vector<uint8_t>  classId;     // optional: Klasse je Punkt (siehe Classification.h; 0 = nicht klassifiziert)
    std::vector<uint8_t>  normalRgb;   // optional: Farbe nach Flaechennormale (3 Bytes je Punkt), nur fuer die Anzeige berechnet
    base::Vec3d           origin = base::Vec3d::Zero();  // Originalkoordinaten
    base::BBox3d          bounds;
    int                   lodLevel = 0;

    size_t pointCount() const { return xyz.size() / 3; }
};

}  // namespace pc::core
