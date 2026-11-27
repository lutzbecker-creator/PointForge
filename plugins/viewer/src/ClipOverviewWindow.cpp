#include "ClipOverviewWindow.h"
#include <QColor>
#include <pc/core/ApplicationContext.h>
#include <pc/core/ViewManager.h>
#include <pc/render/PointCloudView.h>
#include <QComboBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QHideEvent>
#include <QMouseEvent>
#include <QShowEvent>
#include <QPushButton>
#include <QRadioButton>
#include <QSizePolicy>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <map>

namespace pcviewer {

namespace {

// Die acht Ecken eines (um die Hochachse gedrehten) Quaders.
std::array<std::array<double, 3>, 8> boxCorners(const std::array<double, 6>& b, double yaw)
{
    const double cx = 0.5 * (b[0] + b[1]), cy = 0.5 * (b[2] + b[3]);
    const double hx = 0.5 * (b[1] - b[0]), hy = 0.5 * (b[3] - b[2]);
    const double c = std::cos(yaw), s = std::sin(yaw);
    std::array<std::array<double, 3>, 8> out{};
    for (int k = 0; k < 8; ++k) {
        const double lx = (k & 1) ? hx : -hx, ly = (k & 2) ? hy : -hy;
        out[static_cast<size_t>(k)] = {cx + c * lx - s * ly, cy + s * lx + c * ly, (k & 4) ? b[5] : b[4]};
    }
    return out;
}

double cross(const QPointF& o, const QPointF& a, const QPointF& b)
{
    return (a.x() - o.x()) * (b.y() - o.y()) - (a.y() - o.y()) * (b.x() - o.x());
}

// Konvexe Huelle (Andrew), gegen den Uhrzeigersinn.
std::vector<QPointF> convexHull(std::vector<QPointF> p)
{
    std::sort(p.begin(), p.end(), [](const QPointF& a, const QPointF& b) { return a.x() < b.x() || (a.x() == b.x() && a.y() < b.y()); });
    if (p.size() < 3)
        return p;
    std::vector<QPointF> h(2 * p.size());
    size_t k = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], p[i]) <= 0) --k;
        h[k++] = p[i];
    }
    for (size_t i = p.size() - 1, t = k + 1; i > 0; --i) {
        while (k >= t && cross(h[k - 2], h[k - 1], p[i - 1]) <= 0) --k;
        h[k++] = p[i - 1];
    }
    h.resize(k - 1);
    return h;
}

double polygonArea(const std::vector<QPointF>& h)
{
    double a = 0;
    for (size_t i = 0; i < h.size(); ++i) {
        const QPointF& p = h[i];
        const QPointF& q = h[(i + 1) % h.size()];
        a += p.x() * q.y() - q.x() * p.y();
    }
    return std::abs(a) * 0.5;
}

bool insideConvex(const std::vector<QPointF>& h, const QPointF& p)
{
    if (h.size() < 3)
        return false;
    for (size_t i = 0; i < h.size(); ++i)
        if (cross(h[i], h[(i + 1) % h.size()], p) < 0)
            return false;
    return true;
}

}  // namespace

