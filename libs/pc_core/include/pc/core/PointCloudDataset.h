#pragma once
#include <pc/core/Octree.h>
#include <pc/core/PointCloudChunk.h>
#include <QString>
#include <memory>
#include <vector>

namespace pc::core {

// Ein importierter Datensatz (z. B. eine Datei oder ein Scan darin).
struct PointCloudDataset {
    QString datasetId;            // "D0001", wird vom DataManager vergeben
    QString displayName;          // Name im Projektbrowser, leer = Dateiname
    QString sourceFile;
    QString sourceFormat;         // "E57", "LAS", ...
    qint64  pointCount = 0;
    bool    visible = true;       // im Projektbrowser aus- und einblendbar
    // Kleine Datensaetze liegen komplett im Speicher (chunks). Grosse liegen als Octree auf der Platte (octree),
    // chunks ist dann leer; die Anzeige laedt nur, was die Kamera braucht.
    std::vector<std::shared_ptr<PointCloudChunk>> chunks;
    std::shared_ptr<OctreeFile> octree;
    // true: chunks sind eine Kopie der Octree-Daten im Arbeitsspeicher (schnelle Anzeige ohne Nachladen). Gespeichert wird
    // dann trotzdem nur der Octree; so bleibt das Projekt auf schwaecheren Rechnern nutzbar.
    bool resident = false;

    // Octree fuer die dynamische Nachladung; leer, wenn der Datensatz im Speicher liegt.
    const std::shared_ptr<OctreeFile>& lodOctree() const { static const std::shared_ptr<OctreeFile> none; return resident ? none : octree; }
};

}  // namespace pc::core
