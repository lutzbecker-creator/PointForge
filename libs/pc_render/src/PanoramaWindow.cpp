#include <pc/render/PanoramaWindow.h>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QMenu>
#include <QKeyEvent>
#include <QStandardItemModel>
#include <QMouseEvent>
#include <QFontMetrics>
#include <QPainter>
#include <QRadialGradient>
#include <QResizeEvent>
#include <QDockWidget>
#include <QSettings>
#include <QSignalBlocker>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace pc::render {

namespace {
constexpr double kPi = 3.14159265358979323846;
}

PanoramaWindow::PanoramaWindow(QWidget* parent) : QWidget(parent, Qt::Window)
{
    setAttribute(Qt::WA_DeleteOnClose, false);
    setProperty("helpTopic", QStringLiteral("ansicht-360"));      // F1 (Hilfe)
    setMinimumSize(480, 300);
    resize(1000, 600);
    setCursor(Qt::OpenHandCursor);
    setMouseTracking(true);                   // Mauszeiger ueber einer Ziel-Marke aendern
    setFocusPolicy(Qt::StrongFocus);
    setWindowTitle(QStringLiteral("360°-Ansicht"));
    m_combo = new QComboBox(this);
    m_combo->addItems({QStringLiteral("Kamera"), QStringLiteral("Scanpunkte RGB"), QStringLiteral("Scanpunkte Normalen"),
                       QStringLiteral("Scanpunkte Intensität"), QStringLiteral("Scanpunkte Reflektivität (entfernungskorrigiert)")});
    m_combo->move(8, 8);
    m_combo->setFocusPolicy(Qt::NoFocus);
    m_combo->setCurrentIndex(m_mode);
    connect(m_combo, QOverload<int>::of(&QComboBox::activated), this, [this](int i) { setMode(i); });
    m_showStations = QSettings("PointForge", "PointForge").value("pano/showStations", true).toBool();
    m_stationCheck = new QCheckBox(QStringLiteral("Standpunkte"), this);
    m_stationCheck->setChecked(m_showStations);
    m_stationCheck->setToolTip(QStringLiteral("Andere Standpunkte als Kugeln im Bild zeigen (Taste B). Doppelklick auf eine Kugel öffnet deren 360°-Ansicht."));
    m_stationCheck->setFocusPolicy(Qt::NoFocus);
    m_stationCheck->setStyleSheet(QStringLiteral("QCheckBox { color: #e6e6eb; background: rgba(24,24,28,170); padding: 3px 6px; border-radius: 3px; }"));
    m_stationCheck->adjustSize();
    m_stationCheck->move(m_combo->x() + m_combo->sizeHint().width() + 8, 8);
    connect(m_stationCheck, &QCheckBox::toggled, this, [this](bool on) { setShowStations(on); });
    updateItems();
}

void PanoramaWindow::resizeEvent(QResizeEvent*)
{
    if (m_stationCheck && m_combo)
        m_stationCheck->move(m_combo->x() + std::max(m_combo->width(), m_combo->sizeHint().width()) + 8,
                             8 + (std::max(m_combo->height(), m_combo->sizeHint().height()) - m_stationCheck->height()) / 2);
}

void PanoramaWindow::setShowStations(bool on)
{
    if (on == m_showStations)
        return;
    m_showStations = on;
    QSettings("PointForge", "PointForge").setValue("pano/showStations", on);
    if (m_stationCheck && m_stationCheck->isChecked() != on) {
        const QSignalBlocker b(m_stationCheck);
        m_stationCheck->setChecked(on);
    }
    update();
}

// Bildschirmposition und Radius (Pixel) einer Standpunktkugel; false, wenn hinter der Kamera oder ausserhalb des Fensters
bool PanoramaWindow::stationPosition(const StationMark& s, QPointF& pos, double& pxRadius) const
{
    const double f = (width() * 0.5) / std::tan(m_fov * 0.5);
    const double cy = std::cos(m_yaw), sy = std::sin(m_yaw), cp = std::cos(m_pitch), sp = std::sin(m_pitch);
    const double rx = std::cos(s.el) * std::cos(s.az), ry = std::cos(s.el) * std::sin(s.az), rz = std::sin(s.el);
    const double dd = rx * cp * cy + ry * cp * sy + rz * sp;
    if (dd <= 0.05)
        return false;
    const double l = rx * -sy + ry * cy, u = rx * (-sp * cy) + ry * (-sp * sy) + rz * cp;
    pos = QPointF(width() * 0.5 - f * l / dd, height() * 0.5 - f * u / dd);
    if (!rect().adjusted(-60, -60, 60, 60).contains(pos.toPoint()))
        return false;
    // scheinbare Groesse: Winkelradius der Kugel, im Bild mit der Brennweite umgerechnet; nicht kleiner als eine Fingerkuppe
    const double ang = std::atan2(s.radius, std::max(0.05, s.dist));
    pxRadius = std::clamp(f * std::tan(ang), 9.0, 70.0);
    return true;
}

