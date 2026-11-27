#pragma once
#include <pc/base/Types.h>
#include <pc/core/Octree.h>
#include <pc/core/PointCloudChunk.h>
#include <pc/core/ProgressSink.h>
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <memory>
#include <vector>

namespace pc::core {

// Ein Scan, den ein Importer liefert. Eine Datei kann mehrere Scans enthalten (z. B. E57).
// Jeder Scan wird ein Datensatz und ein Scannerstandpunkt.
struct ImportedScan {
    QString     name;                  // Anzeigename; leer = Dateiname
    QString     sourceId;              // Original-ID oder GUID aus der Datei, kann leer sein
    std::vector<std::shared_ptr<PointCloudChunk>> chunks;   // Importer liefern Chunks; das Plugin "import" macht daraus bei grossen Scans einen Octree
    std::shared_ptr<OctreeFile> octree;                     // gesetzt vom Plugin "import", dann ist chunks leer
    qint64      pointCount = 0;
    bool        hasPose = false;       // Scan liegt im eigenen System, pose bringt ihn ins Dateisystem
    base::Matrix4d pose = base::Matrix4d::Identity();
    bool        hasPosition = false;   // Scannerstandpunkt bekannt
    base::Vec3d position = base::Vec3d::Zero();
    QByteArray  panorama;              // optional: 360-Grad-Bild (JPEG/PNG), equirektangular
    QString     panoramaFormat;        // "jpg" oder "png"
};

struct ImportOutcome {
    QString     format;                // "ASCII", "PLY", "E57"
    QString     description;           // z. B. erkannte Spalten, fuer die Statuszeile
    std::vector<ImportedScan> scans;
    qint64      skipped = 0;           // nicht lesbare Zeilen oder Punkte
    bool        cancelled = false;
    QString     error;                 // leer = Erfolg
    QStringList notes;                 // Hinweise zur Datei (z. B. Bilder); der Import zeigt sie nach dem Import in einem Fenster an

    bool ok() const { return error.isEmpty() && !cancelled && !scans.empty(); }
};

// Schnittstelle fuer Importer-Plugins. Ein Plugin registriert sie ueber
// ExtensionRegistry::add<IImportProvider>(...). Den Dateidialog und das Anlegen von Datensaetzen,
// Standpunkten und Transformationen uebernimmt das Plugin "import".
class IImportProvider {
public:
    virtual ~IImportProvider() = default;
    virtual QString     formatName() const = 0;          // "E57"
    virtual QStringList extensions() const = 0;          // {"e57"}, klein, ohne Punkt

    // Wird in einem Hintergrundthread aufgerufen. Darf nicht auf den ApplicationContext zugreifen.
    // firstStationIdx: Index, den der erste Scan als Standpunkt bekommt (Scan k bekommt firstStationIdx + k);
    // wird in jedem Punkt als stationIdx eingetragen.
    virtual ImportOutcome read(const QString& path, uint32_t firstStationIdx, ProgressSink& progress) const = 0;
};

}  // namespace pc::core
