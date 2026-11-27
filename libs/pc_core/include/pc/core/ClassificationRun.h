#pragma once
#include <pc_core_export.h>
#include <pc/core/Classification.h>
#include <pc/core/Octree.h>
#include <pc/core/PointCloudChunk.h>
#include <pc/core/ProgressSink.h>
#include <array>
#include <memory>
#include <string>
#include <vector>

// Klassifiziert die Punkte einer Octree-Datei und legt die Klassen als Zusatzdatei (<name>.pfo.pfc) neben ab. Kein Qt.
namespace pc::core {

// Ein Scan fuer die gemeinsame Klassifizierung.
struct ClassifyInput {
    OctreeFile* reader = nullptr;      // eigener Lesezugriff (OctreeFile::openReader), damit die Anzeige nicht blockiert
    OctreeFile* target = nullptr;      // die Datei, die der Datensatz haelt; sie uebernimmt die fertige Zusatzdatei
    std::array<double, 16> toWorld{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};   // 4x4 zeilenweise: Dateikoordinaten -> Projektkoordinaten
};

// Klassifiziert mehrere Scans GEMEINSAM: Der Boden entsteht aus allen Scans zusammen (in Projektkoordinaten, Z oben). Dann
// ist der tiefste Boden der des Erdgeschosses und Zwischendecken oder Boeden hoeherer Geschosse (Scans im Obergeschoss)
// zaehlen als Bauten statt als Boden. Jeder Scan erhaelt seine eigene Zusatzdatei; stats[i] gehoert zu inputs[i].
PC_CORE_EXPORT bool classifyOctrees(const std::vector<ClassifyInput>& inputs, const ClassifyParams& params, ProgressSink* progress,
                                    std::vector<ClassifyStats>* stats, std::string* error);

// Ein einzelner Scan (Boden nur aus diesem Scan).
// reader: eigener Lesezugriff auf dieselbe Datei (OctreeFile::openReader), damit die Anzeige waehrend der Berechnung nicht
// blockiert. target: die Datei, die der Datensatz haelt; sie uebernimmt die fertige Zusatzdatei.
// Die Punkte werden dreimal gelesen (Boden, Formmerkmale, Klassen). Bei Abbruch oder Fehler bleiben die alten Klassen erhalten.
PC_CORE_EXPORT bool classifyOctree(OctreeFile& reader, OctreeFile& target, const ClassifyParams& params, ProgressSink* progress,
                                   ClassifyStats* stats, std::string* error);

// Klassen der Zusatzdatei in Bloecke aufteilen, die readAllNodes aus derselben Datei erzeugt hat (gleiche Punktreihenfolge).
// out hat danach einen Eintrag je Block mit je Punkt einer Klasse. false, wenn die Datei keine Klassen hat.
PC_CORE_EXPORT bool distributeClasses(OctreeFile& file, const std::vector<std::shared_ptr<PointCloudChunk>>& chunks,
                                      std::vector<std::vector<uint8_t>>& out);

}  // namespace pc::core
