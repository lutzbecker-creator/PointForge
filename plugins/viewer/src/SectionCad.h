#pragma once
#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <array>
#include <functional>
#include <vector>

namespace pc::core { class ApplicationContext; }
class QCheckBox;
class QDoubleSpinBox;
class QKeyEvent;
class QMouseEvent;
class QPainter;
class QPushButton;
class QWidget;

namespace pcviewer {

// CAD-Werkzeug fuer die Schnittfenster: Polylinien von Hand zeichnen oder per Klick auf eine linienhafte Punktwolke automatisch erkennen
// (core::traceLine). Die Linien werden als core::CadLine im Projekt gehalten (Projektbrowser: Knoten CAD > LINIE) und in den Schnittfenstern
// ihres Schnitts gezeichnet. Das Fenster stellt die Abbildung zwischen Bildschirm, Ebene (2D) und Projektkoordinaten (3D) bereit.
class SectionCad : public QObject {
    Q_OBJECT
public:
    struct Map {
        std::function<QPointF(const QPointF&)> toPlane;                         // Bildschirm -> Ebene
        std::function<QPointF(const QPointF&)> toScreen;                        // Ebene -> Bildschirm
        std::function<std::array<double, 3>(const QPointF&)> lift;              // Ebene -> Projektkoordinaten
        std::function<QPointF(const std::array<double, 3>&)> project;           // Projektkoordinaten -> Ebene
        // Punkte der Schnittscheibe innerhalb des Rechtecks (Ebene), relativ zu `origin` (2 Werte je Punkt)
        std::function<void(const QRectF& rect, const QPointF& origin, std::vector<float>& xy)> collect;
        std::function<double()> scale;                                          // Pixel je Meter
        std::function<void()> repaint;
    };
    SectionCad(pc::core::ApplicationContext& ctx, const QString& sectionId, Map map, QWidget* owner);

    // Knopfleiste (Zeichnen, automatisch, Toleranz, Linien zeigen); gehoert dem Besitzerfenster
    QWidget* createPanel();
    bool active() const { return m_mode != Off; }
    // true = Ereignis verbraucht (das Fenster soll nichts weiter tun)
    bool mousePress(QMouseEvent* e);
    bool mouseMove(QMouseEvent* e);
    bool mouseRelease(QMouseEvent* e);
    bool mouseDoubleClick(QMouseEvent* e);
    bool keyPress(QKeyEvent* e);
    void paint(QPainter& p, const QSize& size);

private:
    enum Mode { Off, Manual, Auto, Edit };
    void setMode(Mode m);
    void finishManual(bool closed);
    void autoAt(const QPointF& screen);
    // Bearbeiten: Linien dieses Schnitts anklicken, Stuetzpunkte ziehen/loeschen/einfuegen
    struct Hit { QString line; int vertex = -1; int segment = -1; QPointF onSeg; };      // vertex >= 0: Stuetzpunkt, segment >= 0: Strecke i -> i+1
    Hit hitTest(const QPointF& screen, bool selectedOnly) const;
    void editPress(QMouseEvent* e);
    void deleteSelection();
    void insertVertex(const QString& lineId, int segment, const QPointF& planePt);
    void contextMenu(QMouseEvent* e);
    QPointF constrained(const QPointF& planePt, bool ortho) const;
    void status(const QString& text) const;

    pc::core::ApplicationContext& m_ctx;
    QString m_id;
    Map m_map;
    QWidget* m_owner = nullptr;
    Mode m_mode = Off;
    QPushButton* m_btnManual = nullptr;
    QPushButton* m_btnAuto = nullptr;
    QPushButton* m_btnEdit = nullptr;
    QDoubleSpinBox* m_tol = nullptr;
    QCheckBox* m_show = nullptr;
    std::vector<QPointF> m_cur;          // Eckpunkte der Linie in Arbeit (Ebene)
    QPointF m_hover;                     // Mauszeiger (Ebene)
    bool m_hoverValid = false;
    bool m_ortho = false;
    QString m_selId;                     // gewaehlte Linie (Bearbeiten)
    int m_selVertex = -1;                // gewaehlter Stuetzpunkt der Linie, -1 = keiner
    bool m_dragVertex = false;           // Stuetzpunkt wird gezogen
    QPointF m_dragPos;                   // Ziehposition (Ebene)
};

}  // namespace pcviewer
