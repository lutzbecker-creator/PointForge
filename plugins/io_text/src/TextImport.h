#pragma once
#include <pc/core/PointCloudChunk.h>
#include <pc/core/ProgressSink.h>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

// Qt-freie Parser fuer ASCII-Punktwolken (XYZ, TXT, ASC, PTS, CSV) und PLY.
namespace pc::iotext {

struct ImportOptions {
    uint32_t            stationIdx = 0;          // wird in jedem Punkt als stationIdx eingetragen
    size_t              chunkPoints = 1'000'000; // Punkte je Chunk
    core::ProgressSink* progress = nullptr;      // optional
};

struct ImportResult {
    std::vector<std::shared_ptr<core::PointCloudChunk>> chunks;
    std::string format;        // "ASCII" oder "PLY"
    std::string description;   // erkannte Spalten, z. B. "X Y Z, Intensität, RGB"
    std::string error;         // leer = Erfolg
    bool        cancelled = false;
    bool        hasRgb = false;
    bool        hasIntensity = false;
    int64_t     pointCount = 0;
    int64_t     skippedLines = 0;   // Zeilen bzw. Punkte, die nicht gelesen werden konnten

    bool ok() const { return error.empty() && !cancelled; }
};

// Dateiendungen, die der Importer anbietet (klein geschrieben, mit Punkt).
bool isSupportedExtension(const std::string& lowerExtension);

// Erkennt PLY am Dateikopf, alles andere wird als ASCII gelesen.
ImportResult importFile(const std::filesystem::path& file, const ImportOptions& opt);
ImportResult importAscii(const std::filesystem::path& file, const ImportOptions& opt);
ImportResult importPly(const std::filesystem::path& file, const ImportOptions& opt);

}  // namespace pc::iotext
