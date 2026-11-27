#pragma once
#include <pc_core_export.h>
#include <QObject>
#include <QByteArray>
#include <QString>
#include <pc/base/Types.h>
#include <functional>
#include <utility>
#include <vector>

namespace pc::core {

// Schnitt durch die Punktwolke. Vorerst waagerecht: alle Punkte mit |z - z0| <= breite / 2 (Projektkoordinaten) werden von oben gezeigt.
struct Section {
    QString id;               // "C0001"
    QString name;             // Anzeigename
    int kind = 0;             // 0 = waagerecht, 1 = senkrecht
    double z = 0;             // Hoehe der Schnittebene (Meter, Projektkoordinaten)
    double width = 0.2;       // Schnittbreite (Dicke der Scheibe, Meter)
    bool visible = true;      // Schnittebene in der 3D-Ansicht zeigen
    bool hasExtent = false;   // false: Ausdehnung der Szene; true: eigene horizontale Ausdehnung (Projektkoordinaten)
    double x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    // Senkrechter Schnitt (kind = 1): Ebene durch (cx, cy), die Schnittlinie zeigt in Richtung azimuth (Grad, von +X gegen den
    // Uhrzeigersinn, Drehung um die Z-Achse; 0 = parallel zur X-Achse, 90 = parallel zur Y-Achse). u laeuft entlang der Linie von u0 bis
    // u1 (Meter, vom Mittelpunkt aus, u0 < 0 < u1 ueblich), z0..z1 ist der Hoehenbereich (Projektkoordinaten). width ist die Dicke der
    // Scheibe quer zur Ebene. Die Blickrichtung im Schnittfenster ist die Normale n = (-sin a, cos a) (man schaut in Richtung +n).
    double cx = 0, cy = 0, azimuth = 0;
    double u0 = -5, u1 = 5, z0 = 0, z1 = 3;
    // Blickrichtung umgekehrt: waagerecht von unten statt von oben, senkrecht in Richtung -n statt +n. Bestimmt die Normale, deren
    // Farbe der Schnitt in der 3D-Ansicht bekommt (Option "Farben der Normalen uebernehmen"), und "von hinten" im Schnittfenster.
    bool flipped = false;
    bool operator==(const Section&) const = default;
};

class PC_CORE_EXPORT SectionManager : public QObject {
    Q_OBJECT
public:
    explicit SectionManager(QObject* parent = nullptr) : QObject(parent) {}

    const std::vector<Section>& sections() const { return m_sections; }
    const Section* find(const QString& id) const;
    int counter() const { return m_counter; }
    void requestOpen(const QString& id) { emit openRequested(id); }

    // Neuer waagerechter Schnitt; gibt die Id zurueck. Breite wird auf mindestens 1 mm begrenzt.
    QString addHorizontal(double z, double width, const QString& name = {});
    bool setZ(const QString& id, double z);                 // meldet changed()
    bool setWidth(const QString& id, double width);         // meldet changed()
    // Senkrechter Schnitt. azimuth in Grad.
    QString addVertical(double cx, double cy, double azimuthDeg, double u0, double u1, double z0, double z1, double width, const QString& name = {});
    // Alle Werte eines senkrechten Schnitts setzen; temporaer = waehrend des Ziehens (meldet nur verticalMoving, Projekt unveraendert)
    bool setVertical(const QString& id, double cx, double cy, double azimuthDeg, double u0, double u1, double z0, double z1, double width,
                     bool temporary = false);
    // Schnittlinie parallel zur X-Achse (axis 0, Azimut 0) oder zur Y-Achse (axis 1, Azimut 90) ausrichten; Mittelpunkt bleibt
    // baseDeg: Richtung der X-Achse des aktiven Koordinatensystems (interner Winkel), Standard 0
    bool alignToAxis(const QString& id, int axis, double baseDeg = 0.0);
    bool setName(const QString& id, const QString& name);
    bool setVisible(const QString& id, bool visible);
    bool setFlipped(const QString& id, bool flipped);        // Blickrichtung umkehren; meldet changed()
    // Waehrend des Ziehens in der 3D-Ansicht: meldet nur moving(), nicht changed() (Projekt wird erst beim Loslassen veraendert)
    void moveTemporarily(const QString& id, double z);
    // Ausdehnung (Projektkoordinaten) und Breite setzen; temporaer = waehrend des Ziehens (meldet nur moving(), kein changed())
    bool setGeometry(const QString& id, double x0, double x1, double y0, double y1, double width, bool temporary = false);
    void setWidthTemporarily(const QString& id, double width);   // wie moveTemporarily, fuer die Breite
    bool clearExtent(const QString& id);                    // zurueck auf die Ausdehnung der Szene
    void requestFitToView(const QString& id) { emit fitToViewRequested(id); }
    void requestCreateView(const QString& id) { emit createViewRequested(id); }   // Ausschnitt aus den Punkten des Schnitts anlegen (Viewer fuehrt aus)

    // Schnittbilder fuer Berichte: Der Viewer meldet hier eine Funktion an, die einen Schnitt zweimal zeichnet (PNG): mit den Lagen
    // `before` und mit den Lagen `after` (je Datensatz-Id die wirksame 4x4-Matrix), im gleichen Ausschnitt. false = nicht moeglich.
    using Transforms = std::vector<std::pair<QString, base::Matrix4d>>;
    using ReportRenderer = std::function<bool(const QString& id, const Transforms& before, const Transforms& after, int width, int height,
                                              QByteArray& beforePng, QByteArray& afterPng)>;
    void setReportRenderer(ReportRenderer r) { m_reportRenderer = std::move(r); }
    const ReportRenderer& reportRenderer() const { return m_reportRenderer; }
    bool remove(const QString& id);
    void clear();
    void restore(std::vector<Section> sections, int counter);

signals:
    void changed();                                         // Schnitte hinzugefuegt, entfernt oder geaendert
    void moving(const QString& id, double z);               // Hoehe wird gerade gezogen
    void verticalMoving(const QString& id);                 // senkrechter Schnitt wird gerade gezogen/gedreht (Werte schon gesetzt)
    void createViewRequested(const QString& id);           // Ausschnitt (nur Punkte des Schnitts) anlegen
    void fitToViewRequested(const QString& id);            // Ausdehnung an die Ansicht anpassen (Viewer fuehrt aus)
    void openRequested(const QString& id);                  // Schnittfenster oeffnen (z. B. Doppelklick im Projektbrowser)

private:
    std::vector<Section> m_sections;
    ReportRenderer m_reportRenderer;
    int m_counter = 0;
};

}  // namespace pc::core
