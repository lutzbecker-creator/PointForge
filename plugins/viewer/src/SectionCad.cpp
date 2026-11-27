#include "SectionCad.h"
#include <pc/core/ApplicationContext.h>
#include <pc/core/CadManager.h>
#include <pc/core/LineTrace.h>
#include <pc/core/IWindowHost.h>
#include <QApplication>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <QPushButton>
#include <QWidget>
#include <algorithm>
#include <cmath>
#include <exception>

using namespace pc;

namespace pcviewer {

SectionCad::SectionCad(core::ApplicationContext& ctx, const QString& sectionId, Map map, QWidget* owner)
    : QObject(owner), m_ctx(ctx), m_id(sectionId), m_map(std::move(map)), m_owner(owner)
{
}

void SectionCad::status(const QString& text) const
{
    m_ctx.log(text);
    if (m_ctx.windowHost())
        m_ctx.windowHost()->showStatusMessage(text);
}

QWidget* SectionCad::createPanel()
{
    auto* panel = new QWidget(m_owner);
    panel->setAutoFillBackground(true);
    auto* bar = new QHBoxLayout(panel);
    bar->setContentsMargins(4, 4, 4, 4);
    m_btnManual = new QPushButton(QStringLiteral("Linie zeichnen"), panel);
    m_btnManual->setCheckable(true);
    m_btnManual->setToolTip(QStringLiteral("Polylinie von Hand zeichnen: Klick setzt einen Eckpunkt. Doppelklick, Eingabetaste oder Rechtsklick beendet die Linie, "
                                           "C schließt sie, Rücktaste nimmt den letzten Punkt zurück, Esc bricht ab. Mit gedrückter Umschalttaste rechtwinklig zur Achse. "
                                           "Die Linie erscheint im Projektbrowser unter CAD > LINIE."));
    m_btnAuto = new QPushButton(QStringLiteral("Linie automatisch"), panel);
    m_btnAuto->setCheckable(true);
    m_btnAuto->setToolTip(QStringLiteral("Auf eine linienhafte Punktwolke klicken (z. B. Wandspur, Boden-/Deckenkante): Das Programm verfolgt die Struktur, "
                                         "auch um Ecken und über kleine Lücken, und legt eine Polylinie an."));
    m_btnEdit = new QPushButton(QStringLiteral("Linien bearbeiten"), panel);
    m_btnEdit->setCheckable(true);
    m_btnEdit->setToolTip(QStringLiteral("Linien dieses Schnitts anklicken (wählen) und ändern: Stützpunkt ziehen = verschieben, Doppelklick auf eine Strecke = Stützpunkt einfügen, "
                                         "Entf = gewählten Stützpunkt bzw. die Linie löschen, Rechtsklick = Menü. Esc hebt die Wahl auf."));
    m_tol = new QDoubleSpinBox(panel);
    m_tol->setRange(0.5, 50.0);
    m_tol->setDecimals(1);
    m_tol->setSingleStep(0.5);
    m_tol->setSuffix(QStringLiteral(" cm"));
    m_tol->setValue(5.0);
    m_tol->setToolTip(QStringLiteral("Halbe Breite der Struktur für die automatische Erkennung: Punkte bis zu diesem Abstand von der Mittellinie zählen zur Linie. "
                                     "Dicke, verrauschte Wände brauchen mehr, dünne Kanten weniger."));
    m_show = new QCheckBox(QStringLiteral("Linien zeigen"), panel);
    m_show->setChecked(true);
    bar->addWidget(new QLabel(QStringLiteral("CAD:"), panel));
    bar->addWidget(m_btnManual);
    bar->addWidget(m_btnAuto);
    bar->addWidget(m_btnEdit);
    bar->addWidget(new QLabel(QStringLiteral("Toleranz:"), panel));
    bar->addWidget(m_tol);
    bar->addWidget(m_show);
    bar->addStretch(1);
    connect(m_btnManual, &QPushButton::toggled, this, [this](bool on) { if (on) setMode(Manual); else if (m_mode == Manual) setMode(Off); });
    connect(m_btnAuto, &QPushButton::toggled, this, [this](bool on) { if (on) setMode(Auto); else if (m_mode == Auto) setMode(Off); });
    connect(m_btnEdit, &QPushButton::toggled, this, [this](bool on) { if (on) setMode(Edit); else if (m_mode == Edit) setMode(Off); });
    connect(m_show, &QCheckBox::toggled, this, [this] { m_map.repaint(); });
    connect(&m_ctx.cad(), &core::CadManager::changed, this, [this] { m_map.repaint(); });
    return panel;
}

void SectionCad::setMode(Mode m)
{
    if (m == m_mode)
        return;
    if (m_mode == Manual && !m_cur.empty())
        finishManual(false);
    m_mode = m;
    // genau ein Modus gleichzeitig
    for (QPushButton* b : {m_btnManual, m_btnAuto, m_btnEdit})
        b->blockSignals(true);
    m_btnManual->setChecked(m == Manual);
    m_btnAuto->setChecked(m == Auto);
    m_btnEdit->setChecked(m == Edit);
    for (QPushButton* b : {m_btnManual, m_btnAuto, m_btnEdit})
        b->blockSignals(false);
    m_cur.clear();
    m_selId.clear();
    m_selVertex = -1;
    m_dragVertex = false;
    if (m_owner) {
        m_owner->setCursor(m == Off ? Qt::ArrowCursor : Qt::CrossCursor);
        m_owner->setFocus();
    }
    if (m == Manual)
        status(QStringLiteral("Linie zeichnen: Klick setzt Eckpunkte, Doppelklick/Eingabe/Rechtsklick beendet, C schließt, Esc bricht ab."));
    else if (m == Auto)
        status(QStringLiteral("Linie automatisch: auf eine linienhafte Punktwolke klicken."));
    else if (m == Edit)
        status(QStringLiteral("Linien bearbeiten: Linie anklicken, Stützpunkte ziehen, Doppelklick auf eine Strecke fügt einen Stützpunkt ein, Entf löscht, Rechtsklick: Menü."));
    m_map.repaint();
}

QPointF SectionCad::constrained(const QPointF& p, bool ortho) const
{
    if (!ortho || m_cur.empty())
        return p;
    const QPointF& a = m_cur.back();
    return std::fabs(p.x() - a.x()) >= std::fabs(p.y() - a.y()) ? QPointF(p.x(), a.y()) : QPointF(a.x(), p.y());
}

void SectionCad::finishManual(bool closed)
{
    // aufeinanderfolgende gleiche Punkte (Doppelklick) entfernen
    const double minD = 2.0 / std::max(1e-9, m_map.scale());
    std::vector<QPointF> pts;
    for (const QPointF& p : m_cur)
        if (pts.empty() || std::hypot(p.x() - pts.back().x(), p.y() - pts.back().y()) > minD)
            pts.push_back(p);
    m_cur.clear();
    if (pts.size() < 2) {
        m_map.repaint();
        return;
    }
    std::vector<std::array<double, 3>> v;
    v.reserve(pts.size());
    for (const QPointF& p : pts)
        v.push_back(m_map.lift(p));
    const QString id = m_ctx.cad().add(m_id, std::move(v), closed, false);
    if (const core::CadLine* l = m_ctx.cad().find(id))
        status(QStringLiteral("%1 angelegt: %2 Punkte, %3 m (Projektbrowser > CAD > LINIE).").arg(l->name).arg(l->pts.size()).arg(core::CadManager::length(*l), 0, 'f', 3));
    m_map.repaint();
}

void SectionCad::autoAt(const QPointF& screen)
{
    const QPointF click = m_map.toPlane(screen);
    const double tol = m_tol->value() / 100.0;
    // Suchbereich: sichtbarer Ausschnitt (etwas groesser)
    const QPointF a = m_map.toPlane(QPointF(0, 0)), b = m_map.toPlane(QPointF(m_owner->width(), m_owner->height()));
    QRectF rect(QPointF(std::min(a.x(), b.x()), std::min(a.y(), b.y())), QPointF(std::max(a.x(), b.x()), std::max(a.y(), b.y())));
    rect.adjust(-0.2 * rect.width(), -0.2 * rect.height(), 0.2 * rect.width(), 0.2 * rect.height());
    QApplication::setOverrideCursor(Qt::WaitCursor);
    std::vector<float> xy;
    m_map.collect(rect, click, xy);
    core::TraceParams prm;
    prm.halfWidth = tol;
    prm.gap = std::max(0.3, 8.0 * tol);
    core::TraceResult r;
    try {
        r = core::traceLine(xy, 0.0, 0.0, prm);
    } catch (const std::exception& ex) {
        r.error = std::string("Fehler: ") + ex.what();
    }
    QApplication::restoreOverrideCursor();
    if (!r.ok()) {
        status(QStringLiteral("Linie automatisch: %1").arg(QString::fromStdString(r.error.empty() ? std::string("Keine Linie gefunden.") : r.error)));
        return;
    }
    std::vector<std::array<double, 3>> v;
    for (const auto& p : r.pts)
        v.push_back(m_map.lift(QPointF(click.x() + p[0], click.y() + p[1])));
    const QString id = m_ctx.cad().add(m_id, std::move(v), r.closed, true);
    if (const core::CadLine* l = m_ctx.cad().find(id))
        status(QStringLiteral("%1 erkannt: %2 Punkte, %3 m%4 (Projektbrowser > CAD > LINIE).")
                   .arg(l->name).arg(l->pts.size()).arg(core::CadManager::length(*l), 0, 'f', 3).arg(l->closed ? QStringLiteral(", geschlossen") : QString()));
}

bool SectionCad::mousePress(QMouseEvent* e)
{
    if (m_mode == Off)
        return false;
    if (e->button() == Qt::MiddleButton)
        return false;                                       // Ansicht verschieben bleibt moeglich
    if (m_mode == Edit) {
        if (e->button() == Qt::RightButton) {
            contextMenu(e);
            return true;
        }
        if (e->button() == Qt::LeftButton && !(e->modifiers() & Qt::ControlModifier)) {
            editPress(e);
            return true;
        }
        return false;
    }
    if (e->button() == Qt::RightButton) {
        if (m_mode == Manual && !m_cur.empty())
            finishManual(false);
        else
            setMode(Off);
        return true;
    }
    if (e->button() != Qt::LeftButton)
        return false;
    if (e->modifiers() & Qt::ControlModifier)
        return false;                                       // Strg+Klick: wie sonst (Scan waehlen)
    if (m_mode == Auto) {
        autoAt(e->position());
        return true;
    }
    const bool ortho = e->modifiers() & Qt::ShiftModifier;
    m_cur.push_back(constrained(m_map.toPlane(e->position()), ortho));
    m_hover = m_cur.back();
    m_hoverValid = true;
    m_map.repaint();
    return true;
}

bool SectionCad::mouseMove(QMouseEvent* e)
{
    if (m_mode == Off)
        return false;
    if (m_mode == Edit) {
        if (m_dragVertex) {
            m_dragPos = m_map.toPlane(e->position());
            m_map.repaint();
        }
        return false;
    }
    m_ortho = e->modifiers() & Qt::ShiftModifier;
    m_hover = constrained(m_map.toPlane(e->position()), m_ortho);
    m_hoverValid = true;
    if (m_mode == Manual && !m_cur.empty())
        m_map.repaint();
    return false;                                           // das Fenster aktualisiert Cursorposition/Pan selbst
}

bool SectionCad::mouseRelease(QMouseEvent* e)
{
    if (m_mode != Edit || !m_dragVertex || e->button() != Qt::LeftButton)
        return false;
    m_dragVertex = false;
    const core::CadLine* l = m_ctx.cad().find(m_selId);
    if (l && m_selVertex >= 0 && m_selVertex < static_cast<int>(l->pts.size())) {
        const QPointF to = m_map.toPlane(e->position());
        const QPointF from = m_map.project(l->pts[static_cast<size_t>(m_selVertex)]);
        if (std::hypot(to.x() - from.x(), to.y() - from.y()) * m_map.scale() > 2.0) {         // nur bei echter Bewegung
            auto pts = l->pts;
            pts[static_cast<size_t>(m_selVertex)] = m_map.lift(to);
            m_ctx.cad().setPoints(m_selId, std::move(pts));
        }
    }
    m_map.repaint();
    return true;
}

SectionCad::Hit SectionCad::hitTest(const QPointF& screen, bool selectedOnly) const
{
    Hit best;
    double bestD = 1e18;
    constexpr double kVertexPx = 8.0, kSegPx = 6.0;
    for (const core::CadLine& l : m_ctx.cad().lines()) {
        if (l.sectionId != m_id || l.pts.size() < 2)
            continue;
        if (selectedOnly && l.id != m_selId)
            continue;
        std::vector<QPointF> s;
        for (const auto& q : l.pts)
            s.push_back(m_map.toScreen(m_map.project(q)));
        for (size_t i = 0; i < s.size(); ++i) {
            const double d = std::hypot(s[i].x() - screen.x(), s[i].y() - screen.y());
            if (d <= kVertexPx && d - 1000.0 < bestD) {          // Stuetzpunkte haben Vorrang vor Strecken
                bestD = d - 1000.0;
                best = Hit{l.id, static_cast<int>(i), -1, s[i]};
            }
        }
        const size_t nseg = l.closed ? s.size() : s.size() - 1;
        for (size_t i = 0; i < nseg; ++i) {
            const QPointF a = s[i], b = s[(i + 1) % s.size()];
            const double dx = b.x() - a.x(), dy = b.y() - a.y();
            const double len2 = dx * dx + dy * dy;
            double t = len2 > 1e-12 ? ((screen.x() - a.x()) * dx + (screen.y() - a.y()) * dy) / len2 : 0.0;
            t = std::clamp(t, 0.0, 1.0);
            const QPointF q(a.x() + t * dx, a.y() + t * dy);
            const double d = std::hypot(q.x() - screen.x(), q.y() - screen.y());
            if (d <= kSegPx && d < bestD) {
                bestD = d;
                best = Hit{l.id, -1, static_cast<int>(i), q};
            }
        }
    }
    return best;
}

void SectionCad::editPress(QMouseEvent* e)
{
    // Zuerst die gewaehlte Linie (ihre Stuetzpunkte sind greifbar), sonst alle Linien dieses Schnitts
    Hit h = m_selId.isEmpty() ? Hit{} : hitTest(e->position(), true);
    if (h.line.isEmpty() || h.vertex < 0)
        h = hitTest(e->position(), false);
    if (h.line.isEmpty()) {
        m_selId.clear();
        m_selVertex = -1;
        m_map.repaint();
        return;
    }
    m_selId = h.line;
    m_selVertex = h.vertex;
    if (h.vertex >= 0) {
        m_dragVertex = true;
        m_dragPos = m_map.toPlane(e->position());
    }
    if (const core::CadLine* l = m_ctx.cad().find(h.line))
        status(QStringLiteral("%1: %2 Punkte, %3 m").arg(l->name).arg(l->pts.size()).arg(core::CadManager::length(*l), 0, 'f', 3));
    m_map.repaint();
}

void SectionCad::deleteSelection()
{
    const core::CadLine* l = m_ctx.cad().find(m_selId);
    if (!l)
        return;
    if (m_selVertex >= 0 && l->pts.size() > 2) {
        auto pts = l->pts;
        pts.erase(pts.begin() + m_selVertex);
        m_selVertex = -1;
        m_ctx.cad().setPoints(m_selId, std::move(pts));
        return;
    }
    const QString id = m_selId;
    m_selId.clear();
    m_selVertex = -1;
    m_ctx.cad().remove(id);
}

void SectionCad::insertVertex(const QString& lineId, int segment, const QPointF& planePt)
{
    const core::CadLine* l = m_ctx.cad().find(lineId);
    if (!l || segment < 0 || segment >= static_cast<int>(l->pts.size()))
        return;
    auto pts = l->pts;
    pts.insert(pts.begin() + segment + 1, m_map.lift(planePt));
    m_selId = lineId;
    m_selVertex = segment + 1;
    m_ctx.cad().setPoints(lineId, std::move(pts));
}

void SectionCad::contextMenu(QMouseEvent* e)
{
    const Hit h = hitTest(e->position(), false);
    if (h.line.isEmpty())
        return;
    m_selId = h.line;
    m_selVertex = h.vertex;
    m_map.repaint();
    const core::CadLine* l = m_ctx.cad().find(h.line);
    if (!l)
        return;
    QMenu menu(m_owner);
    const QString id = h.line;
    if (h.vertex >= 0) {
        QAction* del = menu.addAction(QStringLiteral("Stützpunkt löschen"));
        del->setEnabled(l->pts.size() > 2);
        connect(del, &QAction::triggered, this, [this] { deleteSelection(); });
    } else {
        const QPointF p = m_map.toPlane(h.onSeg);
        const int seg = h.segment;
        connect(menu.addAction(QStringLiteral("Stützpunkt hier einfügen")), &QAction::triggered, this, [this, id, seg, p] { insertVertex(id, seg, p); });
    }
    if (l->pts.size() >= 3) {
        const bool closed = l->closed;
        connect(menu.addAction(closed ? QStringLiteral("Linie öffnen") : QStringLiteral("Linie schließen")), &QAction::triggered, this,
                [this, id, closed] { m_ctx.cad().setClosed(id, !closed); });
    }
    menu.addSeparator();
    connect(menu.addAction(QStringLiteral("Linie löschen")), &QAction::triggered, this, [this, id] {
        m_selVertex = -1;
        m_ctx.cad().remove(id);
        m_selId.clear();
    });
    menu.exec(e->globalPosition().toPoint());
}

bool SectionCad::mouseDoubleClick(QMouseEvent* e)
{
    if (m_mode == Edit && e->button() == Qt::LeftButton) {
        const Hit h = hitTest(e->position(), false);
        if (!h.line.isEmpty() && h.vertex < 0 && h.segment >= 0)
            insertVertex(h.line, h.segment, m_map.toPlane(h.onSeg));
        return true;
    }
    if (m_mode == Off || e->button() != Qt::LeftButton)
        return false;
    if (m_mode == Manual && !m_cur.empty())
        finishManual(false);
    return true;
}

bool SectionCad::keyPress(QKeyEvent* e)
{
    if (m_mode == Off)
        return false;
    if (m_mode == Edit) {
        if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) {
            deleteSelection();
            return true;
        }
        if (e->key() == Qt::Key_Escape) {
            if (!m_selId.isEmpty()) {
                m_selId.clear();
                m_selVertex = -1;
            } else {
                setMode(Off);
            }
            m_map.repaint();
            return true;
        }
        return false;
    }
    switch (e->key()) {
    case Qt::Key_Escape:
        if (!m_cur.empty())
            m_cur.clear();
        else
            setMode(Off);
        m_map.repaint();
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (m_mode == Manual)
            finishManual(false);
        return true;
    case Qt::Key_C:
        if (m_mode == Manual && m_cur.size() >= 3)
            finishManual(true);
        return true;
    case Qt::Key_Backspace:
        if (!m_cur.empty())
            m_cur.pop_back();
        m_map.repaint();
        return true;
    default:
        return false;
    }
}

