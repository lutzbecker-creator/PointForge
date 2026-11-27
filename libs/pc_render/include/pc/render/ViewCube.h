#pragma once
#include <pc_render_export.h>
#include <QWidget>
#include <array>

namespace pc::render {

// Navigationswuerfel (Qt, kein VTK): zeigt die Ausrichtung der Kamera und liefert beim Anklicken
// einer Flaeche, Kante oder Ecke die gewuenschte Blickrichtung. Szene: Z oben.
class PC_RENDER_EXPORT ViewCube : public QWidget {
    Q_OBJECT
public:
    explicit ViewCube(QWidget* parent = nullptr);

    // dir: Einheitsvektor vom Blickpunkt zur Kamera, up: Hochrichtung der Kamera (beide in Szenenkoordinaten).
    void setOrientation(const std::array<double, 3>& dir, const std::array<double, 3>& up);

signals:
    // Gewuenschte Richtung vom Blickpunkt zur Kamera (nicht normiert).
    void viewRequested(double dx, double dy, double dz);
    // Der Wuerfel wird mit gedruckter Maustaste gezogen: Bewegung in Pixeln seit dem letzten Ereignis.
    void rotateRequested(double dxPixels, double dyPixels);

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    struct Hit { bool valid = false; int face = -1; int su = 0; int sv = 0; };
    Hit hitTest(const QPointF& p) const;

    std::array<double, 3> m_dir{0, -1, 0};
    std::array<double, 3> m_up{0, 0, 1};
    Hit m_hover;
    bool    m_pressed = false;
    bool    m_dragging = false;
    QPointF m_pressPos, m_lastPos;
    Hit     m_pressHit;
};

}  // namespace pc::render