ClipOverviewWindow::ClipOverviewWindow(pc::core::ApplicationContext& ctx, const std::array<double, 3>& ref, QWidget* parent)
    : QWidget(parent), m_ctx(ctx), m_ref(ref)
{
    setWindowTitle(QStringLiteral("Ausschnitte wählen (3D-Übersicht)"));
    resize(1000, 700);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    auto* bar = new QHBoxLayout;
    bar->addWidget(new QLabel(QStringLiteral("Auswahl über:")));
    m_modeBox = new QRadioButton(QStringLiteral("Box"));
    m_modeBox->setToolTip(QStringLiteral("Quader anklicken (Umschalt: mehrere, Klick ins Leere: Auswahl aufheben). Ziehen dreht die Ansicht."));
    m_modePoints = new QRadioButton(QStringLiteral("Punktwolke"));
    m_modePoints->setToolTip(QStringLiteral("Mit der linken Maustaste ein Fenster über Punkte aufziehen: gewählt werden alle Ausschnitte, in denen "
                                            "gewählte Punkte liegen (Umschalt: hinzufügen, Strg: umschalten, Klick ins Leere: Auswahl aufheben). "
                                            "Drehen mit der mittleren, Verschieben mit der rechten Maustaste."));
    m_modeBox->setChecked(true);
    bar->addWidget(m_modeBox);
    bar->addWidget(m_modePoints);
    m_ruleBox = new QComboBox;
    m_ruleBox->addItem(QStringLiteral("Kleinste Box"));
    m_ruleBox->addItem(QStringLiteral("Alle Boxen"));
    m_ruleBox->setToolTip(QStringLiteral("Kleinste Box: liegen alle gewählten Punkte in einem Ausschnitt, wird nur dieser gewählt (bei mehreren der mit den "
                                         "wenigsten Punkten), sonst so wenige wie nötig.\nAlle Boxen: alle Ausschnitte, in denen gewählte Punkte liegen."));
    bar->addWidget(m_ruleBox);
    m_projBtn = new QPushButton;
    m_projBtn->setCheckable(true);
    m_projBtn->setIconSize(QSize(20, 20));
    m_projBtn->setFixedWidth(34);
    bar->addWidget(m_projBtn);
    bar->addStretch(1);
    bar->setSpacing(4);
    m_allBtn = new QPushButton(QStringLiteral("Gesamt"));
    m_allBtn->setToolTip(QStringLiteral("Im Hauptfenster wieder die ganze Punktwolke zeigen."));
    m_showBtn = new QPushButton(QStringLiteral("Auswahl anzeigen"));
    m_showBtn->setToolTip(QStringLiteral("Die gewählten Ausschnitte im Hauptfenster anzeigen."));
    bar->addWidget(m_allBtn);
    bar->addWidget(m_showBtn);
    root->addLayout(bar);
    setMinimumSize(0, 0);

    m_view = new pc::render::PointCloudView(this);
    m_view->setMinimumSize(40, 40);                 // beliebig klein ziehbar
    m_view->setPointSize(1.5f);
    m_view->setCubeVisible(false);
    root->addWidget(m_view, 1);
    m_label = new QLabel;
    m_label->setWordWrap(true);                      // langer Hilfetext zwingt dem Fenster keine Mindestbreite auf
    m_label->setMinimumWidth(0);
    m_label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    root->addWidget(m_label);

    m_view->installEventFilter(this);
    m_ruleBox->setVisible(false);                    // nur bei "Auswahl über Punktwolke"
    connect(m_projBtn, &QPushButton::toggled, this, [this](bool parallel) {
        m_view->setParallelProjection(parallel);
        updateProjButton();
    });
    updateProjButton();
    connect(m_modeBox, &QRadioButton::toggled, this, [this](bool on) { if (on) setMode(0); });
    connect(m_modePoints, &QRadioButton::toggled, this, [this](bool on) { if (on) setMode(1); });
    connect(m_allBtn, &QPushButton::clicked, this, [this] { m_ctx.views().showAll(); });
    connect(m_showBtn, &QPushButton::clicked, this, [this] { showSelection(); });
    connect(m_view, &pc::render::PointCloudView::pointWindowSelected, this,
            [this](std::vector<std::array<double, 4>> planes, int op) { onPointWindow(planes, op); });
    connect(&m_ctx.views(), &pc::core::ViewManager::changed, this, [this] { reloadItems(); redrawBoxes(); updateLabel(); });
    connect(&m_ctx.settings(), &pc::core::SettingsRegistry::changed, this, [this](const QString& key) {      // Farben/Linienstaerke der Rahmen (Optionen)
        if (key.startsWith(QStringLiteral("view/viewBox")))
            redrawBoxes();
    });

    setMode(0);
    reloadItems();
    redrawBoxes();
    updateLabel();
}

void ClipOverviewWindow::fitScene(const std::array<double, 6>& b)
{
    m_view->setViewDirection(0.0, 0.0, 1.0);       // Aufsicht
    m_view->fitCamera(b);
}

void ClipOverviewWindow::setPreview(pc::core::PointCloudChunk chunk, std::vector<pc::base::Rgb8> stationColors, int mode)
{
    m_view->setScene(std::move(chunk), std::move(stationColors), static_cast<pc::render::ColorMode>(mode), /*resetCamera=*/false);
    redrawBoxes();
    updateLabel();
}

void ClipOverviewWindow::setMessage(const QString& text)
{
    m_message = text;
    updateLabel();
}

void ClipOverviewWindow::updateProjButton()
{
    const bool parallel = m_projBtn->isChecked();
    m_projBtn->setIcon(QIcon(parallel ? QStringLiteral(":/pc/icons/proj_parallel.png") : QStringLiteral(":/pc/icons/proj_central.png")));
    m_projBtn->setText(m_projBtn->icon().isNull() ? (parallel ? QStringLiteral("P") : QStringLiteral("Z")) : QString());
    m_projBtn->setToolTip(parallel ? QStringLiteral("Parallelperspektive (Klick: Zentralperspektive)")
                                   : QStringLiteral("Zentralperspektive (Klick: Parallelperspektive)"));
}