int PanoramaWindow::stationAt(const QPoint& p) const
{
    int best = -1;
    double bestD = 1e18;
    if (!m_showStations)
        return best;
    for (size_t i = 0; i < m_stations.size(); ++i) {
        QPointF pos;
        double r;
        if (!stationPosition(m_stations[i], pos, r))
            continue;
        const double d = std::hypot(pos.x() - p.x(), pos.y() - p.y());
        if (d <= r + 3 && d < bestD) {         // bei Ueberdeckung die naechste Kugel
            bestD = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

void PanoramaWindow::updateItems()
{
    auto* model = qobject_cast<QStandardItemModel*>(m_combo->model());
    if (!model)
        return;
    auto enable = [&](int row, bool on) {
        if (QStandardItem* it = model->item(row))
            it->setFlags(on ? (it->flags() | Qt::ItemIsEnabled | Qt::ItemIsSelectable) : (it->flags() & ~(Qt::ItemIsEnabled | Qt::ItemIsSelectable)));
    };
    enable(Camera, !m_camera.isNull());
    enable(PointsIntensity, m_hasIntensity);
    enable(PointsReflectance, m_hasIntensity);
    m_combo->setCurrentIndex(m_mode);
}

void PanoramaWindow::clearContent()
{
    m_camera = QImage();
    for (QImage& l : m_layers)
        l = QImage();
    m_image = QImage();
    m_hasIntensity = true;
    m_pointsRequested = false;
    m_mode = PointsRgb;
    m_busy.clear();
    updateItems();
    update();
}

void PanoramaWindow::setImage(const QImage& image)
{
    setCameraImage(image);
}

void PanoramaWindow::setCameraImage(const QImage& image)
{
    m_camera = image.isNull() ? QImage() : image.convertToFormat(QImage::Format_RGB888);
    if (!m_camera.isNull())
        m_mode = Camera;                   // vorhandenes Kamerabild zuerst zeigen
    updateItems();
    applyMode();
}

void PanoramaWindow::setPointLayers(const QImage& rgb, const QImage& normal, const QImage& intensity, const QImage& reflectance,
                                    bool hasIntensity)
{
    m_layers[0] = rgb;
    m_layers[1] = normal;
    m_layers[2] = intensity;
    m_layers[3] = reflectance;
    m_hasIntensity = hasIntensity;
    if (!hasIntensity && (m_mode == PointsIntensity || m_mode == PointsReflectance))
        m_mode = PointsRgb;
    m_busy.clear();
    updateItems();
    applyMode();
}

void PanoramaWindow::setMode(int mode)
{
    m_mode = std::clamp(mode, 0, 4);
    if (m_mode == Camera && m_camera.isNull())
        m_mode = PointsRgb;
    m_combo->setCurrentIndex(m_mode);
    applyMode();
}

// Zeigt das Bild der gewaehlten Darstellung; fehlen die Punktbilder noch, wird die Berechnung angefordert.
void PanoramaWindow::applyMode()
{
    if (m_mode == Camera) {
        m_image = m_camera.isNull() ? QImage() : m_camera.convertToFormat(QImage::Format_RGB32);
        m_busy.clear();
    } else if (!m_layers[m_mode - 1].isNull()) {
        m_image = m_layers[m_mode - 1].convertToFormat(QImage::Format_RGB32);
        m_busy.clear();
    } else {
        m_image = QImage();
        if (!m_pointsRequested && m_requestPoints) {
            m_pointsRequested = true;
            m_requestPoints();
        }
    }
    update();
}

void PanoramaWindow::setBusyText(const QString& text)
{
    m_busy = text;
    update();
}

void PanoramaWindow::resetView()
{
    m_yaw = 0.0;
    m_pitch = 0.0;
    m_fov = 1.3;
    update();
}

// Perspektivische Ansicht aus dem Kugelbild: je Bildpunkt den Strahl bestimmen und bilinear lesen.
QImage PanoramaWindow::renderView(const QSize& size) const
{
    QImage out(size, QImage::Format_RGB32);
    const int W = out.width(), H = out.height();
    const int iw = m_image.width(), ih = m_image.height();
    const double f = (W * 0.5) / std::tan(m_fov * 0.5);          // Brennweite in Pixeln
    const double cy = std::cos(m_yaw), sy = std::sin(m_yaw);
    const double cp = std::cos(m_pitch), sp = std::sin(m_pitch);
    // Blickrichtung d, rechts r, oben u (Weltsystem: +X vorn, +Y links, +Z oben)
    const double dx = cp * cy, dy = cp * sy, dz = sp;
    const double lx = -sy, ly = cy;                               // links (waagerecht)
    const double ux = -sp * cy, uy = -sp * sy, uz = cp;           // oben
    for (int y = 0; y < H; ++y) {
        auto* line = reinterpret_cast<QRgb*>(out.scanLine(y));
        const double vy = (H * 0.5 - (y + 0.5)) / f;               // nach oben positiv
        for (int x = 0; x < W; ++x) {
            const double vx = ((W * 0.5) - (x + 0.5)) / f;         // nach links positiv
            const double rx = dx + vx * lx + vy * ux;
            const double ry = dy + vx * ly + vy * uy;
            const double rz = dz + vy * uz;
            const double az = std::atan2(ry, rx);
            const double el = std::atan2(rz, std::sqrt(rx * rx + ry * ry));
            double fu = (0.5 - az / (2.0 * kPi)) * iw - 0.5;
            double fv = (0.5 - el / kPi) * ih - 0.5;
            fv = std::clamp(fv, 0.0, static_cast<double>(ih - 1));
            const int u0 = static_cast<int>(std::floor(fu));
            const int v0 = std::min(static_cast<int>(std::floor(fv)), ih - 1);
            const double tu = fu - u0, tv = fv - v0;
            const int ua = ((u0 % iw) + iw) % iw, ub = (ua + 1) % iw;
            const int v1 = std::min(v0 + 1, ih - 1);
            const QRgb* r0 = reinterpret_cast<const QRgb*>(m_image.constScanLine(v0));
            const QRgb* r1 = reinterpret_cast<const QRgb*>(m_image.constScanLine(v1));
            auto mix = [&](int shift) {
                const double a = (1 - tu) * ((r0[ua] >> shift) & 0xFF) + tu * ((r0[ub] >> shift) & 0xFF);
                const double b = (1 - tu) * ((r1[ua] >> shift) & 0xFF) + tu * ((r1[ub] >> shift) & 0xFF);
                return static_cast<uint32_t>((1 - tv) * a + tv * b + 0.5);
            };
            line[x] = 0xFF000000u | (mix(16) << 16) | (mix(8) << 8) | mix(0);
        }
    }
    return out;
}

void PanoramaWindow::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(24, 24, 28));
    if (m_image.isNull() || !m_busy.isEmpty()) {
        p.setPen(QColor(210, 210, 215));
        p.drawText(rect(), Qt::AlignCenter,
                   m_busy.isEmpty() ? (m_mode == Camera ? QStringLiteral("Kein Bild")
                                                         : QStringLiteral("Panorama wird aus den Punkten berechnet …"))
                                    : m_busy);
        return;
    }
    // Waehrend des Ziehens grob rechnen (flott), sonst in voller Aufloesung.
    const QSize full = size();
    const int div = m_dragging ? 2 : 1;
    const QImage v = renderView(QSize(std::max(1, full.width() / div), std::max(1, full.height() / div)));
    p.drawImage(rect(), v);

    // Marken der Ziele dieses Standpunkts: Richtung in Bildpunkte umrechnen (Gegenstueck zu viewDirection)
    const double f = (width() * 0.5) / std::tan(m_fov * 0.5);
    const double cy = std::cos(m_yaw), sy = std::sin(m_yaw), cp = std::cos(m_pitch), sp = std::sin(m_pitch);
    p.setRenderHint(QPainter::Antialiasing);
    for (const Mark& m0 : m_marks) {
        Mark m = m0;
        const bool dragged = m_markMoved && !m_markId.isEmpty() && m.id == m_markId;
        if (dragged) {                                   // wird gerade verschoben: folgt der Maus
            m.az = m_markAz;
            m.el = m_markEl;
        }
        const double rx = std::cos(m.el) * std::cos(m.az), ry = std::cos(m.el) * std::sin(m.az), rz = std::sin(m.el);
        const double dd = rx * cp * cy + ry * cp * sy + rz * sp;
        if (dd <= 0.05)
            continue;
        const double l = rx * -sy + ry * cy, u = rx * (-sp * cy) + ry * (-sp * sy) + rz * cp;
        const QPointF pos(width() * 0.5 - f * l / dd, height() * 0.5 - f * u / dd);
        if (!rect().adjusted(-20, -20, 20, 20).contains(pos.toPoint()))
            continue;
        p.setPen(QPen(dragged ? QColor(0, 200, 255) : (m.manual ? QColor(255, 200, 0) : QColor(0, 255, 90)), 2));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(pos, 11, 11);
        p.drawLine(pos + QPointF(-16, 0), pos + QPointF(16, 0));
        p.drawLine(pos + QPointF(0, -16), pos + QPointF(0, 16));
        if (!m.label.isEmpty())
            p.drawText(pos + QPointF(14, -12), m.label);
    }
    if (m_showStations) {
        // weit entfernte zuerst, damit nahe Kugeln oben liegen
        std::vector<size_t> order(m_stations.size());
        for (size_t i = 0; i < order.size(); ++i)
            order[i] = i;
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return m_stations[a].dist > m_stations[b].dist; });
        for (size_t i : order) {
            const StationMark& s = m_stations[i];
            QPointF pos;
            double r;
            if (!stationPosition(s, pos, r))
                continue;
            QColor c = s.color.isValid() ? s.color : QColor(80, 160, 255);
            QRadialGradient g(pos - QPointF(r * 0.3, r * 0.3), r * 1.3);
            g.setColorAt(0.0, c.lighter(170));
            g.setColorAt(1.0, c.darker(130));
            p.setPen(QPen(QColor(255, 255, 255, 200), 1.5));
            p.setBrush(g);
            p.drawEllipse(pos, r, r);
            QString text = s.label;
            if (s.dist > 0)
                text += QStringLiteral("  %1 m").arg(s.dist, 0, 'f', s.dist < 10 ? 1 : 0);
            if (!text.isEmpty()) {
                const QFontMetrics fm(p.font());
                const QRect tr = fm.boundingRect(text).adjusted(-4, -2, 4, 2).translated(int(pos.x() + r + 4), int(pos.y() - fm.height() / 2));
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(24, 24, 28, 170));
                p.drawRoundedRect(tr, 3, 3);
                p.setPen(QColor(235, 235, 240));
                p.drawText(tr, Qt::AlignCenter, text);
            }
        }
        p.setBrush(Qt::NoBrush);
    }
    if (m_rubber && m_pick == PickRegion) {
        p.setPen(QPen(QColor(255, 220, 0), 2, Qt::DashLine));
        p.drawRect(QRect(m_rubberFrom, m_rubberTo).normalized());
    }
    p.setPen(QColor(230, 230, 235));
    p.drawText(QPoint(10, height() - 10),
               m_pick == PickPoint ? QStringLiteral("Klick setzt einen Passpunkt – Esc beendet")
               : m_pick == PickRegion ? QStringLiteral("Rahmen um das Ziel aufziehen – Esc bricht ab")
                                      : QStringLiteral("Rechtsklick: Ziel von Hand setzen"));
}

