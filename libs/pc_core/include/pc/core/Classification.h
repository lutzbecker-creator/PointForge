#pragma once
#include <pc_core_export.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Klassifizierung von Punktwolken in Boden, Bauten, Vegetation und "Ueberirdisch". Kein Qt, kein Eigen.
//
// Klassennummern wie im LAS-Standard (ASPRS): 0 = nicht klassifiziert, 2 = Boden, 5 = Vegetation, 6 = Bauten.
// "Ueberirdisch" (nicht Boden, aber weder sicher Vegetation noch Bauten) hat die frei waehlbare Nummer 64.
//
// Verfahren (drei Durchlaeufe ueber die Punkte, damit auch Wolken mit Milliarden Punkten blockweise gelesen werden koennen):
//  1. Boden: Rasterkarte der tiefsten Punkte (Zellgroesse groundCell); daraus ein Gelaendemodell mit dem "progressiven
//     morphologischen Filter" (Oeffnen mit wachsendem Fenster, Hoehenschwelle nach Neigung). Ein Punkt ist Boden, wenn er
//     hoechstens groundTol (plus Neigungsanteil innerhalb der Zelle) ueber dem Gelaendemodell liegt.
//  2. Alle Punkte ueber dem Boden gehen in ein Voxelraster (Kantenlaenge voxel); je Voxel werden Anzahl, Summen und
//     Kovarianz gesammelt. Daraus folgt die lokale Form: flaechig (Wand, Dach) = Bauten, volumig/streuend = Vegetation,
//     sonst (Linien, Maste, einzelne Gegenstaende, zu wenige Punkte) = Ueberirdisch. Ein Glaettungsschritt gleicht
//     Ausreisser mit der Nachbarschaft ab; gruene Farbe bestaerkt Vegetation.
//  3. Jeder Punkt erhaelt die Klasse seiner Bodenzelle bzw. seines Voxels.
// Annahme: Die Z-Achse der Punkte ist oben (Scanner nivelliert; bei Bedarf zuerst das Koordinatensystem ausrichten).
namespace pc::core {

enum class PointClass : uint8_t {
    Unclassified = 0,
    Ground       = 2,
    Vegetation   = 5,
    Building     = 6,
    Elevated     = 64
};

// Anzeigename (UTF-8) und Farbe einer Klasse. Unbekannte Nummern: "Klasse n" und Grau.
PC_CORE_EXPORT std::string classNameUtf8(uint8_t id);
PC_CORE_EXPORT std::array<uint8_t, 3> classColor(uint8_t id);
// Das Klassenbyte eines Punktes: Bit 7 (0x80) = im Papierkorb (Klasse bleibt in den unteren 7 Bit erhalten, damit
// "Wiederherstellen" sie zurueckgibt); 0xFF = endgueltig geloescht (die Klasse 127 wird nicht vergeben).
constexpr uint8_t kTrashFlag = 0x80;
constexpr uint8_t kPurgedByte = 0xFF;
inline bool isTrashed(uint8_t b) { return (b & kTrashFlag) != 0 && b != kPurgedByte; }   // im Papierkorb, wiederherstellbar
inline bool isPurged(uint8_t b) { return b == kPurgedByte; }
inline bool isRemoved(uint8_t b) { return (b & kTrashFlag) != 0; }                       // Papierkorb oder endgueltig: nicht anzeigen
inline uint8_t classOfByte(uint8_t b) { return static_cast<uint8_t>(b & 0x7F); }
// Bitnummer einer Klasse fuer Ein-/Ausblend-Masken: 0 nicht klassifiziert, 1 Boden, 2 Vegetation, 3 Bauten, 4 Ueberirdisch,
// 5 sonstige, 6 Papierkorb/geloescht (immer ausgeblendet).
inline unsigned classBit(uint8_t id)
{
    if (id & kTrashFlag)
        return 6;
    switch (id) {
    case 0:  return 0;
    case 2:  return 1;
    case 5:  return 2;
    case 6:  return 3;
    case 64: return 4;
    default: return 5;
    }
}
constexpr unsigned kTrashBit = 6;
// Klasse zu einer Bitnummer (Umkehrung von classBit; 5 = "sonstige" hat keine feste Klasse).
inline uint8_t classIdOfBit(unsigned bit)
{
    static const uint8_t ids[6] = {0, 2, 5, 6, 64, 255};
    return ids[bit < 6 ? bit : 5];     // Bit 6 (Papierkorb) hat keine Klasse
}
// Endung der Einstellungsschluessel einer Klasse: "view/showClass<Endung>" (anzeigen) und "view/classColor<Endung>" (Farbe).
inline const char* classKeySuffix(uint8_t id)
{
    switch (id) {
    case 2:  return "Ground";
    case 5:  return "Vegetation";
    case 6:  return "Building";
    case 64: return "Elevated";
    default: return "None";
    }
}
// Die in der Oberflaeche angebotenen Klassen in Anzeigereihenfolge.
PC_CORE_EXPORT const std::vector<uint8_t>& standardClasses();

struct ClassifyParams {
    double voxel       = 0.5;    // m, Kantenlaenge der Voxel fuer die Formmerkmale (Bauten/Vegetation)
    double groundCell  = 0.5;    // m, Rasterweite der Bodenkarte
    double maxBuilding = 40.0;   // m, groesste Ausdehnung eines Gebaeudes; groesstes Fenster des Bodenfilters
    double maxSlopeDeg = 30.0;   // groesste Gelaendeneigung, die noch als Boden gilt
    double groundTol   = 0.25;   // m, Hoehe ueber dem Gelaendemodell, bis zu der ein Punkt Boden ist
    bool   separate    = true;   // false: alles ueber dem Boden ist "Ueberirdisch" (kein Bauten/Vegetation-Schritt)
    size_t maxVoxels   = 30'000'000;   // Schutz vor zu wenig Speicher bei sehr feinem Voxelraster
    size_t maxGridCells = 60'000'000;  // Schutz bei sehr grossem Gebiet oder sehr feiner Bodenkarte
};

struct ClassifyStats {
    std::array<uint64_t, 256> counts{};
    uint64_t total = 0;
};

class PC_CORE_EXPORT Classifier {
public:
    explicit Classifier(const ClassifyParams& params);
    ~Classifier();
    Classifier(const Classifier&) = delete;
    Classifier& operator=(const Classifier&) = delete;

    // Die Punkte eines Blocks: xyz (3 float je Punkt) relativ zu origin (double[3]); rgb optional (3 Byte je Punkt) oder nullptr.
    // Jeder Durchlauf muss alle Punkte in beliebiger, aber fester Reihenfolge liefern.

    // Durchlauf 1: Bodenkarte sammeln, danach finishGround().
    void addForGround(const double* origin, const float* xyz, size_t n);
    bool finishGround(std::string* error);

    // Durchlauf 2 (nur wenn params.separate): Voxelmerkmale der Punkte ueber dem Boden, danach finishFeatures().
    void addForFeatures(const double* origin, const float* xyz, const uint8_t* rgb, size_t n);
    bool finishFeatures(std::string* error);

    // Durchlauf 3: Klassen der Punkte (out wird auf n Eintraege gesetzt). stats (optional) zaehlt mit.
    void label(const double* origin, const float* xyz, size_t n, std::vector<uint8_t>& out, ClassifyStats* stats = nullptr) const;

    // Hoehe des Gelaendemodells an einer Stelle (NaN ausserhalb der Karte); fuer Tests.
    double groundHeightAt(double x, double y) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

}  // namespace pc::core