void ClipOverviewWindow::setRef(const std::array<double, 3>& ref)
{
    m_ref = ref;
    reloadItems();
    redrawBoxes();
    updateLabel();
}

void ClipOverviewWindow::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    emit visibilityChanged();
}

void ClipOverviewWindow::hideEvent(QHideEvent* e)
{
    QWidget::hideEvent(e);
    emit visibilityChanged();
}

void ClipOverviewWindow::setMode(int mode)
{
    m_mode = mode;
    if (m_ruleBox)
        m_ruleBox->setVisible(mode == 1);
    if (mode == 0) {
        // Links ziehen dreht, ein Klick waehlt (eigene Auswertung im Ereignisfilter).
        m_view->setSelectionMode(0);
        m_view->setMouseMapping(-1, 0, 2);
    } else {
        m_view->setSelectionMode(3);               // Fenster aufziehen, wirkt in der ganzen Tiefe
        m_view->setMouseMapping(0, 1, 2);
    }
    updateLabel();
}

void ClipOverviewWindow::reloadItems()
{
    m_items.clear();
    std::set<QString> alive;
    for (const pc::core::SavedView& v : m_ctx.views().views()) {
        Item it;
        it.id = v.id;
        it.box = {v.box[0] - m_ref[0], v.box[1] - m_ref[0], v.box[2] - m_ref[1], v.box[3] - m_ref[1], v.box[4] - m_ref[2], v.box[5] - m_ref[2]};
        it.yaw = v.yaw;
        m_items.push_back(it);
        alive.insert(v.id);
    }
    for (auto i = m_selected.begin(); i != m_selected.end();)       // gelöschte Ausschnitte aus der Auswahl nehmen
        i = alive.count(*i) ? std::next(i) : m_selected.erase(i);
}

void ClipOverviewWindow::redrawBoxes()
{
    std::vector<std::array<double, 7>> boxes;
    std::vector<std::array<unsigned char, 3>> colors;
    const auto col = [this](const char* key, std::array<unsigned char, 3> def) {
        const QColor c(m_ctx.settings().stringValue(QString::fromLatin1(key)));
        return c.isValid() ? std::array<unsigned char, 3>{static_cast<unsigned char>(c.red()), static_cast<unsigned char>(c.green()), static_cast<unsigned char>(c.blue())} : def;
    };
    const auto cSel = col("view/viewBoxSelectedColor", {255, 230, 0});
    const auto cAct = col("view/viewBoxActiveColor", {60, 220, 90});
    const auto cStd = col("view/viewBoxColor", {255, 140, 0});
    // Zuerst die gewöhnlichen, dann die im Hauptfenster angezeigten, zuletzt die gewählten (liegen so beim Überlappen oben).
    for (int pass = 0; pass < 3; ++pass)
        for (const Item& it : m_items) {
            const bool sel = m_selected.count(it.id) > 0;
            const bool act = m_ctx.views().isActive(it.id);
            const int rank = sel ? 2 : act ? 1 : 0;
            if (rank != pass)
                continue;
            boxes.push_back({it.box[0], it.box[1], it.box[2], it.box[3], it.box[4], it.box[5], it.yaw});
            colors.push_back(sel ? cSel : act ? cAct : cStd);       // gewaehlt / im Hauptfenster angezeigt / sonst (Optionen > Ansichtsboxen)
        }
    m_view->setBoxOutlines(boxes, colors, static_cast<float>(std::max(1.0, m_ctx.settings().doubleValue(QStringLiteral("view/viewBoxLineWidth")))));
}

void ClipOverviewWindow::updateLabel()
{
    QString t = QStringLiteral("%1 Ausschnitte, %2 gewählt").arg(m_items.size()).arg(m_selected.size());
    if (m_items.empty())
        t = QStringLiteral("Noch keine Ausschnitte gespeichert.");
    t += m_mode == 0 ? QStringLiteral("  –  Klick wählt, Umschalt = mehrere, Klick ins Leere hebt auf; Ziehen dreht, Rechtsklick verschiebt, Rad zoomt.")
                     : QStringLiteral("  –  Fenster über Punkte aufziehen (Umschalt = hinzufügen); Mitte dreht, Rechtsklick verschiebt, Rad zoomt.");
    if (!m_message.isEmpty())
        t = m_message + QStringLiteral("  |  ") + t;
    m_label->setText(t);
    m_showBtn->setEnabled(!m_selected.empty());
}

