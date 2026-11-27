#pragma once
#include <pc/core/PointCloudChunk.h>
#include <pc/core/ProgressSink.h>
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

// E57-Leser auf Basis von libE57Format (Simple API). Keine Qt-Abhaengigkeit.
namespace pc::ioe57 {

// Ein Pinhole-Bild (z. B. Wuerfelseite) mit den Kameraangaben aus der Datei; das Bild liegt noch als JPEG/PNG vor.
struct PinholeFace {
    std::vector<uint8_t> data;
    std::string format;                     // "jpg" oder "png"
    int64_t width = 0, height = 0;
    double focalLength = 0, pixelWidth = 0, pixelHeight = 0;     // Meter
    double principalX = 0, principalY = 0;                        // Pixel
    std::array<double, 16> pose{};          // Kamera -> Dateisystem (4x4, spaltenweise)
};

struct ScanData {
    std::string name;
    std::string guid;
    std::array<double, 16> pose{};          // 4x4 spaltenweise, Scan -> Dateisystem
    bool hasPose = false;                   // false = Einheitspose
    std::array<double, 3> position{};       // Scannerstandpunkt (Verschiebung der Pose)
    std::vector<std::shared_ptr<core::PointCloudChunk>> chunks;
    int64_t pointCount = 0;
    int64_t skipped = 0;                    // Punkte mit ungueltigem Status
    bool hasRgb = false;
    bool hasIntensity = false;
    std::vector<uint8_t> panorama;          // 360-Grad-Bild (Kugelprojektion) aus images2D, JPEG oder PNG; leer = keins
    std::string panoramaFormat;             // "jpg" oder "png"
    std::vector<PinholeFace> faces;         // Pinhole-Bilder, die zu diesem Scan gehoeren (zum Zusammensetzen)
    std::vector<float> sampleXyz;           // Stichprobe farbiger Punkte (Scanner-System) zum Pruefen der Bildlage
    std::vector<uint8_t> sampleRgb;
};

struct FileData {
    std::vector<ScanData> scans;            // nur Scans mit mindestens einem Punkt
    int     skippedScans = 0;               // Scans ohne kartesische oder Kugelkoordinaten
    std::string error;
    std::string imageInfo;                  // Bericht ueber die Bilder der Datei (fuer die Statuszeile)
    bool    cancelled = false;
};

// firstStationIdx: Der erste gelieferte Scan bekommt diesen Standpunktindex, jeder weitere einen mehr.
FileData readE57(const std::filesystem::path& file, uint32_t firstStationIdx, size_t chunkPoints,
                 core::ProgressSink* progress);

}  // namespace pc::ioe57
