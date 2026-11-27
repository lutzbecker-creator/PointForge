#pragma once
#include <pc_core_export.h>
#include <pc/core/PointCloudDataset.h>
#include <QObject>
#include <vector>

namespace pc::core {

class PC_CORE_EXPORT DataManager : public QObject {
    Q_OBJECT
public:
    explicit DataManager(QObject* parent = nullptr) : QObject(parent) {}

    // Vergibt "D0001", "D0002", ... und gibt die ID zurueck.
    QString addDataset(PointCloudDataset ds);
    // ID, die der naechste addDataset-Aufruf vergibt (um vorher Transformationen zu setzen).
    QString nextId() const;
    bool removeDataset(const QString& id);
    // Blendet einen Datensatz in der Ansicht aus oder ein (meldet datasetVisibilityChanged).
    bool setVisible(const QString& id, bool visible);
    // Setzt den Anzeigenamen (der Projektbrowser benennt Scans ueber den Projektbaum um; ApplicationContext haelt beide gleich).
    // Meldet datasetRenamed, wenn sich der Name aendert. Kein eigener Rueckgaengig-Schritt.
    bool setDisplayName(const QString& id, const QString& name);
    const PointCloudDataset* dataset(const QString& id) const;
    const std::vector<PointCloudDataset>& datasets() const { return m_datasets; }

    // Haelt die Punkte eines Octree-Datensatzes im Speicher (chunks = Kopie) oder gibt sie wieder frei (chunks leer).
    bool setResident(const QString& id, std::vector<std::shared_ptr<PointCloudChunk>> chunks);
    // Ersetzt die Speicherdaten eines Datensatzes durch einen Octree (Konvertierung); chunks werden freigegeben.
    bool setOctree(const QString& id, std::shared_ptr<OctreeFile> octree);

    // Ersetzt die Punkte eines Datensatzes (Originaldaten neu laden): chunks (Speicher) oder octree (Platte), Punktzahl.
    // Die Klassen und Papierkorb-Markierungen des alten Octrees werden verworfen. Meldet datasetResidencyChanged und
    // datasetClassesChanged (Szene neu, Projekt geaendert). Transformation, Standpunkt und Name bleiben.
    bool replacePoints(const QString& id, std::vector<std::shared_ptr<PointCloudChunk>> chunks, std::shared_ptr<OctreeFile> octree,
                       qint64 pointCount);

    // Fuer Projekt laden/Neues Projekt: ersetzt den Bestand komplett und meldet einmal datasetsReset.
    void restore(std::vector<PointCloudDataset> datasets, int counter);
    void clear();
    int  counter() const { return m_counter; }

signals:
    // Viewer und andere Module reagieren darauf, ohne die Importer zu kennen.
    void datasetAdded(const QString& id);
    void datasetRemoved(const QString& id);
    void datasetVisibilityChanged(const QString& id);
    void datasetRenamed(const QString& id);            // Anzeigename geaendert: Fenster mit Scan-Namen aktualisieren
    void datasetResidencyChanged(const QString& id);   // Speicher <-> Octree gewechselt: Szene neu aufbauen
    void residencyProgress(int percent);               // Vorladen in den Arbeitsspeicher im Hintergrund: 0..100, -1 = fertig/abgebrochen
    void datasetClassesChanged(const QString& id);     // Klassen (Boden, Bauten ...) eines Datensatzes neu berechnet oder geloescht
    void datasetsReset();     // Bestand wurde ersetzt (Projekt geladen, neues Projekt)

public:
    void setUndoStack(class UndoStack* u) { m_undo = u; }

private:
    class UndoStack* m_undo = nullptr;
    std::vector<PointCloudDataset> m_datasets;
    int m_counter = 0;
};

}  // namespace pc::core