std::vector<int> ClipOverviewWindow::itemsAt(const QPointF& pos) const
{
    const pc::render::CameraState cs = m_view->cameraState();
    const auto& M = cs.viewProj;
    const double W = std::max(1, m_view->width()), H = std::max(1, m_view->height());
    std::vector<std::pair<double, int>> hits;
    for (size_t i = 0; i < m_items.size(); ++i) {
        std::vector<QPointF> pts;
        bool ok = true;
        for (const auto& c : boxCorners(m_items[i].box, m_items[i].yaw)) {
            const double w = M[12] * c[0] + M[13] * c[1] + M[14] * c[2] + M[15];
            if (w <= 1e-9) { ok = false; break; }          // Ecke hinter der Kamera
            const double nx = (M[0] * c[0] + M[1] * c[1] + M[2] * c[2] + M[3]) / w;
            const double ny = (M[4] * c[0] + M[5] * c[1] + M[6] * c[2] + M[7]) / w;
            pts.emplace_back((nx + 1.0) * 0.5 * W, (1.0 - ny) * 0.5 * H);
        }
        if (!ok)
            continue;
        const std::vector<QPointF> hull = convexHull(pts);
        if (insideConvex(hull, pos))
            hits.emplace_back(polygonArea(hull), static_cast<int>(i));
    }
    std::sort(hits.begin(), hits.end());
    std::vector<int> out;
    for (const auto& h : hits)
        out.push_back(h.second);
    return out;
}

void ClipOverviewWindow::onClick(const QPointF& pos, bool shift)
{
    const std::vector<int> hits = itemsAt(pos);
    if (hits.empty()) {
        if (!shift && !m_selected.empty()) {                // Klick ins Leere: Auswahl aufheben
            m_selected.clear();
            redrawBoxes();
            updateLabel();
        }
        return;
    }
    // Liegen mehrere Quader übereinander (Überlappung), wechselt ein weiterer Klick an derselben Stelle zum nächsten.
    const QPointF d = pos - m_lastClick;
    if (d.x() * d.x() + d.y() * d.y() <= 9.0)
        m_cycle = (m_cycle + 1) % static_cast<int>(hits.size());
    else
        m_cycle = 0;
    m_lastClick = pos;
    const QString id = m_items[static_cast<size_t>(hits[static_cast<size_t>(m_cycle)])].id;
    if (shift) {
        if (!m_selected.erase(id))
            m_selected.insert(id);
    } else {
        m_selected = {id};
    }
    redrawBoxes();
    updateLabel();
}

void ClipOverviewWindow::applySelection(const std::set<QString>& hit, int op)
{
    if (op == 0) {
        m_selected = hit;
    } else if (op == 1) {
        m_selected.insert(hit.begin(), hit.end());
    } else {
        for (const QString& id : hit)
            if (!m_selected.erase(id))
                m_selected.insert(id);
    }
    redrawBoxes();
    updateLabel();
}

