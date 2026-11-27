#pragma once
#include <pc_core_export.h>
#include <pc/core/PointEdit.h>
#include <QByteArray>
#include <QDateTime>
#include <QObject>
#include <QString>
#include <vector>

namespace pc::core {

// Ein Teil eines Loeschvorgangs: die Punkte, die in einem Scan in den Papierkorb gelegt wurden.
struct TrashScanPart {
    QString scanId;
    quint64 count = 0;                      // Zahl der Punkte, die dabei in den Papierkorb kamen
    std::vector<SelVolume> volumes;         // das Auswahlvolumen in Dateikoordinaten des Scans (bleibt gueltig, auch wenn der Scan verschoben wird)
};

// Ein Loeschvorgang (eine Aktion "Auswahl loeschen"): ein Knoten im Papierkorb, darunter die betroffenen Scans.
struct TrashDeletion {
    QString id;                             // "del1", "del2", ...
    QString name;                           // "Löschvorgang 1"
    QDateTime time;
    std::vector<TrashScanPart> parts;
};

// Protokoll der Loeschvorgaenge. Die Punkte selbst tragen nur die Papierkorb-Markierung (siehe Classification.h); dieses
// Protokoll merkt sich, welche Auswahl sie in den Papierkorb gebracht hat, damit der Papierkorb je Vorgang gezeigt und
// wiederhergestellt werden kann. Wird mit dem Projekt gespeichert.
class PC_CORE_EXPORT TrashLog : public QObject {
    Q_OBJECT
public:
    explicit TrashLog(QObject* parent = nullptr) : QObject(parent) {}

    const std::vector<TrashDeletion>& deletions() const { return m_deletions; }
    const TrashDeletion* find(const QString& id) const;
    int counter() const { return m_counter; }

    // Neuer Vorgang; Rueckgabe: seine Id. Ohne Teile (nichts geloescht) wird nichts angelegt (leere Id).
    QString add(std::vector<TrashScanPart> parts, const QDateTime& time = QDateTime::currentDateTime());
    void removePart(const QString& deletionId, const QString& scanId);   // Teil wiederhergestellt; der Vorgang verschwindet, wenn er leer ist
    void removeDeletion(const QString& id);
    void removeScan(const QString& scanId);                              // Scan geloescht oder Papierkorb des Scans geleert
    void clear();

    quint64 loggedCount(const QString& scanId) const;                    // Summe der Punkte des Scans in allen Vorgaengen
    // Volumina frueherer Vorgaenge im selben Scan: Ein Punkt gehoert zum ERSTEN Vorgang, dessen Volumen ihn enthaelt
    // (spaetere Vorgaenge haben ihn schon im Papierkorb vorgefunden).
    std::vector<SelVolume> earlierVolumes(const QString& deletionId, const QString& scanId) const;

    QByteArray toJson() const;
    void fromJson(const QByteArray& json);                               // leer/ungueltig = leeres Protokoll

signals:
    void changed();

private:
    std::vector<TrashDeletion> m_deletions;
    int m_counter = 0;
};

}  // namespace pc::core
