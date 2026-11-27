#include <pc/render/ViewCube.h>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QPolygonF>
#include <QTransform>
#include <algorithm>
#include <cmath>

namespace pc::render {

namespace {

using V3 = std::array<double, 3>;

double dot(const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3 cross(const V3& a, const V3& b)
{
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
V3 normalized(V3 v)
{
    const double l = std::sqrt(dot(v, v));
    if (l > 1e-12) for (auto& c : v) c /= l;
    return v;
}

// U x V = n, V zeigt nach oben (Z), damit die Beschriftung bei Blick auf die Flaeche aufrecht steht.
struct Face { V3 n, u, v; const char* label; };
const Face kFaces[6] = {
    {{0, 0, 1},  {1, 0, 0},  {0, 1, 0}, "Oben"},
    {{0, 0, -1}, {1, 0, 0},  {0, -1, 0}, "Unten"},
    {{0, -1, 0}, {1, 0, 0},  {0, 0, 1}, "Vorne"},
    {{0, 1, 0},  {-1, 0, 0}, {0, 0, 1}, "Hinten"},
    {{1, 0, 0},  {0, 1, 0},  {0, 0, 1}, "Rechts"},
    {{-1, 0, 0}, {0, -1, 0}, {0, 0, 1}, "Links"},
};

constexpr double kEdge = 0.55;   // ausserhalb von +-kEdge liegt der Rand der Flaeche (Kante bzw. Ecke)

struct Basis { V3 right, up, toCam; };

Basis basisOf(const V3& dir, const V3& up)
{
    Basis b;
    b.toCam = normalized(dir);
    b.right = cross(up, b.toCam);
    if (dot(b.right, b.right) < 1e-10)                 // Hochrichtung parallel zur Blickrichtung
        b.right = cross({0, 1, 0}, b.toCam);
    b.right = normalized(b.right);
    b.up = cross(b.toCam, b.right);
    return b;
}

constexpr double kDist = 5.0;     // Abstand der Kamera vom Wuerfelmittelpunkt (Wuerfel: Kante 2) - Perspektive

QPointF project(const Basis& b, const V3& p, const QPointF& c, double s)
{
    const double x = dot(p, b.right), y = dot(p, b.up), z = dot(p, b.toCam);
    const double k = kDist / (kDist - z);
    return QPointF(c.x() + s * x * k, c.y() - s * y * k);
}

// Sichtbar, wenn die Kamera (kDist * toCam) vor der Flaeche steht.
bool faceVisible(const Face& f, const Basis& b) { return kDist * dot(f.n, b.toCam) - 1.0 > 1e-6; }

// Abbildung der lokalen Flaechenkoordinaten (x nach rechts, y nach unten, -1..1) auf den Bildschirm (mit Perspektive).
bool faceTransform(const Face& f, const Basis& b, const QPointF& c, double s, QTransform& out)
{
    QPolygonF src, dst;
    const double lx[4] = {-1, 1, 1, -1}, ly[4] = {-1, -1, 1, 1};
    for (int i = 0; i < 4; ++i) {
        src << QPointF(lx[i], ly[i]);
        V3 w;
        for (size_t k = 0; k < 3; ++k)
            w[k] = f.n[k] + lx[i] * f.u[k] - ly[i] * f.v[k];       // lokales y nach unten = -v
        dst << project(b, w, c, s);
    }
    return QTransform::quadToQuad(src, dst, out);
}

}  // namespace

ViewCube::ViewCube(QWidget* parent) : QWidget(parent)
{
    setMouseTracking(true);
    setAttribute(Qt::WA_NoSystemBackground);
    setAutoFillBackground(false);
    setCursor(Qt::ArrowCursor);
    setToolTip(QStringLiteral("Klick auf Fläche, Kante oder Ecke: Ansicht ausrichten. Mit gedrückter Maustaste ziehen: drehen."));
}

void ViewCube::setOrientation(const std::array<double, 3>& dir, const std::array<double, 3>& up)
{
    m_dir = dir;
    m_up = up;
    update();
}

ViewCube::Hit ViewCube::hitTest(const QPointF& p) const
{
    const Basis b = basisOf(m_dir, m_up);
    const QPointF c(width() / 2.0, height() / 2.0);
    const double s = std::min(width(), height()) * 0.20;
    Hit best;
    double bestDepth = -1e9;
    for (int i = 0; i < 6; ++i) {
        const Face& f = kFaces[i];
        if (!faceVisible(f, b))
            continue;                                           // Rueckseite
        QTransform t;
        if (!faceTransform(f, b, c, s, t))
            continue;
        bool ok = false;
        const QTransform inv = t.inverted(&ok);
        if (!ok)
            continue;
        const QPointF l = inv.map(p);
        if (std::abs(l.x()) > 1.0 || std::abs(l.y()) > 1.0)
            continue;
        const double depth = dot(f.n, b.toCam);
        if (depth > bestDepth) {
            bestDepth = depth;
            best.valid = true;
            best.face = i;
            best.su = std::abs(l.x()) > kEdge ? (l.x() > 0 ? 1 : -1) : 0;
            best.sv = std::abs(l.y()) > kEdge ? (l.y() > 0 ? -1 : 1) : 0;   // lokales y nach unten = -v
        }
    }
    return best;
}

void ViewCube::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    const Basis b = basisOf(m_dir, m_up);
    const QPointF c(width() / 2.0, height() / 2.0);
    const double s = std::min(width(), height()) * 0.20;
    const QPalette pal = palette();

    // Von hinten nach vorn zeichnen: zuerst die Flaechen mit der geringsten Tiefe. Sichtbar sind nur die vorderen.
    int order[6] = {0, 1, 2, 3, 4, 5};
    std::sort(std::begin(order), std::end(order),
              [&](int a, int bb) { return dot(kFaces[a].n, b.toCam) < dot(kFaces[bb].n, b.toCam); });
    const V3 light = normalized({-0.45, 0.55, 0.70});      // Licht von links oben vorn (Bildschirmkoordinaten)
    for (int idx : order) {
        const Face& f = kFaces[idx];
        if (!faceVisible(f, b))
            continue;
        QTransform t;
        if (!faceTransform(f, b, c, s, t))
            continue;
        const V3 ns{dot(f.n, b.right), dot(f.n, b.up), dot(f.n, b.toCam)};
        const double lit = 0.62 + 0.38 * std::max(0.0, dot(ns, light));
        const QColor base(static_cast<int>(228 * lit), static_cast<int>(232 * lit), static_cast<int>(240 * lit));

        p.save();
        p.setTransform(t);
        p.setPen(QPen(QColor(70, 78, 92), 0.05, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(base);
        p.drawRect(QRectF(-1, -1, 2, 2));

        if (m_hover.valid && m_hover.face == idx) {
            const double x0 = m_hover.su < 0 ? -1.0 : (m_hover.su > 0 ? kEdge : -kEdge);
            const double x1 = m_hover.su < 0 ? -kEdge : (m_hover.su > 0 ? 1.0 : kEdge);
            // lokales y zeigt nach unten: sv=+1 (oben) liegt bei negativem y
            const double y0 = m_hover.sv > 0 ? -1.0 : (m_hover.sv < 0 ? kEdge : -kEdge);
            const double y1 = m_hover.sv > 0 ? -kEdge : (m_hover.sv < 0 ? 1.0 : kEdge);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 120, 215, 150));
            p.drawRect(QRectF(QPointF(x0, y0), QPointF(x1, y1)));
        }

        p.scale(0.05, 0.05);
        QFont font = p.font();
        font.setPixelSize(10);
        font.setBold(true);
        p.setFont(font);
        p.setPen(QColor(35, 40, 52));
        p.drawText(QRectF(-20, -20, 40, 40), Qt::AlignCenter, QString::fromUtf8(f.label));
        p.restore();
    }
}

void ViewCube::mouseMoveEvent(QMouseEvent* e)
{
    if (m_pressed) {
        // Ziehen mit gedruckter Taste dreht die Ansicht, ein kurzer Klick richtet sie aus.
        if (!m_dragging && (e->position() - m_pressPos).manhattanLength() > 4) {
            m_dragging = true;
            m_hover = Hit{};
            setCursor(Qt::ClosedHandCursor);
            update();
        }
        if (m_dragging) {
            const QPointF d = e->position() - m_lastPos;
            m_lastPos = e->position();
            emit rotateRequested(d.x(), d.y());
        }
        e->accept();
        return;
    }
    const Hit h = hitTest(e->position());
    if (h.valid != m_hover.valid || h.face != m_hover.face || h.su != m_hover.su || h.sv != m_hover.sv) {
        m_hover = h;
        setCursor(h.valid ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
    if (!h.valid)
        e->ignore();               // nicht auf dem Wuerfel: die Ansicht darunter bekommt das Ereignis
}

void ViewCube::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton) { e->ignore(); return; }
    const Hit h = hitTest(e->position());
    if (!h.valid) { e->ignore(); return; }
    m_pressed = true;
    m_dragging = false;
    m_pressPos = m_lastPos = e->position();
    m_pressHit = h;
    e->accept();
}

void ViewCube::mouseReleaseEvent(QMouseEvent* e)
{
    if (!m_pressed || e->button() != Qt::LeftButton) { e->ignore(); return; }
    m_pressed = false;
    if (m_dragging) {
        m_dragging = false;
        const Hit h = hitTest(e->position());
        m_hover = h;
        setCursor(h.valid ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
        e->accept();
        return;
    }
    const Hit h = m_pressHit;
    const Face& f = kFaces[h.face];
    V3 d = f.n;
    for (int k = 0; k < 3; ++k)
        d[static_cast<size_t>(k)] += h.su * f.u[static_cast<size_t>(k)] + h.sv * f.v[static_cast<size_t>(k)];
    d = normalized(d);
    emit viewRequested(d[0], d[1], d[2]);
    e->accept();
}

void ViewCube::leaveEvent(QEvent*)
{
    if (m_hover.valid) {
        m_hover = Hit{};
        update();
    }
}

}  // namespace pc::render