void PanoramaWindow::setPickMode(int mode)
{
    m_pick = mode;
    m_rubber = false;
    setCursor(mode == PickNone ? Qt::OpenHandCursor : Qt::CrossCursor);
    update();
}

bool PanoramaWindow::viewDirection(const QPointF& pos, double& az, double& el) const
{
    if (m_image.isNull() || width() <= 0)
        return false;
    const double f = (width() * 0.5) / std::tan(m_fov * 0.5);
    const double cy = std::cos(m_yaw), sy = std::sin(m_yaw), cp = std::cos(m_pitch), sp = std::sin(m_pitch);
    const double vy = (height() * 0.5 - pos.y()) / f, vx = (width() * 0.5 - pos.x()) / f;
    const double rx = cp * cy + vx * -sy + vy * (-sp * cy);
    const double ry = cp * sy + vx * cy + vy * (-sp * sy);
    const double rz = sp + vy * cp;
    az = std::atan2(ry, rx);
    el = std::atan2(rz, std::sqrt(rx * rx + ry * ry));
    return true;
}

void PanoramaWindow::lookAt(double az, double el, double fovRad)
{
    m_yaw = az;
    m_pitch = std::clamp(el, -1.4, 1.4);
    m_fov = std::clamp(fovRad, 0.15, 2.4);
    update();
}