void ClipOverviewWindow::onPointWindow(const std::vector<std::array<double, 4>>& planes, int op)
{
    if (planes.empty()) {                                    // Klick ohne Ziehen
        if (op == 0)
            applySelection({}, 0);
        return;
    }
    const std::vector<float>& xyz = m_view->chunk().xyz;
    const size_t n = xyz.size() / 3;
    const size_t stride = std::max<size_t>(1, n / 2'000'000);
    // Vorberechnung je Ausschnitt: Mitte und Drehung
    struct Pre { double cx, cy, hx, hy, c, s, z0, z1; };
    std::vector<Pre> pre;
    pre.reserve(m_items.size());
    for (const Item& it : m_items)
        pre.push_back({0.5 * (it.box[0] + it.box[1]), 0.5 * (it.box[2] + it.box[3]), 0.5 * (it.box[1] - it.box[0]),
                       0.5 * (it.box[3] - it.box[2]), std::cos(it.yaw), std::sin(it.yaw), it.box[4], it.box[5]});
    auto inBox = [&](const Pre& p, double x, double y, double z) {
        if (z < p.z0 || z > p.z1)
            return false;
        const double dx = x - p.cx, dy = y - p.cy;
        const double lx = p.c * dx + p.s * dy, ly = -p.s * dx + p.c * dy;          // in das Quadersystem
        return std::abs(lx) <= p.hx && std::abs(ly) <= p.hy;
    };

    // Je gewähltem Punkt: in welchen Ausschnitten liegt er? Gleiche Mengen werden gezählt (Signatur -> Anzahl).
    std::map<std::vector<int>, size_t> signatures;
    for (size_t i = 0; i < n; i += stride) {
        const double x = xyz[3 * i], y = xyz[3 * i + 1], z = xyz[3 * i + 2];
        bool in = true;
        for (const auto& pl : planes)
            if (pl[0] * x + pl[1] * y + pl[2] * z + pl[3] < 0) { in = false; break; }
        if (!in)
            continue;
        std::vector<int> sig;
        for (size_t k = 0; k < pre.size(); ++k)
            if (inBox(pre[k], x, y, z))
                sig.push_back(static_cast<int>(k));
        if (!sig.empty())                                    // Punkte außerhalb aller Ausschnitte zählen nicht
            ++signatures[sig];
    }
    if (signatures.empty()) {
        applySelection({}, op);
        return;
    }

    std::set<int> used;
    for (const auto& kv : signatures)
        used.insert(kv.first.begin(), kv.first.end());
    if (m_ruleBox && m_ruleBox->currentIndex() == 1) {      // Alle Boxen, in denen gewählte Punkte liegen
        std::set<QString> all;
        for (const int k : used)
            all.insert(m_items[static_cast<size_t>(k)].id);
        applySelection(all, op);
        return;
    }

    // Wie viele Vorschaupunkte hat jeder in Frage kommende Ausschnitt insgesamt? (kleiner = besser)
    std::map<int, size_t> total;
    for (const int k : used)
        total[k] = 0;
    for (size_t i = 0; i < n; i += stride) {
        const double x = xyz[3 * i], y = xyz[3 * i + 1], z = xyz[3 * i + 2];
        for (const int k : used)
            if (inBox(pre[static_cast<size_t>(k)], x, y, z))
                ++total[k];
    }

    // 1. Liegen alle gewählten Punkte in einem Ausschnitt: nur dieser (bei mehreren der mit den wenigsten Punkten).
    int best = -1;
    for (const int k : used) {
        bool all = true;
        for (const auto& kv : signatures)
            if (!std::binary_search(kv.first.begin(), kv.first.end(), k)) { all = false; break; }
        if (all && (best < 0 || total[k] < total[best]))
            best = k;
    }
    std::set<QString> hit;
    if (best >= 0) {
        hit.insert(m_items[static_cast<size_t>(best)].id);
    } else {
        // 2. Sonst eine Überdeckung mit möglichst wenig Punkten: Ausschnitt mit dem besten Verhältnis neu gedeckter Punkte zu
        //    seinen Gesamtpunkten, bis alle gewählten Punkte gedeckt sind.
        std::map<std::vector<int>, size_t> open = signatures;
        while (!open.empty()) {
            int pick = -1;
            double bestRatio = -1.0;
            for (const int k : used) {
                size_t gain = 0;
                for (const auto& kv : open)
                    if (std::binary_search(kv.first.begin(), kv.first.end(), k))
                        gain += kv.second;
                if (gain == 0)
                    continue;
                const double ratio = static_cast<double>(gain) / static_cast<double>(std::max<size_t>(1, total[k]));
                if (ratio > bestRatio) {
                    bestRatio = ratio;
                    pick = k;
                }
            }
            if (pick < 0)
                break;
            hit.insert(m_items[static_cast<size_t>(pick)].id);
            for (auto it = open.begin(); it != open.end();)
                it = std::binary_search(it->first.begin(), it->first.end(), pick) ? open.erase(it) : std::next(it);
        }
    }
    applySelection(hit, op);
    if (best >= 0 && op == 0)                                // genau ein Ausschnitt: gleich im Hauptfenster anzeigen
        showSelection();
}

void ClipOverviewWindow::showSelection()
{
    if (m_selected.empty())
        return;
    auto& vm = m_ctx.views();
    std::vector<QString> ids;
    for (const pc::core::SavedView& v : vm.views())          // Reihenfolge wie im Projekt
        if (m_selected.count(v.id))
            ids.push_back(v.id);
    if (ids.empty())
        return;
    vm.activate(ids.front());                                // nur diese Ansicht, danach die übrigen dazu
    if (ids.size() > 1)
        vm.setActive(std::vector<QString>(ids.begin() + 1, ids.end()), true);
}

bool ClipOverviewWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_view && m_mode == 0) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto* e = static_cast<QMouseEvent*>(event);
            if (e->button() == Qt::LeftButton) {
                m_press = e->pos();
                m_pressValid = true;
            }
        } else if (event->type() == QEvent::MouseButtonRelease) {
            auto* e = static_cast<QMouseEvent*>(event);
            if (e->button() == Qt::LeftButton && m_pressValid) {
                m_pressValid = false;
                if ((e->pos() - m_press).manhattanLength() < 5)
                    onClick(e->position(), (e->modifiers() & Qt::ShiftModifier) != 0);
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

}  // namespace pcviewer
