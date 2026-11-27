#pragma once
#include <pc_core_export.h>
#include <QByteArray>
#include <QObject>
#include <QString>
#include <vector>

namespace pc::core {

// Vorlage eines Zielzeichens (Papiertarget): Bilddatei plus Angaben, wo im Bild was liegt und wie gross es in
// Wirklichkeit ist. Die Erkennung in den Scans (spaeter) sucht nach diesem Muster.
// Alle Bildkoordinaten sind Pixel des gespeicherten Bildes (Ursprung oben links).
struct TargetTemplate {
    QString id;                   // "T0001"
    QString name;
    QByteArray image;             // Bilddatei (PNG/JPEG ...) unveraendert, wie sie eingelesen wurde
    QString imageFormat;          // "png", "jpg" ...
    double centerX = 0, centerY = 0;   // Mittelpunkt des Musters (dort beruehren sich die schwarzen Felder)
    double squarePx = 0;          // Kantenlaenge eines Feldes im Bild (Pixel)
    double squareM = 0;           // Kantenlaenge eines Feldes in Wirklichkeit (Meter)
    bool hasNumberRect = false;   // Feld, in dem die Punktnummer steht
    double numX = 0, numY = 0, numW = 0, numH = 0;
    // Meter je Bildpixel (0, wenn Angaben fehlen)
    double metersPerPixel() const { return squarePx > 0 ? squareM / squarePx : 0.0; }
    bool operator==(const TargetTemplate&) const = default;
};

// Gefundenes Ziel (Papiertarget). Die Lage steht in den Koordinaten des Scans (Datensatz), nicht im Projekt: so
// wandert das Ziel mit dem Scan, wenn dieser registriert wird.
// templateId eines von Hand gesetzten Passpunkts (kein Muster, keine Vorlage)
inline const QString& manualTemplateId() { static const QString id = QStringLiteral("MANUAL"); return id; }

struct DetectedTarget {
    bool isManual() const { return templateId == manualTemplateId(); }
    QString id;                    // "Z0001"
    QString number;                // Punktnummer (vom Benutzer bestaetigt/eingetragen, leer = unbekannt)
    QString stationId;             // Standpunkt, in dessen Panorama das Ziel gefunden wurde
    QString scanId;                // Datensatz, in dessen Koordinaten local/normal stehen
    QString templateId;            // verwendete Vorlage
    double local[3] = {0, 0, 0};   // Mittelpunkt in Scankoordinaten (Meter)
    double normal[3] = {0, 0, 0};  // Flaechennormale (Scankoordinaten), 0 = unbekannt
    double score = 0;              // 0..1 Eindeutigkeit des Musters
    bool byPoints = false;         // in Reflektivitaet/Intensitaet der Scanpunkte gefunden
    bool byCamera = false;         // im Kamerabild gefunden
    double deviationM = -1;        // Abstand der beiden Ergebnisse (Meter), -1 = nur ein Weg
    double rangeM = 0;             // Entfernung vom Standpunkt
    double planeRmsM = 0;          // Abweichung der Punkte von der angepassten Ebene
    bool hasPlane = false;         // Ort aus Ebenenschnitt (sonst nur Entfernungswert eines Pixels)
    bool visible = true;           // in der 3D-Ansicht zeigen (Haken im Projektbrowser)
    bool operator==(const DetectedTarget& o) const
    {
        return id == o.id && number == o.number && stationId == o.stationId && scanId == o.scanId && templateId == o.templateId
               && local[0] == o.local[0] && local[1] == o.local[1] && local[2] == o.local[2] && score == o.score
               && byPoints == o.byPoints && byCamera == o.byCamera && deviationM == o.deviationM && visible == o.visible;
    }
};

class PC_CORE_EXPORT TargetManager : public QObject {
    Q_OBJECT
public:
    explicit TargetManager(QObject* parent = nullptr) : QObject(parent) {}

    const std::vector<TargetTemplate>& templates() const { return m_templates; }
    const TargetTemplate* find(const QString& id) const;
    // Legt eine Vorlage an (die id wird vergeben) und gibt die ID zurueck.
    QString add(TargetTemplate t);
    // Ersetzt die Vorlage mit gleicher id; false, wenn es sie nicht gibt.
    bool update(const TargetTemplate& t);
    bool remove(const QString& id);

    // ---- gefundene Ziele
    const std::vector<DetectedTarget>& targets() const { return m_targets; }
    const DetectedTarget* findTarget(const QString& id) const;
    // Ersetzt alle automatisch gefundenen Ziele des Standpunkts (von Hand gesetzte Passpunkte bleiben) durch die neuen (Nummern bereits bestaetigter Ziele bleiben erhalten, wenn ein
    // neues Ziel nur wenige Zentimeter daneben liegt). Gibt die Zahl der neuen Ziele zurueck.
    int replaceTargetsOfStation(const QString& stationId, std::vector<DetectedTarget> found);
    // Fuegt ein Ziel hinzu (id wird vergeben). Liegt im selben Standpunkt schon ein Ziel (nicht von Hand) weniger als 5 cm
    // daneben, wird dieses ersetzt (id, Nummer und Sichtbarkeit bleiben). Gibt die id zurueck.
    QString upsertTarget(DetectedTarget t);
    bool setTargetNumber(const QString& id, const QString& number);
    bool setTargetVisible(const QString& id, bool visible);
    // Mehrere Ziele auf einmal ein-/ausblenden (z. B. alle eines Scans); ein einziges changed().
    void setTargetsVisible(const QStringList& ids, bool visible);
    bool removeTarget(const QString& id);
    // Ziel an eine neue Stelle setzen (zum Beispiel von Hand im 360°-Bild verschoben). Id, Nummer, Standpunkt, Scan und Sichtbarkeit bleiben;
    // Ort, Normale und Angaben zur Ebene kommen aus placement. Das Ziel gilt danach als von Hand gesetzt.
    bool moveTarget(const QString& id, const DetectedTarget& placement);

    // Projekt laden/neues Projekt
    void restore(std::vector<TargetTemplate> templates, int counter);
    void restoreTargets(std::vector<DetectedTarget> targets, int counter);
    void clear() { restore({}, 0); restoreTargets({}, 0); }
    int counter() const { return m_counter; }
    int targetCounter() const { return m_targetCounter; }

    // Pruefung einer Vorlage; leer = in Ordnung, sonst die Meldung fuer den Benutzer.
    static QString validate(const TargetTemplate& t);

    // Zeigt das 360°-Fenster des Standpunkts eines Ziels, auf das Ziel gerichtet (der Viewer antwortet auf das Signal)
    void requestPanorama(const QString& targetId) { emit panoramaRequested(targetId); }

signals:
    void changed();
    void panoramaRequested(const QString& targetId);

private:
    std::vector<TargetTemplate> m_templates;
    int m_counter = 0;
    std::vector<DetectedTarget> m_targets;
    int m_targetCounter = 0;
};

}  // namespace pc::core