bool PanoramaWindow::markPosition(const Mark& m, QPointF& pos) const
{
    const double f = (width() * 0.5) / std::tan(m_fov * 0.5);
    const double cy = std::cos(m_yaw), sy = std::sin(m_yaw), cp = std::cos(m_pitch), sp = std::sin(m_pitch);
    const double rx = std::cos(m.el) * std::cos(m.az), ry = std::cos(m.el) * std::sin(m.az), rz = std::sin(m.el);
    const double dd = rx * cp * cy + ry * cp * sy + rz * sp;
    if (dd <= 0.05)
        return false;
    const double l = rx * -sy + ry * cy, u = rx * (-sp * cy) + ry * (-sp * sy) + rz * cp;
    pos = QPointF(width() * 0.5 - f * l / dd, height() * 0.5 - f * u / dd);
    return rect().adjusted(-20, -20, 20, 20).contains(pos.toPoint());
}

// Naechste Ziel-Marke im Umkreis eines Fensterpunkts
const PanoramaWindow::Mark* PanoramaWindow::markAt(const QPoint& pos, double radius) const
{
    const Mark* best = nullptr;
    double bestD = radius;
    for (const Mark& m : m_marks) {
        QPointF mp;
        if (m.id.isEmpty() || !markPosition(m, mp))
            continue;
        const double d = std::hypot(mp.x() - pos.x(), mp.y() - pos.y());
        if (d < bestD) {
            bestD = d;
            best = &m;
        }
    }
    return best;
}

