#pragma once
#include <pc/core/ClipBox.h>
#include <pc_core_export.h>
#include <pc/base/Types.h>
#include <pc/core/PointCloudChunk.h>
#include <pc/core/ProgressSink.h>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

// Octree mit Detailstufen (LOD) fuer grosse Punktwolken. Kein Qt.
//
// Aufbau: Jeder Knoten haelt eine duenne, gleichmaessige Stichprobe der Punkte seines Teilbaums
// (ein Punkt je Zelle eines Gitters ueber dem Knotenwuerfel). Die uebrigen Punkte wandern in die acht
// Kindknoten. Kein Punkt steht doppelt: Wer einen Knoten zeichnet, zeichnet auch alle seine Vorfahren,
// und jede weitere Stufe macht die Wolke dichter. Die Wurzel allein ist ein grober Ueberblick.
//
// Die Knoten liegen in einer Datei (<name>.pfo). Beim Oeffnen wird nur das Verzeichnis der Knoten gelesen;
// die Punkte eines Knotens werden bei Bedarf geladen und in einem gemeinsamen LRU-Cache gehalten.
namespace pc::core {

struct OctreeNodeInfo {
    int32_t  parent = -1;
    int32_t  children[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
    uint32_t level = 0;
    float    center[3] = {0, 0, 0};   // Mittelpunkt des Wuerfels, relativ zum Ursprung der Datei
    float    half = 0;                // halbe Kantenlaenge des Wuerfels
    float    spacing = 0;             // Punktabstand der Stichprobe dieses Knotens (Zellgroesse)
    uint32_t pointCount = 0;          // Punkte, die dieser Knoten selbst haelt
    uint64_t offset = 0;              // Lage des Datenblocks in der Datei
};

struct OctreeParams {
    uint32_t leafPoints = 30000;   // bis zu dieser Zahl bleibt ein Knoten ein Blatt
    int      gridSize = 64;        // Zellen je Achse fuer die Stichprobe eines inneren Knotens
    int      maxDepth = 24;        // Schutz gegen doppelte Punkte
};

class PC_CORE_EXPORT OctreeFile {
public:
    // Oeffnet eine .pfo-Datei. temporary: Die Datei wird beim Zerstoeren geloescht (Import-Zwischenspeicher).
    static std::shared_ptr<OctreeFile> open(const std::filesystem::path& file, std::string* error = nullptr,
                                            bool temporary = false);
    ~OctreeFile();
    OctreeFile(const OctreeFile&) = delete;
    OctreeFile& operator=(const OctreeFile&) = delete;

    const std::vector<OctreeNodeInfo>& nodes() const { return m_nodes; }
    const base::Vec3d& origin() const { return m_origin; }
    // Genaue Grenzen aller Punkte, relativ zum Ursprung.
    const std::array<double, 3>& boundsMin() const { return m_bmin; }
    const std::array<double, 3>& boundsMax() const { return m_bmax; }
    int64_t pointCount() const { return m_pointCount; }
    // Wertebereich der Intensitaet (nur sinnvoll, wenn hasIntensity()).
    float intensityMin() const { return m_imin; }
    float intensityMax() const { return m_imax; }
    bool hasRgb() const { return m_hasRgb; }
    bool hasIntensity() const { return m_hasIntensity; }
    std::filesystem::path path() const;
    bool isTemporary() const { return m_temporary; }
    // Standpunktindex, der allen Punkten beim Lesen gegeben wird (Datensatz aus einem anderen Projekt oder neu
    // nummerierte Standpunkte). Nur wirksam, wenn die Datei einen einzigen Standpunkt hat; sonst false.
    // Vor dem ersten Lesen aufrufen (der Knotenspeicher haelt gelesene Punkte).
    bool setUniformStation(uint32_t station) { if (m_perPointStation) return false; m_uniformStation = station; return true; }
    bool hasPerPointStation() const { return m_perPointStation; }
    // Zweiter Lesezugriff auf dieselbe Datei (eigener Dateizugriff und eigene Sperre, gleicher Standpunktindex): Ein
    // Hintergrund-Thread, der alle Knoten liest, blockiert so die Anzeige nicht. nullptr bei Fehler.
    std::shared_ptr<OctreeFile> openReader(std::string* error = nullptr) const;

