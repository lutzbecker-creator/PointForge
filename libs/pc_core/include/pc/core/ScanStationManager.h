#pragma once
#include <pc_core_export.h>
#include <pc/core/ScanStation.h>
#include <QObject>
#include <vector>

namespace pc::core {

class PC_CORE_EXPORT ScanStationManager : public QObject {
    Q_OBJECT
public:
    explicit ScanStationManager(QObject* parent = nullptr) : QObject(parent) {}

    // Legt einen Standpunkt an und vergibt die interne ID ("S0001", "S0002", ...).
    // Eine mitgelieferte sourceId wird zusaetzlich gespeichert, die interne ID bleibt eigenstaendig.
    QString createStation(const QString& sourceId = {},
                          const QString& sourceName = {},
                          const QString& sourceFile = {});

    bool assignScan(const QString& stationId, const QString& scanId);
    bool setColor(const QString& stationId, base::Rgb8 color);
    bool setVisible(const QString& stationId, bool visible);
    // Bittet um die Anzeige des 360-Grad-Bildes des Standpunkts (der Viewer oeffnet das Fenster).
    void requestPanorama(const QString& stationId) { emit panoramaRequested(stationId); }
    bool setPanorama(const QString& stationId, const QByteArray& data, const QString& format);
    // Verbesserte Fassung des Kamerabilds ablegen (zeigt sie danach an), loeschen oder die angezeigte Fassung waehlen (0/1).
    bool setEnhancedPanorama(const QString& stationId, const QByteArray& data, const QString& format, const QString& info);
    bool clearEnhancedPanorama(const QString& stationId);
    // Zwischenspeicher der Intensitaets-/Entfernungsbilder (wird mit dem Projekt gespeichert). Loest changed() nicht aus.
    bool setPanoCache(const QString& stationId, int w, int h, const QString& sig, const QByteArray& intensity, const QByteArray& depth);
    void clearPanoCaches();
    bool setPanoramaShown(const QString& stationId, int which);
    // Bittet um die Schaerfung des Kamerabilds des Standpunkts (der Viewer rechnet und legt das Ergebnis ab).
    void requestEnhance(const QString& stationId) { emit enhanceRequested(stationId); }
    // Scan (Datensatz) wurde geloescht: aus seinem Standpunkt austragen. Bleibt der Standpunkt ohne Scan, wird er
    // ausgeblendet; er bleibt in der Liste, damit die Standpunktnummern (stationIdx) der uebrigen Punkte stimmen.
    void removeScan(const QString& scanId);
    bool setPosition(const QString& stationId, const base::Vec3d& position);   // setzt auch hasPosition

    const ScanStation* station(const QString& stationId) const;
    // Standpunkt, zu dem der Scan (Datensatz) gehoert; nullptr, wenn keiner zugeordnet ist.
    const ScanStation* stationOfScan(const QString& scanId) const;
    int indexOf(const QString& stationId) const;       // -1, wenn unbekannt
    const std::vector<ScanStation>& stations() const { return m_stations; }

    // Fuer Projekt laden/Neues Projekt: ersetzt den Bestand komplett (Zaehler bleibt erhalten).
    void restore(std::vector<ScanStation> stations, int counter);
    void clear() { m_stations.clear(); m_counter = 0; emit changed(); }
    int  counter() const { return m_counter; }

    // Farbtabelle in Stationsreihenfolge, passend zum stationIdx der Chunks.
    std::vector<base::Rgb8> colors() const;

signals:
    // Standpunkte angelegt, geaendert (Farbe, Lage, Sichtbarkeit, Zuordnung) oder ersetzt.
    void changed();
    void panoramaRequested(const QString& stationId);
    void enhanceRequested(const QString& stationId);

public:
    void setUndoStack(class UndoStack* u) { m_undo = u; }

private:
    class UndoStack* m_undo = nullptr;
    std::vector<ScanStation> m_stations;
    int m_counter = 0;
};

}  // namespace pc::core