void PanoramaWindow::leaveEvent(QEvent* e)
{
    if (m_markId.isEmpty() && !m_dragging && m_pick == PickNone)
        setCursor(Qt::OpenHandCursor);
    QWidget::leaveEvent(e);
}

void PanoramaWindow::contextMenuEvent(QContextMenuEvent* e)
{
    if (onMarkMenu && m_pick == PickNone) {              // Rechtsklick auf eine Ziel-Marke: Menue des Ziels
        const Mark* best = markAt(e->pos(), 20.0);
        if (best) {
            onMarkMenu(best->id, e->globalPos());
            return;
        }
    }
    QMenu menu(this);
    QAction* pt = menu.addAction(QStringLiteral("Passpunkt setzen (Klick im Bild) …"));
    QAction* rg = menu.addAction(QStringLiteral("Ziel in einem Bereich suchen (Rahmen aufziehen) …"));
    QAction* off = menu.addAction(QStringLiteral("Zielwahl beenden"));
    menu.addSeparator();
    QAction* stn = menu.addAction(QStringLiteral("Standpunkte anzeigen (B)"));
    stn->setCheckable(true);
    stn->setChecked(m_showStations);
    stn->setEnabled(!m_stations.empty() || m_showStations);
    if (onContextMenu) {
        menu.addSeparator();
        onContextMenu(menu);
    }
    pt->setEnabled(static_cast<bool>(onPickPoint));
    rg->setEnabled(static_cast<bool>(onPickRegion));
    off->setEnabled(m_pick != PickNone);
    QAction* a = menu.exec(e->globalPos());
    if (a == pt) setPickMode(PickPoint);
    else if (a == rg) setPickMode(PickRegion);
    else if (a == off) setPickMode(PickNone);
    else if (a == stn) setShowStations(stn->isChecked());
}

void PanoramaWindow::mousePressEvent(QMouseEvent* e)
{
    if (m_pick != PickNone && e->button() == Qt::LeftButton) {
        m_rubberFrom = m_rubberTo = e->pos();
        m_rubber = true;
        return;
    }
    if (m_pick == PickNone && e->button() == Qt::LeftButton && onMarkMoved) {
        if (const Mark* hit = markAt(e->pos())) {         // Ziel-Marke anfassen: Ziehen verschiebt das Ziel
            m_markId = hit->id;
            m_markPress = e->pos();
            m_markMoved = false;
            m_markAz = hit->az;
            m_markEl = hit->el;
            setCursor(Qt::SizeAllCursor);
            return;
        }
    }
    if (e->button() == Qt::LeftButton || e->button() == Qt::MiddleButton) {
        m_dragging = true;
        m_last = e->pos();
        setCursor(Qt::ClosedHandCursor);
    }
}