    // Klassen der Punkte (Boden, Bauten, Vegetation ...): eine Zusatzdatei <name>.pfo.pfc mit einem Byte je Punkt in
    // Knotenreihenfolge. Sie liegt neben der Octree-Datei, wird beim Oeffnen erkannt und folgt der Datei beim Speichern.
    std::filesystem::path classPath() const;
    bool hasClasses() const;
    // Klassen der Punkte eines Knotens (gleiche Reihenfolge wie readNode); leer, wenn es keine Klassen gibt.
    std::vector<uint8_t> readClasses(uint32_t nodeId) const;
    // Uebernimmt eine fertig geschriebene Klassendatei (tmpFile, gleicher Datentraeger) als Zusatzdatei dieser Octree-Datei.
    bool replaceClasses(const std::filesystem::path& tmpFile, std::string* error = nullptr);
    // Loescht die Klassen.
    void discardClasses();
    // Schliesst den eigenen Zugriff auf die Zusatzdatei (ein zweiter Leser muss ihn vor replaceClasses eines anderen Objekts
    // freigeben, sonst kann Windows die Datei nicht ersetzen). Spaeteres Lesen oeffnet sie nicht von selbst wieder.
    void releaseClasses();
    // Punkte im Papierkorb (Klassenbyte mit Bit 7, aber nicht 0xFF) und endgueltig geloeschte (0xFF); wird beim ersten Aufruf
    // aus der Zusatzdatei gezaehlt und bis zur naechsten Aenderung gemerkt.
    void classByteCounts(uint64_t& trashed, uint64_t& purged) const;
    // Beginn einer Klassendatei (Kopf) fuer pointCount Punkte; danach folgen die Klassen aller Knoten in Reihenfolge.
    static bool writeClassHeader(std::ostream& out, uint64_t pointCount);

    // Laedt die Punkte eines Knotens (aus dem Cache oder von der Platte). nullptr bei Lesefehler.
    // Der Chunk hat den Ursprung der Datei und gehoert dem Cache und dem Aufrufer gemeinsam.
    // cache = false: das Ergebnis kommt nicht in den globalen Knoten-Zwischenspeicher (z. B. beim Vorladen aller Knoten).
    std::shared_ptr<const PointCloudChunk> readNode(uint32_t nodeId, bool cache = true);

    // Die Datei wurde verschoben oder kopiert: ab jetzt von newPath lesen. temporary wird danach false.
    bool relocate(const std::filesystem::path& newPath, std::string* error = nullptr);

    // Legt die Datei am Zielort ab und liest ab dann von dort (Projekt speichern). Eine temporaere Datei wird
    // verschoben (und danach nicht mehr automatisch geloescht), eine andere kopiert; das Original bleibt dann stehen.
    // Liegt die Datei schon dort, passiert nichts. Waehrend des Kopierens bleibt die Datei lesbar.
    bool storeAt(const std::filesystem::path& target, std::string* error = nullptr);

    // Gemeinsamer Cache aller Octrees (Bytes). Standard 512 MB.
    static void setCacheBudget(size_t bytes);
    static size_t cacheBudget();

private:
    OctreeFile() = default;
    bool load(const std::filesystem::path& file, std::string* error);

    std::vector<OctreeNodeInfo> m_nodes;
    base::Vec3d m_origin = base::Vec3d::Zero();
    std::array<double, 3> m_bmin{}, m_bmax{};
    int64_t m_pointCount = 0;
    bool    m_hasRgb = false, m_hasIntensity = false, m_perPointStation = false;
    uint32_t m_uniformStation = 0;
    float   m_imin = 0, m_imax = 1;
    bool    m_temporary = false;
    uint64_t m_uid = 0;

