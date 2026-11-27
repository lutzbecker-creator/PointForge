#pragma once
#include <pc_core_export.h>
#include <pc/core/Classification.h>
#include <pc/core/ClassificationRun.h>
#include <pc/core/ClipBox.h>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

// Bearbeitung von Punkten ueber ein Auswahlvolumen: in den Papierkorb legen, wiederherstellen, endgueltig loeschen,
// Klasse aendern. Die Markierungen liegen im Klassenbyte der Zusatzdatei (siehe Classification.h: kTrashFlag, kPurgedByte).
// Kein Qt.
namespace pc::core {

// Ein konvexes Auswahlvolumen aus Ebenen: ein Punkt p liegt darin, wenn fuer jede Ebene a*x + b*y + c*z + d >= 0 gilt.
// Koordinaten sind Projektkoordinaten (Welt). Ein Fenster in der Ansicht ergibt vier Seitenebenen (plus Sichtrichtung),
// ein Quader sechs.
struct SelVolume {
    std::vector<std::array<double, 4>> planes;
    bool contains(double x, double y, double z) const
    {
        for (const auto& p : planes)
            if (p[0] * x + p[1] * y + p[2] * z + p[3] < 0.0)
                return false;
        return !planes.empty();
    }
};

// Wirkt ein Quader (wie der Begrenzungsquader der Ansicht, ggf. um Z gedreht) als Auswahlvolumen.
PC_CORE_EXPORT SelVolume volumeFromBox(const ClipRegion& r);
// Verschiebt ein Volumen (Szene -> Welt): neuer Punkt = alter Punkt + offset. Die Ebenen des Eingangs gelten fuer q = p - offset.
PC_CORE_EXPORT SelVolume shiftedVolume(const SelVolume& v, const std::array<double, 3>& offset);
// Rechnet ein Volumen aus Projektkoordinaten in die Dateikoordinaten eines Scans um (toWorld: 4x4 zeilenweise, Datei -> Projekt,
// wie ClassifyInput::toWorld). Die Ebenen bleiben exakt gleich, auch wenn der Scan spaeter verschoben oder gedreht wird.
inline SelVolume volumeToLocal(const SelVolume& v, const std::array<double, 16>& m)
{
    SelVolume out;
    out.planes.reserve(v.planes.size());
    for (const auto& p : v.planes)
        out.planes.push_back({p[0] * m[0] + p[1] * m[4] + p[2] * m[8],
                              p[0] * m[1] + p[1] * m[5] + p[2] * m[9],
                              p[0] * m[2] + p[1] * m[6] + p[2] * m[10],
                              p[0] * m[3] + p[1] * m[7] + p[2] * m[11] + p[3]});
    return out;
}
inline bool inAnyVolume(const std::vector<SelVolume>& vols, double x, double y, double z)
{
    for (const auto& v : vols)
        if (v.contains(x, y, z))
            return true;
    return false;
}

enum class EditOp {
    Trash,        // gewaehlte Punkte in den Papierkorb
    Restore,      // gewaehlte Punkte aus dem Papierkorb holen (ohne Volumen: alle Papierkorb-Punkte)
    Purge,        // Papierkorb-Punkte endgueltig loeschen (ohne Volumen: alle Papierkorb-Punkte)
    SetClass,     // Klasse der gewaehlten Punkte aendern (Papierkorb-Punkte bleiben unberuehrt)
    ClearClasses  // Klassen aller (nicht entfernten) Punkte auf "nicht klassifiziert" setzen; Papierkorb-Markierungen bleiben
};

struct EditParams {
    EditOp op = EditOp::Trash;
    std::vector<SelVolume> volumes;    // Welt; bei Trash/SetClass Pflicht; bei Restore/Purge leer = alle Papierkorb-Punkte
    std::vector<SelVolume> exclude;    // Punkte in einem dieser Volumina bleiben unberuehrt (z. B. fruehere Loeschvorgaenge)
    bool volumesAreLocal = false;      // volumes/exclude gelten in Dateikoordinaten des Scans (toWorld wird dann ignoriert)
    uint8_t classId = 0;               // fuer SetClass
};

struct EditStats {
    uint64_t changed = 0;              // Punkte, deren Byte sich geaendert hat
    uint64_t selected = 0;             // Punkte im Volumen (Trash/SetClass: auch schon bearbeitete)
};

// Wendet die Bearbeitung auf mehrere Scans an. Nutzt ClassifyInput (reader, target, toWorld). Jeder Scan, bei dem sich etwas
// aendert, bekommt eine neue Zusatzdatei (target->replaceClasses); stats[i] gehoert zu inputs[i]. Knoten, die das Volumen
// sicher nicht beruehren, werden nicht gelesen.
PC_CORE_EXPORT bool editOctrees(const std::vector<ClassifyInput>& inputs, const EditParams& params, ProgressSink* progress,
                                std::vector<EditStats>* stats, std::string* error);

// Papierkorb leeren, wirklich: baut aus den Punkten von reader, die nicht im Papierkorb liegen, eine neue Octree-Datei outFile
// (mit Klassen-Zusatzdatei, falls es Klassen gab) und oeffnet sie (temporary: wird beim Zerstoeren geloescht, bis das Projekt
// gespeichert ist). removed = Zahl der verworfenen Punkte. nullptr + Fehlertext, wenn nichts uebrig bleibt oder ein Fehler auftritt.
// Der Speicherbedarf entspricht dem eines Imports (alle uebrigen Punkte stehen gleichzeitig im Speicher).
PC_CORE_EXPORT std::shared_ptr<OctreeFile> compactOctree(OctreeFile& reader, const std::filesystem::path& outFile,
                                                         const OctreeParams& params, ProgressSink* progress, uint64_t* removed,
                                                         std::string* error);

// Fehlende Punkte wieder ergaenzen: baut aus allen Punkten von reader (mit Klassen, auch Papierkorb-Markierungen) plus den
// Punkten aus original, die in reader nicht (mehr) vorkommen, eine neue Octree-Datei outFile. Die ergaenzten Punkte sind
// "nicht klassifiziert"; alle vorhandenen behalten ihre Klasse. Punkte gelten als gleich, wenn ihre Koordinaten auf 0,1 mm
// uebereinstimmen (gleiche Quelle, gleicher Ursprung). added = Zahl der ergaenzten Punkte; ist sie 0, wird nichts gebaut
// (Rueckgabe nullptr, leerer Fehlertext). Speicherbedarf wie ein Import.
PC_CORE_EXPORT std::shared_ptr<OctreeFile> mergeMissingPoints(OctreeFile& reader,
                                                              const std::vector<std::shared_ptr<PointCloudChunk>>& original,
                                                              const std::filesystem::path& outFile, const OctreeParams& params,
                                                              ProgressSink* progress, uint64_t* added, std::string* error);

}  // namespace pc::core