void PanoramaWindow::mouseMoveEvent(QMouseEvent* e)
{
    if (m_rubber) {
        m_rubberTo = e->pos();
        update();
        return;
    }
    if (!m_markId.isEmpty()) {
        if (!m_markMoved && (e->pos() - m_markPress).manhattanLength() < 5)
            return;                                         // erst ab ein paar Pixeln: versehentliches Klicken verschiebt nichts
        double az, el;
        if (viewDirection(QPointF(e->pos()), az, el)) {
            m_markMoved = true;
            m_markAz = az;
            m_markEl = el;
            update();
        }
        return;
    }
    if (!m_dragging) {
        if (m_pick == PickNone && onMarkMoved)
            setCursor(markAt(e->pos()) ? Qt::SizeAllCursor : Qt::OpenHandCursor);     // zeigt, dass sich die Marke anfassen laesst
        return;
    }
    const QPoint d = e->pos() - m_last;
    m_last = e->pos();
    const double perPixel = m_fov / std::max(1, width());          // Bogenmass je Pixel
    m_yaw += d.x() * perPixel;                                      // Ziehen nach rechts: Blick nach links
    m_pitch = std::clamp(m_pitch + d.y() * perPixel, -kPi / 2 + 0.01, kPi / 2 - 0.01);
    update();
}

void PanoramaWindow::mouseReleaseEvent(QMouseEvent* e)
{
    if (m_rubber) {
        m_rubber = false;
        m_rubberTo = e->pos();
        const QRect r = QRect(m_rubberFrom, m_rubberTo).normalized();
        if (m_pick == PickPoint) {
            double az, el;
            if (onPickPoint && viewDirection(QPointF(m_rubberTo), az, el))
                onPickPoint(az, el);
        } else if (m_pick == PickRegion && r.width() > 3 && r.height() > 3 && onPickRegion) {
            std::vector<QPointF> c;
            for (const QPointF& p : {QPointF(r.left(), r.top()), QPointF(r.right(), r.top()), QPointF(r.right(), r.bottom()), QPointF(r.left(), r.bottom())}) {
                double az, el;
                if (viewDirection(p, az, el))
                    c.emplace_back(az, el);
            }
            setPickMode(PickNone);
            if (c.size() == 4)
                onPickRegion(c);
        }
        update();
        return;
    }
    if (!m_markId.isEmpty()) {
        const QString id = m_markId;
        const bool moved = m_markMoved;
        m_markId.clear();
        m_markMoved = false;
        setCursor(markAt(e->pos()) ? Qt::SizeAllCursor : Qt::OpenHandCursor);
        if (moved && onMarkMoved)
            onMarkMoved(id, m_markAz, m_markEl);              // der Aufrufer setzt das Ziel und zeichnet die Marken neu
        update();
        return;
    }
    if (m_dragging) {
        m_dragging = false;
        setCursor(Qt::OpenHandCursor);
        update();
    }
}

void PanoramaWindow::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (m_pick == PickNone && e->button() == Qt::LeftButton) {
        const int i = stationAt(e->pos());
        if (i >= 0 && onStationActivated) {
            const int index = m_stations[static_cast<size_t>(i)].index;
            m_dragging = false;
            setCursor(Qt::OpenHandCursor);
            onStationActivated(index);            // laedt die 360-Grad-Ansicht des anderen Standpunkts in dieses Fenster
            return;
        }
    }
    resetView();
}

void PanoramaWindow::wheelEvent(QWheelEvent* e)
{
    const double steps = e->angleDelta().y() / 120.0;
    m_fov = std::clamp(m_fov * std::pow(0.88, steps), 0.15, 2.4);
    update();
}

void PanoramaWindow::keyPressEvent(QKeyEvent* e)
{
    if (e->key() == Qt::Key_Escape && !m_markId.isEmpty()) {         // Verschieben abbrechen
        m_markId.clear();
        m_markMoved = false;
        setCursor(Qt::OpenHandCursor);
        update();
    } else if (e->key() == Qt::Key_Escape && m_pick != PickNone)
        setPickMode(PickNone);
    else if (e->key() == Qt::Key_B)
        setShowStations(!m_showStations);
    else if (e->key() == Qt::Key_Escape) {
        if (auto* dock = qobject_cast<QDockWidget*>(parentWidget()))      // im Dock: das Dock schliessen
            dock->close();
        else
            close();
    }
    else
        QWidget::keyPressEvent(e);
}

}  // namespace pc::render
