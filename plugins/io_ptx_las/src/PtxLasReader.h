#pragma once
#include <pc/core/PointCloudChunk.h>
#include <pc/core/ProgressSink.h>
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

// Qt-freie Leser fuer Leica/FARO-Austauschformate: PTX (mehrere Scans mit Lage) und LAS (unkomprimiert).
// Die proprietaeren Formate .blk (Leica) und .fls (FARO) lassen sich ohne SDK nicht lesen; beide Hersteller
// exportieren aber PTX, LAS und E57.
namespace pc::ioptxlas {

struct ReadOptions {
    uint32_t            firstStationIdx = 0;     // Scan k bekommt firstStationIdx + k
    size_t              chunkPoints = 1'000'000;
    core::ProgressSink* progress = nullptr;
};

struct ScanData {
    std::string name;
    std::vector<std::shared_ptr<core::PointCloudChunk>> chunks;
    int64_t pointCount = 0;
    bool    hasRgb = false;
    bool    hasIntensity = false;
    bool    hasPose = false;                      // Punkte liegen im Scannersystem, pose bringt sie ins Dateisystem
    std::array<double, 16> pose{};                // 4x4 spaltenweise (Eigen-Reihenfolge), Scan -> Datei
    bool    hasPosition = false;
    std::array<double, 3> position{};
    int64_t skipped = 0;                          // ungueltige Punkte (0 0 0 bei PTX)
};

struct ReadResult {
    std::vector<ScanData> scans;
    std::string format;        // "PTX" oder "LAS"
    std::string description;
    std::string error;         // leer = Erfolg
    bool        cancelled = false;
    bool ok() const { return error.empty() && !cancelled && !scans.empty(); }
};

ReadResult readPtx(const std::filesystem::path& file, const ReadOptions& opt);
ReadResult readLas(const std::filesystem::path& file, const ReadOptions& opt);

// Erkennt die Art an der Endung (.ptx oder .las/.laz) und ruft den passenden Leser.
ReadResult readFile(const std::filesystem::path& file, const ReadOptions& opt);

}  // namespace pc::ioptxlas