    bool openClasses();                 // Zusatzdatei suchen und pruefen (setzt m_clsOffsets)
    mutable std::mutex    m_clsMutex;   // schuetzt die Klassendatei
    mutable std::ifstream m_cls;
    mutable bool          m_cntValid = false;
    mutable uint64_t      m_cntTrash = 0, m_cntPurged = 0;
    std::vector<uint64_t> m_clsOffsets; // je Knoten Beginn in der Zusatzdatei (nach dem Kopf); leer = keine Klassen
    mutable std::mutex    m_mutex;      // schuetzt Pfad und Dateizugriff
    std::filesystem::path m_path;
    std::ifstream         m_in;
};

// Baut aus Chunks (gleicher Ursprung, sonst werden sie auf den des ersten umgerechnet) eine .pfo-Datei. Tragen die Chunks
// Klassen (PointCloudChunk::classId), entsteht daneben die Klassen-Zusatzdatei <name>.pfo.pfc.
// Die Chunks werden dabei geleert, um Speicher freizugeben (der Aufrufer behaelt sonst jeden Punkt doppelt).
// Bei Abbruch oder Fehler wird die Datei geloescht und false geliefert.
PC_CORE_EXPORT bool buildOctree(std::vector<std::shared_ptr<PointCloudChunk>>& chunks,
                                const std::filesystem::path& outFile, const OctreeParams& params,
                                ProgressSink* progress, std::string* error);

// ---- Auswahl der sichtbaren Knoten ----------------------------------------------------------------

struct OctreeSource {
    OctreeFile* file = nullptr;
    // 4x4, zeilenweise (r*4+c): bildet Punkte der Datei (float, relativ zum Dateiursprung) in den Clip-Raum ab
    // (Projektion * Ansicht * Datensatz-Transformation, in double gerechnet).
    std::array<double, 16> toClip{};
    // 4x4, zeilenweise: Punkte der Datei -> Szenenkoordinaten (Dateiursprung, Datensatz-Transformation, Bezugspunkt).
    // Nur noetig fuer die Begrenzung durch einen Quader (SelectionParams::clip).
    std::array<double, 16> toScene{};
};

struct SelectedNode {
    uint32_t source = 0;   // Index in der Liste der Quellen
    uint32_t node = 0;
};

struct SelectionParams {
    double focalPx = 1000;         // Brennweite in Pixeln: Bildhoehe / (2 * tan(halber Sichtwinkel))
    double minSpacingPx = 1.5;     // so dicht (Pixel zwischen Nachbarpunkten) soll die Anzeige mindestens werden
    size_t pointBudget = 8'000'000;
    size_t alreadyUsed = 0;        // Punkte, die schon aus anderer Quelle in der Szene sind
    // Begrenzung auf einen achsenparallelen Quader in Szenenkoordinaten (xmin,xmax,ymin,ymax,zmin,zmax): Knoten, die
    // ihn nicht beruehren, werden nicht ausgewaehlt (Voraussetzung: OctreeSource::toScene ist gesetzt).
    bool clip = false;
    std::vector<ClipRegion> clipRegions;   // Szenenkoordinaten; geladen wird, was mindestens einen Quader beruehrt
};

// Waehlt Knoten nach Bildschirmgroesse: grob zuerst, nur sichtbare, bis das Punktbudget erreicht ist.
// Vorfahren stehen immer vor ihren Kindern in der Liste.
PC_CORE_EXPORT std::vector<SelectedNode> selectNodes(const std::vector<OctreeSource>& sources,
                                                     const SelectionParams& params);

// Typischer Abstand der gezeichneten Punkte auf dem Bildschirm (Pixel) fuer eine Auswahl: gewichteter Median der
// Pixelabstaende der gewaehlten Knoten (Gewicht = Punktzahl). 0, wenn die Auswahl leer ist.
PC_CORE_EXPORT double estimateSpacingPx(const std::vector<OctreeSource>& sources,
                                        const std::vector<SelectedNode>& selected, double focalPx);

// Typische Tiefe (w, Szeneneinheiten vor der Kamera) der sichtbaren Knoten einer Auswahl: punktgewichtetes Quantil q (0..1) der
// kleinsten Tiefe je Knoten. 0, wenn kein Knoten sichtbar ist. Grundlage der Punktgroesse "Datenabstand und Zoom".
PC_CORE_EXPORT double estimateSelectionDepth(const std::vector<OctreeSource>& sources, const std::vector<SelectedNode>& selected,
                                             double q);

}  // namespace pc::core