void SectionCad::paint(QPainter& p, const QSize&)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    if (!m_show || m_show->isChecked()) {
        const QColor col(0, 229, 255);
        for (const core::CadLine& l : m_ctx.cad().lines()) {
            if (l.sectionId != m_id || l.pts.size() < 2)
                continue;
            QPolygonF poly;
            const bool sel = m_mode == Edit && l.id == m_selId;
            for (size_t i = 0; i < l.pts.size(); ++i)
                poly << ((sel && m_dragVertex && static_cast<int>(i) == m_selVertex) ? m_map.toScreen(m_dragPos) : m_map.toScreen(m_map.project(l.pts[i])));
            p.setPen(QPen(sel ? QColor(255, 170, 0) : col, sel ? 3.0 : 2.0));
            if (l.closed)
                p.drawPolygon(poly);
            else
                p.drawPolyline(poly);
            p.setPen(Qt::NoPen);
            p.setBrush(sel ? QColor(255, 170, 0) : col);
            for (int i = 0; i < poly.size(); ++i) {
                const QPointF& s = poly[i];
                const double r = sel ? 4.5 : 2.5;
                p.drawRect(QRectF(s.x() - r, s.y() - r, 2 * r, 2 * r));
                if (sel && i == m_selVertex) {                                  // gewaehlter Stuetzpunkt
                    p.setBrush(Qt::NoBrush);
                    p.setPen(QPen(Qt::white, 1.5));
                    p.drawEllipse(s, 8.0, 8.0);
                    p.setPen(Qt::NoPen);
                    p.setBrush(QColor(255, 170, 0));
                }
            }
        }
    }
    if (m_mode == Manual && !m_cur.empty()) {
        const QColor col(255, 170, 0);
        QPolygonF poly;
        for (const QPointF& q : m_cur)
            poly << m_map.toScreen(q);
        if (m_hoverValid)
            poly << m_map.toScreen(m_hover);
        p.setPen(QPen(col, 2.0, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawPolyline(poly);
        p.setPen(Qt::NoPen);
        p.setBrush(col);
        for (size_t i = 0; i < m_cur.size(); ++i) {
            const QPointF s = m_map.toScreen(m_cur[i]);
            p.drawEllipse(s, 3.5, 3.5);
        }
        if (m_hoverValid && m_cur.size() >= 1) {
            const QPointF a = m_cur.back();
            const double len = std::hypot(m_hover.x() - a.x(), m_hover.y() - a.y());
            const QPointF s = m_map.toScreen(m_hover);
            p.setPen(col);
            p.drawText(s + QPointF(12, -8), QStringLiteral("%1 m").arg(len, 0, 'f', 3));
        }
    }
    p.restore();
}

}  // namespace pcviewer
