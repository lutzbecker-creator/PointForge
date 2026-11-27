#include <pc/gui/PropertiesPanel.h>
#include <pc/core/PerfLog.h>
#include <pc/core/ApplicationContext.h>
#include <pc/core/CadManager.h>
#include <pc/core/CoordinateSystemManager.h>
#include <pc/core/DataManager.h>
#include <pc/core/IWindowHost.h>
#include <pc/core/PointCount.h>
#include <pc/core/ProjectTree.h>
#include <pc/core/RegistrationManager.h>
#include <pc/core/ScanStationManager.h>
#include <pc/core/SectionManager.h>
#include <pc/core/SettingsRegistry.h>
#include <pc/core/TransformationManager.h>
#include <pc/core/ViewManager.h>
#include <map>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFont>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMetaObject>
#include <QPointer>
#include <QScrollBar>
#include <QShowEvent>
#include <QThreadPool>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace pc::gui {

namespace core = pc::core;

namespace {

constexpr double kPi = 3.14159265358979323846;

QString fmtInt(qint64 n) { return QLocale().toString(n); }
QString fmtNum(double v, int dec = 3) { return QLocale().toString(v, 'f', dec); }

double angleFactor(int unit) { return unit == 1 ? 180.0 / kPi : 200.0 / kPi; }     // Bogenmass -> Grad bzw. gon

// Ausdehnung eines Datensatzes in Projektkoordinaten (Quader um die transformierten Grenzen); false ohne Punkte.
bool datasetWorldBoundsRaw(const core::ApplicationContext& ctx, const core::PointCloudDataset& ds, std::array<double, 6>& out);

bool datasetWorldBounds(const core::ApplicationContext& ctx, const core::PointCloudDataset& ds, std::array<double, 6>& out)
{
    // Ergebnis merken: Die Stichprobe ueber Speicher-Scans ist teuer und wird bei jeder Aenderung neu angefragt.
    struct Entry { const void* first = nullptr; size_t n = 0, pts = 0; double t[4] = {0, 0, 0, 0}; bool ok = false; std::array<double, 6> b{}; };
    static std::map<QString, Entry> cache;
    const pc::base::Matrix4d T = ctx.transforms().get(ds.datasetId);
    Entry k;
    k.first = ds.chunks.empty() ? static_cast<const void*>(ds.octree.get()) : static_cast<const void*>(ds.chunks.front().get());
    k.n = ds.chunks.size();
    k.pts = static_cast<size_t>(ds.pointCount);
    k.t[0] = T(0, 3); k.t[1] = T(1, 3); k.t[2] = T(2, 3); k.t[3] = T(0, 0) + 3 * T(0, 1) + 7 * T(1, 1);
    const auto it = cache.find(ds.datasetId);
    if (it != cache.end() && it->second.first == k.first && it->second.n == k.n && it->second.pts == k.pts
        && it->second.t[0] == k.t[0] && it->second.t[1] == k.t[1] && it->second.t[2] == k.t[2] && it->second.t[3] == k.t[3]) {
        out = it->second.b;
        return it->second.ok;
    }
    k.ok = datasetWorldBoundsRaw(ctx, ds, k.b);
    cache[ds.datasetId] = k;
    out = k.b;
    return k.ok;
}

bool datasetWorldBoundsRaw(const core::ApplicationContext& ctx, const core::PointCloudDataset& ds, std::array<double, 6>& out)
{
    const pc::base::Matrix4d T = ctx.transforms().get(ds.datasetId);
    double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
    bool any = false;
    auto add = [&](double x, double y, double z) {
        const double w[3] = {T(0, 0) * x + T(0, 1) * y + T(0, 2) * z + T(0, 3), T(1, 0) * x + T(1, 1) * y + T(1, 2) * z + T(1, 3),
                             T(2, 0) * x + T(2, 1) * y + T(2, 2) * z + T(2, 3)};
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], w[k]);
            hi[k] = std::max(hi[k], w[k]);
        }
        any = true;
    };
    if (ds.octree && ds.octree->pointCount() > 0) {
        const auto& o = ds.octree->origin();
        const auto& a = ds.octree->boundsMin();
        const auto& b = ds.octree->boundsMax();
        for (int k = 0; k < 8; ++k)
            add(o[0] + ((k & 1) ? b[0] : a[0]), o[1] + ((k & 2) ? b[1] : a[1]), o[2] + ((k & 4) ? b[2] : a[2]));
    } else {
        for (const auto& c : ds.chunks) {
            if (!c || c->pointCount() == 0)
                continue;
            const size_t n = c->pointCount();
            const size_t stride = std::max<size_t>(1, n / 200000);          // Stichprobe: genug fuer eine Anzeige
            double clo[3] = {1e300, 1e300, 1e300}, chi[3] = {-1e300, -1e300, -1e300};
            for (size_t i = 0; i < n; i += stride)
                for (int k = 0; k < 3; ++k) {
                    const double v = c->xyz[3 * i + static_cast<size_t>(k)];
                    clo[k] = std::min(clo[k], v);
                    chi[k] = std::max(chi[k], v);
                }
            for (int k = 0; k < 8; ++k)
                add(c->origin[0] + ((k & 1) ? chi[0] : clo[0]), c->origin[1] + ((k & 2) ? chi[1] : clo[1]),
                    c->origin[2] + ((k & 4) ? chi[2] : clo[2]));
        }
    }
    if (!any)
        return false;
    out = {lo[0], hi[0], lo[1], hi[1], lo[2], hi[2]};
    return true;
}

void unite(std::array<double, 6>& acc, bool& have, const std::array<double, 6>& b)
{
    if (!have) {
        acc = b;
        have = true;
        return;
    }
    for (int k = 0; k < 3; ++k) {
        acc[static_cast<size_t>(2 * k)] = std::min(acc[static_cast<size_t>(2 * k)], b[static_cast<size_t>(2 * k)]);
        acc[static_cast<size_t>(2 * k + 1)] = std::max(acc[static_cast<size_t>(2 * k + 1)], b[static_cast<size_t>(2 * k + 1)]);
    }
}

}  // namespace

PropertiesPanel::PropertiesPanel(core::ApplicationContext& ctx, QWidget* parent)
    : QDockWidget(QStringLiteral("Eigenschaften"), parent), m_ctx(ctx)
{
    setObjectName(QStringLiteral("propertiesPanel"));
    setProperty("helpTopic", QStringLiteral("eigenschaften"));              // F1
    auto* body = new QWidget;
    auto* lay = new QVBoxLayout(body);
    lay->setContentsMargins(4, 4, 4, 4);
    lay->setSpacing(4);
    m_title = new QLabel;
    m_title->setWordWrap(true);
    m_title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    QFont f = m_title->font();
    f.setBold(true);
    m_title->setFont(f);
    lay->addWidget(m_title);
    m_tree = new QTreeWidget;
    m_tree->setColumnCount(2);
    m_tree->setHeaderLabels({QStringLiteral("Eigenschaft"), QStringLiteral("Wert")});
    m_tree->header()->setStretchLastSection(true);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    m_tree->setColumnWidth(0, 150);
    m_tree->setRootIsDecorated(true);
    m_tree->setIndentation(12);
    m_tree->setAlternatingRowColors(true);
    m_tree->setSelectionMode(QAbstractItemView::NoSelection);
    m_tree->setUniformRowHeights(false);
    m_tree->setTextElideMode(Qt::ElideMiddle);
    lay->addWidget(m_tree, 1);
    setWidget(body);

    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it, int) {
        if (it && it == m_countItem && m_hasPending) {
            it->setText(1, QStringLiteral("wird gezählt …"));
            startCount(m_pendingCount);
        }
    });
    m_timer = new QTimer(this);
    m_timer->setSingleShot(true);
    m_timer->setInterval(120);
    connect(m_timer, &QTimer::timeout, this, [this] {
        // Solange in einem Eingabefeld getippt wird, nicht neu aufbauen (sonst verschwindet die Eingabe).
        QWidget* fw = QApplication::focusWidget();
        if (fw && m_tree->isAncestorOf(fw) && !m_committing) {
            m_timer->start();
            return;
        }
        refresh();
    });

    auto again = [this] { scheduleRefresh(); };
    connect(&m_ctx.data(), &core::DataManager::datasetAdded, this, again);
    connect(&m_ctx.data(), &core::DataManager::datasetRemoved, this, again);
    connect(&m_ctx.data(), &core::DataManager::datasetRenamed, this, again);
    connect(&m_ctx.data(), &core::DataManager::datasetVisibilityChanged, this, again);
    connect(&m_ctx.data(), &core::DataManager::datasetResidencyChanged, this, again);
    connect(&m_ctx.data(), &core::DataManager::datasetClassesChanged, this, again);
    connect(&m_ctx.data(), &core::DataManager::datasetsReset, this, again);
    connect(&m_ctx.registration(), &core::RegistrationManager::changed, this, again);
    connect(&m_ctx.registration(), &core::RegistrationManager::applied, this, again);
    connect(&m_ctx.views(), &core::ViewManager::changed, this, again);
    connect(&m_ctx.sections(), &core::SectionManager::changed, this, again);
    connect(&m_ctx.coordinateSystems(), &core::CoordinateSystemManager::changed, this, again);
    connect(&m_ctx.coordinateSystems(), &core::CoordinateSystemManager::activeChanged, this, again);
    connect(&m_ctx.cad(), &core::CadManager::changed, this, again);
    connect(&m_ctx.tree(), &core::ProjectTree::changed, this, again);
    refresh();
}

PropertiesPanel::~PropertiesPanel()
{
    if (m_countCancel)
        m_countCancel->store(true);
}

void PropertiesPanel::setObjects(const QStringList& types, const QStringList& ids)
{
    m_types = types;
    m_ids = ids;
    scheduleRefresh();
}

void PropertiesPanel::scheduleRefresh()
{
    if (!m_timer->isActive())
        m_timer->start();
}

void PropertiesPanel::say(const QString& text) const
{
    if (m_ctx.windowHost())
        m_ctx.windowHost()->showStatusMessage(text);
    m_ctx.log(text);
}

void PropertiesPanel::commit(const std::function<bool()>& fn)
{
    m_committing = true;
    const bool ok = fn();
    m_committing = false;
    m_tree->setFocus();                         // Eingabefeld verlassen, damit der Neuaufbau nicht aufgeschoben wird
    if (!ok)
        say(QStringLiteral("Die Änderung wurde nicht übernommen."));
    scheduleRefresh();
}

// ---------------------------------------------------------------------------------------------------------------
// Aufbau

void PropertiesPanel::showEvent(QShowEvent* event)
{
    QDockWidget::showEvent(event);
    if (m_dirty)
        scheduleRefresh();
}

void PropertiesPanel::refresh()
{
    // Verborgenes Fenster (zugeklappt, geschlossen, hinter einem Reiter): nichts berechnen, beim Zeigen nachholen
    if (!isVisible()) {
        m_dirty = true;
        return;
    }
    m_dirty = false;
    pc::core::PerfScope perf("PropertiesPanel::refresh");
    Page page;
    if (m_types.isEmpty() || m_types.size() != m_ids.size()) {
        page.typeName = QStringLiteral("Keine Auswahl");
        Prop p;
        p.category = QStringLiteral("Allgemein");
        p.label = QStringLiteral("Hinweis");
        p.text = QStringLiteral("Im Projektbrowser ein Objekt wählen (Scan, Ordner, Ausschnitt, Schnitt, Koordinatensystem …).");
        page.props.push_back(p);
    } else if (m_types.size() == 1) {
        page = pageFor(m_types.front(), m_ids.front());
    } else {
        page = multiPage(m_types, m_ids);
    }
    build(page);
}

void PropertiesPanel::build(const Page& page)
{
    m_countItem = nullptr;
    m_hasPending = false;
    if (!page.hasCount && m_countCancel)
        m_countCancel->store(true);                 // laufende Zaehlung gehoert nicht mehr zur Anzeige
    m_tree->setUpdatesEnabled(false);
    // Aufklappzustand der Kategorien merken
    std::map<QString, bool> expanded;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
        expanded[m_tree->topLevelItem(i)->text(0)] = m_tree->topLevelItem(i)->isExpanded();
    const int scrollPos = m_tree->verticalScrollBar()->value();
    m_tree->clear();

    m_title->setText(page.name.isEmpty() ? page.typeName : page.typeName + QStringLiteral("  –  ") + page.name);
    QFont bold = m_tree->font();
    bold.setBold(true);
    QTreeWidgetItem* cat = nullptr;
    QString catName;
    for (const Prop& p : page.props) {
        if (!cat || p.category != catName) {
            catName = p.category;
            cat = new QTreeWidgetItem(m_tree);
            cat->setText(0, catName);
            cat->setFont(0, bold);
            cat->setFlags(Qt::ItemIsEnabled);
            cat->setFirstColumnSpanned(true);
            cat->setBackground(0, m_tree->palette().alternateBase());
        }
        auto* it = new QTreeWidgetItem(cat);
        it->setText(0, p.label);
        it->setToolTip(0, p.tip.isEmpty() ? p.label : p.tip);
        it->setFlags(Qt::ItemIsEnabled);
        if (p.kind == Prop::Info) {
            it->setText(1, p.text);
            it->setToolTip(1, p.text);
            it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            if (p.isCount) {
                m_countItem = it;
                m_countTotal = page.totalPoints;
            }
        } else if (QWidget* w = editorFor(p)) {
            m_tree->setItemWidget(it, 1, w);
        }
    }
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem* t = m_tree->topLevelItem(i);
        const auto e = expanded.find(t->text(0));
        t->setExpanded(e == expanded.end() ? true : e->second);
    }
    m_tree->verticalScrollBar()->setValue(scrollPos);
    m_tree->setUpdatesEnabled(true);

    if (page.hasCount) {
        m_countKey = page.count.key;
        const auto c = m_countCache.find(page.count.key);
        if (c != m_countCache.end()) {
            if (m_countItem) {
                QString t = fmtInt(c->second);
                if (page.totalPoints > 0)
                    t += QStringLiteral("  (%1 % aller Punkte)").arg(fmtNum(100.0 * static_cast<double>(c->second) / static_cast<double>(page.totalPoints), 1));
                m_countItem->setText(1, t);
            }
        } else {
            // Nicht automatisch zaehlen: Das Lesen der Octrees konkurriert mit dem Aufbau der Ansicht. Zaehlen per Doppelklick.
            m_pendingCount = page.count;
            m_hasPending = true;
            if (m_countItem) {
                m_countItem->setText(1, QStringLiteral("Doppelklick zum Zählen"));
                m_countItem->setToolTip(1, QStringLiteral("Doppelklick: Punkte im Ausschnitt zählen (läuft im Hintergrund)"));
            }
        }
    }
}

QWidget* PropertiesPanel::editorFor(const Prop& p)
{
    switch (p.kind) {
    case Prop::Text: {
        auto* e = new QLineEdit(p.text);
        e->setFrame(false);
        if (!p.setText) {
            e->setReadOnly(true);
            return e;
        }
        connect(e, &QLineEdit::editingFinished, this, [this, e, fn = p.setText, old = p.text] {
            if (e->text() == old)
                return;
            commit([&] { return fn(e->text()); });
        });
        return e;
    }
    case Prop::Number: {
        auto* s = new QDoubleSpinBox;
        s->setFrame(false);
        s->setRange(p.min, p.max);
        s->setDecimals(p.decimals);
        if (!p.suffix.isEmpty())
            s->setSuffix(QStringLiteral(" ") + p.suffix);
        s->setValue(p.value);
        s->setButtonSymbols(QAbstractSpinBox::NoButtons);
        s->setKeyboardTracking(false);                  // erst bei Enter oder beim Verlassen des Felds
        s->setFocusPolicy(Qt::StrongFocus);
        s->installEventFilter(this);
        if (!p.setNumber) {
            s->setReadOnly(true);
            return s;
        }
        connect(s, &QDoubleSpinBox::valueChanged, this, [this, fn = p.setNumber](double v) { commit([&] { return fn(v); }); });
        return s;
    }
    case Prop::Check: {
        auto* c = new QCheckBox;
        c->setChecked(p.checked);
        if (!p.setCheck) {
            c->setEnabled(false);
            return c;
        }
        connect(c, &QCheckBox::clicked, this, [this, fn = p.setCheck](bool on) { commit([&] { return fn(on); }); });
        return c;
    }
    case Prop::Choice: {
        auto* c = new QComboBox;
        c->addItems(p.choices);
        c->setCurrentIndex(p.index);
        c->setFocusPolicy(Qt::StrongFocus);
        c->installEventFilter(this);
        if (!p.setChoice) {
            c->setEnabled(false);
            return c;
        }
        connect(c, &QComboBox::activated, this, [this, fn = p.setChoice](int i) { commit([&] { return fn(i); }); });
        return c;
    }
    case Prop::Info:
        break;
    }
    return nullptr;
}

// Mausrad ueber einem Feld blaettert die Liste, statt versehentlich Werte zu aendern (nur bei Fokus wirkt das Rad im Feld).
bool PropertiesPanel::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Wheel) {
        if (auto* w = qobject_cast<QWidget*>(watched); w && !w->hasFocus()) {
            QCoreApplication::sendEvent(m_tree->verticalScrollBar(), event);
            return true;
        }
    }
    return QDockWidget::eventFilter(watched, event);
}

// ---------------------------------------------------------------------------------------------------------------
// Zaehlen der Punkte in einem Ausschnitt (Hintergrund)

void PropertiesPanel::startCount(const CountRequest& req)
{
    if (req.key == m_countRunning && m_countCancel && !m_countCancel->load())
        return;                                                 // dieselbe Zaehlung laeuft schon
    if (m_countCancel)
        m_countCancel->store(true);
    m_countRunning = req.key;
    m_countCancel = std::make_shared<std::atomic<bool>>(false);
    const auto cancel = m_countCancel;
    const auto sources = core::makeCountSources(m_ctx.data(), m_ctx.transforms());
    const quint64 token = ++m_countToken;
    QPointer<PropertiesPanel> self(this);
    QThreadPool::globalInstance()->start([=] {
        const qint64 n = core::countPointsInBox(sources, req.box, req.yaw, cancel.get());
        if (n < 0 || !self)
            return;
        QMetaObject::invokeMethod(self.data(), [self, token, req, n] {
            if (!self)
                return;
            self->m_countCache[req.key] = n;
            if (self->m_countRunning == req.key)
                self->m_countRunning.clear();
            if (token != self->m_countToken || req.key != self->m_countKey || !self->m_countItem)
                return;
            QString t = fmtInt(n);
            if (self->m_countTotal > 0)
                t += QStringLiteral("  (%1 % aller Punkte)").arg(fmtNum(100.0 * static_cast<double>(n) / static_cast<double>(self->m_countTotal), 1));
            self->m_countItem->setText(1, t);
        }, Qt::QueuedConnection);
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Seiten

PropertiesPanel::Page PropertiesPanel::pageFor(const QString& type, const QString& id) const
{
    if (type == QLatin1String("scan"))       return scanPage(id);
    if (type == QLatin1String("folder"))     return folderPage(id);
    if (type == QLatin1String("view"))       return viewPage(id);
    if (type == QLatin1String("viewgroup"))  return viewGroupPage(id);
    if (type == QLatin1String("viewall"))    return viewAllPage();
    if (type == QLatin1String("section"))    return sectionPage(id);
    if (type == QLatin1String("cs"))         return coordinateSystemPage(id);
    if (type == QLatin1String("cadline"))    return cadLinePage(id);
    if (type == QLatin1String("reggroup"))   return registrationGroupPage(id);
    Page p;
    p.typeName = QStringLiteral("Objekt");
    Prop r;
    r.category = QStringLiteral("Allgemein");
    r.label = QStringLiteral("Hinweis");
    r.text = QStringLiteral("Für dieses Objekt gibt es noch keine Eigenschaften.");
    p.props.push_back(r);
    return p;
}

#define PF_ROW(var, cat, lab) PropertiesPanel::Prop var; var.category = (cat); var.label = (lab)

PropertiesPanel::Page PropertiesPanel::multiPage(const QStringList& types, const QStringList& ids) const
{
    Page p;
    const bool same = std::all_of(types.begin(), types.end(), [&](const QString& t) { return t == types.front(); });
    QString kind = QStringLiteral("Objekte");
    if (same) {
        const QString t = types.front();
        kind = t == QLatin1String("scan") ? QStringLiteral("Scans") : t == QLatin1String("view") ? QStringLiteral("Ausschnitte")
             : t == QLatin1String("section") ? QStringLiteral("Schnitte") : t == QLatin1String("cs") ? QStringLiteral("Koordinatensysteme")
             : t == QLatin1String("cadline") ? QStringLiteral("CAD-Linien") : t == QLatin1String("folder") ? QStringLiteral("Ordner") : kind;
    }
    p.typeName = QStringLiteral("%1 %2").arg(types.size()).arg(kind);
    PF_ROW(count, QStringLiteral("Allgemein"), QStringLiteral("Anzahl"));
    count.text = QString::number(types.size());
    p.props.push_back(count);
    if (same && types.front() == QLatin1String("scan")) {
        qint64 pts = 0;
        bool have = false;
        std::array<double, 6> bb{};
        int visible = 0;
        for (const QString& id : ids)
            if (const core::PointCloudDataset* ds = m_ctx.data().dataset(id)) {
                pts += ds->pointCount;
                visible += ds->visible ? 1 : 0;
                std::array<double, 6> b{};
                if (datasetWorldBounds(m_ctx, *ds, b))
                    unite(bb, have, b);
            }
        PF_ROW(a, QStringLiteral("Punkte"), QStringLiteral("Punkte gesamt"));
        a.text = fmtInt(pts);
        p.props.push_back(a);
        PF_ROW(v, QStringLiteral("Allgemein"), QStringLiteral("Sichtbar"));
        v.text = QStringLiteral("%1 von %2").arg(visible).arg(ids.size());
        p.props.push_back(v);
        PF_ROW(vv, QStringLiteral("Allgemein"), QStringLiteral("Alle sichtbar"));
        vv.kind = Prop::Check;
        vv.checked = visible == ids.size();
        vv.setCheck = [this, ids](bool on) {
            for (const QString& id : ids)
                m_ctx.data().setVisible(id, on);
            return true;
        };
        p.props.push_back(vv);
        if (have) {
            const char* axes[3] = {"X", "Y", "Z"};
            for (int k = 0; k < 3; ++k) {
                PF_ROW(e, QStringLiteral("Ausdehnung (Projektkoordinaten)"), QStringLiteral("%1 von … bis").arg(QLatin1String(axes[k])));
                e.text = QStringLiteral("%1  …  %2 m").arg(fmtNum(bb[static_cast<size_t>(2 * k)]), fmtNum(bb[static_cast<size_t>(2 * k + 1)]));
                p.props.push_back(e);
            }
        }
    }
    return p;
}

PropertiesPanel::Page PropertiesPanel::scanPage(const QString& dsId) const
{
    Page p;
    p.typeName = QStringLiteral("Scan");
    const core::PointCloudDataset* ds = m_ctx.data().dataset(dsId);
    if (!ds) {
        PF_ROW(r, QStringLiteral("Allgemein"), QStringLiteral("Hinweis"));
        r.text = QStringLiteral("Der Scan ist nicht mehr vorhanden.");
        p.props.push_back(r);
        return p;
    }
    const QString name = ds->displayName.isEmpty() ? QFileInfo(ds->sourceFile).completeBaseName() : ds->displayName;
    p.name = name;
    const QString cat1 = QStringLiteral("Allgemein");
    {
        PF_ROW(n, cat1, QStringLiteral("Name"));
        n.kind = Prop::Text;
        n.text = name;
        n.setText = [this, dsId](const QString& t) {
            if (t.trimmed().isEmpty())
                return false;
            if (const core::TreeNode* node = m_ctx.tree().findObject(dsId))
                return m_ctx.tree().rename(node->id, t.trimmed());          // der Projektbaum benennt den Datensatz mit um
            return m_ctx.data().setDisplayName(dsId, t.trimmed());
        };
        p.props.push_back(n);
        PF_ROW(t, cat1, QStringLiteral("Typ"));
        t.text = QStringLiteral("Scan (Punktwolke)");
        p.props.push_back(t);
        PF_ROW(i, cat1, QStringLiteral("Kennung"));
        i.text = dsId;
        p.props.push_back(i);
        PF_ROW(v, cat1, QStringLiteral("Sichtbar"));
        v.kind = Prop::Check;
        v.checked = ds->visible;
        v.setCheck = [this, dsId](bool on) { return m_ctx.data().setVisible(dsId, on); };
        p.props.push_back(v);
        PF_ROW(f, cat1, QStringLiteral("Quelldatei"));
        f.text = ds->sourceFile;
        f.tip = ds->sourceFile;
        p.props.push_back(f);
        PF_ROW(fm, cat1, QStringLiteral("Format"));
        fm.text = ds->sourceFormat;
        p.props.push_back(fm);
    }
    {
        const QString cat = QStringLiteral("Punkte");
        PF_ROW(c, cat, QStringLiteral("Anzahl Punkte"));
        c.text = fmtInt(ds->pointCount);
        p.props.push_back(c);
        PF_ROW(s, cat, QStringLiteral("Speicherung"));
        s.text = ds->octree ? (ds->resident ? QStringLiteral("Octree auf der Platte, im Arbeitsspeicher geladen")
                                            : QStringLiteral("Octree auf der Platte"))
                            : QStringLiteral("im Arbeitsspeicher");
        p.props.push_back(s);
        bool rgb = false, inten = false;
        if (ds->octree) {
            rgb = ds->octree->hasRgb();
            inten = ds->octree->hasIntensity();
        } else {
            rgb = std::any_of(ds->chunks.begin(), ds->chunks.end(), [](const auto& c) { return c && !c->rgb.empty(); });
            inten = std::any_of(ds->chunks.begin(), ds->chunks.end(), [](const auto& c) { return c && !c->intensity.empty(); });
        }
        PF_ROW(rg, cat, QStringLiteral("Farbe (RGB)"));
        rg.text = rgb ? QStringLiteral("ja") : QStringLiteral("nein");
        p.props.push_back(rg);
        PF_ROW(it, cat, QStringLiteral("Reflektivität (Intensität)"));
        it.text = inten ? QStringLiteral("ja") : QStringLiteral("nein");
        p.props.push_back(it);
        if (ds->octree) {
            uint64_t trashed = 0, purged = 0;
            ds->octree->classByteCounts(trashed, purged);
            PF_ROW(cl, cat, QStringLiteral("Klassifiziert"));
            cl.text = ds->octree->hasClasses() ? QStringLiteral("ja") : QStringLiteral("nein");
            p.props.push_back(cl);
            PF_ROW(tr, cat, QStringLiteral("Punkte im Papierkorb"));
            tr.text = fmtInt(static_cast<qint64>(trashed));
            p.props.push_back(tr);
        }
        std::array<double, 6> b{};
        if (datasetWorldBounds(m_ctx, *ds, b)) {
            const char* axes[3] = {"X", "Y", "Z"};
            for (int k = 0; k < 3; ++k) {
                const double lo = b[static_cast<size_t>(2 * k)], hi = b[static_cast<size_t>(2 * k + 1)];
                PF_ROW(e, QStringLiteral("Ausdehnung (Projektkoordinaten)"), QLatin1String(axes[k]));
                e.text = QStringLiteral("%1  …  %2 m   (%3 m)").arg(fmtNum(lo), fmtNum(hi), fmtNum(hi - lo));
                p.props.push_back(e);
            }
        }
    }
    // Lage und Registrierung
    {
        const QString cat = QStringLiteral("Lage (Registrierung)");
        auto& reg = m_ctx.registration();
        const core::ScanRegistration* r = reg.registration(dsId);
        const bool fixed = reg.isFixed(dsId);
        const pc::base::Vec3d o = reg.origin(dsId);
        const char* axes[3] = {"X", "Y", "Z"};
        for (int k = 0; k < 3; ++k) {
            PF_ROW(c, cat, QStringLiteral("Standpunkt %1").arg(QLatin1String(axes[k])));
            c.tip = QStringLiteral("Position des Scanners in Projektkoordinaten. Eine Änderung verschiebt den ganzen Scan.");
            c.kind = Prop::Number;
            c.value = o[k];
            c.decimals = 4;
            c.suffix = QStringLiteral("m");
            if (!fixed)
                c.setNumber = [this, dsId, k, old = o[k]](double v) {
                    pc::base::Matrix4d d = pc::base::Matrix4d::Identity();
                    d(k, 3) = v - old;
                    const QStringList notMoved = m_ctx.registration().applyWorldDelta({dsId}, d);
                    return notMoved.isEmpty();
                };
            p.props.push_back(c);
        }
        const pc::base::Matrix4d M = reg.effective(dsId);
        PF_ROW(yaw, cat, QStringLiteral("Drehung um Z (Azimut)"));
        yaw.text = QStringLiteral("%1 °").arg(fmtNum(std::atan2(M(1, 0), M(0, 0)) * 180.0 / kPi, 4));
        yaw.tip = QStringLiteral("Wirksame Drehung des Scans um die Hochachse; änderbar über die Parameter unten.");
        p.props.push_back(yaw);
        const double pitch = std::asin(std::clamp(-M(2, 0), -1.0, 1.0)) * 180.0 / kPi;
        const double roll = std::atan2(M(2, 1), M(2, 2)) * 180.0 / kPi;
        PF_ROW(tilt, cat, QStringLiteral("Neigung (Nicken / Rollen)"));
        tilt.text = QStringLiteral("%1 ° / %2 °").arg(fmtNum(pitch, 4), fmtNum(roll, 4));
        p.props.push_back(tilt);
        PF_ROW(fx, cat, QStringLiteral("Festgehalten"));
        fx.kind = Prop::Check;
        fx.checked = fixed;
        fx.tip = QStringLiteral("Ein festgehaltener Scan bleibt bei Gizmo, Transformationsfenster und Befehlen an Ort und Stelle.");
        if (!reg.groupOf(dsId).isEmpty() && reg.isGroupFixed(reg.groupOf(dsId)))
            fx.setCheck = nullptr;                              // ueber die Gruppe festgehalten
        else
            fx.setCheck = [this, dsId](bool on) { m_ctx.registration().setFixed({dsId}, on); return true; };
        p.props.push_back(fx);
        PF_ROW(kh, cat, QStringLiteral("Horizontale beibehalten"));
        kh.kind = Prop::Check;
        kh.checked = reg.keepsHorizontal(dsId);
        kh.tip = QStringLiteral("Aus: der Scan darf geneigt werden (zum Beispiel bei ausgefallenem Neigungskompensator).");
        kh.setCheck = [this, dsId](bool on) { m_ctx.registration().setKeepHorizontal({dsId}, on); return true; };
        p.props.push_back(kh);
        PF_ROW(gr, cat, QStringLiteral("Registriergruppe"));
        if (const core::RegistrationGroup* g = reg.group(reg.groupOf(dsId)))
            gr.text = g->name;
        else
            gr.text = QStringLiteral("(keine)");
        p.props.push_back(gr);

        // Parameter der Korrektur (Transformationsart)
        const int unit = m_ctx.settings().intValue(QStringLiteral("registration/angleUnit"));
        const QString modelId = r ? r->own.modelId : core::RegistrationManager::defaultModelId();
        if (const core::ITransformModel* model = reg.model(modelId)) {
            PF_ROW(mo, QStringLiteral("Korrektur (Parameter)"), QStringLiteral("Transformationsart"));
            mo.text = model->name();
            p.props.push_back(mo);
            const auto defs = model->params();
            core::TransformSpec spec = r ? r->own : reg.identitySpec(modelId);
            spec.params.resize(defs.size(), 0.0);
            for (size_t i = 0; i < defs.size(); ++i) {
                PF_ROW(pr, QStringLiteral("Korrektur (Parameter)"), defs[i].title);
                pr.tip = QStringLiteral("%1 (%2) – Korrektur auf die Lage beim Import").arg(defs[i].title, defs[i].name);
                pr.kind = Prop::Number;
                const double f = defs[i].isAngle ? angleFactor(unit) : 1.0;
                pr.value = spec.params[i] * f;
                pr.decimals = defs[i].isAngle ? 6 : 4;
                pr.suffix = defs[i].isAngle ? (unit == 1 ? QStringLiteral("°") : QStringLiteral("gon")) : defs[i].unit;
                if (!fixed)
                    pr.setNumber = [this, dsId, spec, i, f](double v) mutable {
                        spec.params[i] = v / f;
                        return m_ctx.registration().setScanTransform(dsId, spec);
                    };
                p.props.push_back(pr);
            }
        }
    }
    // Standpunkt
    if (const core::ScanStation* st = m_ctx.stations().stationOfScan(dsId)) {
        const QString cat = QStringLiteral("Standpunkt");
        PF_ROW(n, cat, QStringLiteral("Name"));
        n.text = st->sourceName.isEmpty() ? st->internalId : st->sourceName;
        p.props.push_back(n);
        PF_ROW(i, cat, QStringLiteral("Kennung"));
        i.text = st->internalId + (st->sourceId.isEmpty() ? QString() : QStringLiteral("  (Original: %1)").arg(st->sourceId));
        p.props.push_back(i);
        PF_ROW(sc, cat, QStringLiteral("Scans am Standpunkt"));
        sc.text = QString::number(st->scanIds.size());
        p.props.push_back(sc);
        PF_ROW(pano, cat, QStringLiteral("360°-Bild"));
        pano.text = st->panorama.isEmpty() ? QStringLiteral("nein") : QStringLiteral("ja (%1)").arg(st->panoramaFormat);
        p.props.push_back(pano);
        if (st->hasPosition) {
            PF_ROW(po, cat, QStringLiteral("Position beim Import"));
            po.text = QStringLiteral("%1 / %2 / %3 m").arg(fmtNum(st->position[0]), fmtNum(st->position[1]), fmtNum(st->position[2]));
            p.props.push_back(po);
        }
        PF_ROW(sv, cat, QStringLiteral("Standpunkt-Kugel sichtbar"));
        sv.kind = Prop::Check;
        sv.checked = st->visible;
        const QString sid = st->internalId;
        sv.setCheck = [this, sid](bool on) { return m_ctx.stations().setVisible(sid, on); };
        p.props.push_back(sv);
    }
    return p;
}

PropertiesPanel::Page PropertiesPanel::folderPage(const QString& nodeId) const
{
    Page p;
    p.typeName = QStringLiteral("Ordner");
    const core::TreeNode* n = m_ctx.tree().node(nodeId);
    const QString cat = QStringLiteral("Allgemein");
    if (!n) {
        PF_ROW(r, cat, QStringLiteral("Hinweis"));
        r.text = QStringLiteral("Der Ordner ist nicht mehr vorhanden.");
        p.props.push_back(r);
        return p;
    }
    p.name = n->name;
    PF_ROW(nm, cat, QStringLiteral("Name"));
    nm.kind = Prop::Text;
    nm.text = n->name;
    if (!n->isRoot())
        nm.setText = [this, nodeId](const QString& t) { return !t.trimmed().isEmpty() && m_ctx.tree().rename(nodeId, t.trimmed()); };
    p.props.push_back(nm);
    // Scans unter dem Ordner
    QStringList ds;
    std::function<void(const QString&)> walk = [&](const QString& id) {
        const core::TreeNode* x = m_ctx.tree().node(id);
        if (!x)
            return;
        if (x->kind == core::NodeKind::Object) {
            ds << x->objectId;
            return;
        }
        for (const core::TreeNode* c : m_ctx.tree().children(id))
            walk(c->id);
    };
    walk(nodeId);
    qint64 pts = 0;
    int visible = 0;
    bool have = false;
    std::array<double, 6> bb{};
    for (const QString& id : ds)
        if (const core::PointCloudDataset* d = m_ctx.data().dataset(id)) {
            pts += d->pointCount;
            visible += d->visible ? 1 : 0;
            std::array<double, 6> b{};
            if (datasetWorldBounds(m_ctx, *d, b))
                unite(bb, have, b);
        }
    PF_ROW(sc, QStringLiteral("Inhalt"), QStringLiteral("Anzahl Scans"));
    sc.text = QStringLiteral("%1 (sichtbar: %2)").arg(ds.size()).arg(visible);
    p.props.push_back(sc);
    PF_ROW(pp, QStringLiteral("Inhalt"), QStringLiteral("Punkte gesamt"));
    pp.text = fmtInt(pts);
    p.props.push_back(pp);
    if (have) {
        const char* axes[3] = {"X", "Y", "Z"};
        for (int k = 0; k < 3; ++k) {
            PF_ROW(e, QStringLiteral("Ausdehnung (Projektkoordinaten)"), QLatin1String(axes[k]));
            e.text = QStringLiteral("%1  …  %2 m   (%3 m)").arg(fmtNum(bb[static_cast<size_t>(2 * k)]), fmtNum(bb[static_cast<size_t>(2 * k + 1)]),
                                                                  fmtNum(bb[static_cast<size_t>(2 * k + 1)] - bb[static_cast<size_t>(2 * k)]));
            p.props.push_back(e);
        }
    }
    return p;
}

PropertiesPanel::Page PropertiesPanel::viewAllPage() const
{
    Page p;
    p.typeName = QStringLiteral("Gesamt");
    p.name = QStringLiteral("alle Scans");
    qint64 pts = 0;
    bool have = false;
    std::array<double, 6> bb{};
    for (const core::PointCloudDataset& d : m_ctx.data().datasets()) {
        pts += d.pointCount;
        std::array<double, 6> b{};
        if (datasetWorldBounds(m_ctx, d, b))
            unite(bb, have, b);
    }
    PF_ROW(sc, QStringLiteral("Allgemein"), QStringLiteral("Anzahl Scans"));
    sc.text = QString::number(m_ctx.data().datasets().size());
    p.props.push_back(sc);
    PF_ROW(pp, QStringLiteral("Allgemein"), QStringLiteral("Punkte gesamt"));
    pp.text = fmtInt(pts);
    p.props.push_back(pp);
    PF_ROW(vw, QStringLiteral("Allgemein"), QStringLiteral("Ausschnitte gespeichert"));
    vw.text = QString::number(m_ctx.views().views().size());
    p.props.push_back(vw);
    PF_ROW(ac, QStringLiteral("Allgemein"), QStringLiteral("Zeigt gerade"));
    ac.text = m_ctx.views().clipActive() ? QStringLiteral("Ausschnitt / Begrenzung") : QStringLiteral("Gesamt");
    p.props.push_back(ac);
    if (have) {
        const char* axes[3] = {"X", "Y", "Z"};
        for (int k = 0; k < 3; ++k) {
            PF_ROW(e, QStringLiteral("Ausdehnung (Projektkoordinaten)"), QLatin1String(axes[k]));
            e.text = QStringLiteral("%1  …  %2 m   (%3 m)").arg(fmtNum(bb[static_cast<size_t>(2 * k)]), fmtNum(bb[static_cast<size_t>(2 * k + 1)]),
                                                                  fmtNum(bb[static_cast<size_t>(2 * k + 1)] - bb[static_cast<size_t>(2 * k)]));
            p.props.push_back(e);
        }
    }
    return p;
}

PropertiesPanel::Page PropertiesPanel::viewPage(const QString& id) const
{
    Page p;
    p.typeName = QStringLiteral("Ausschnitt");
    auto& vm = m_ctx.views();
    const core::SavedView* v = vm.view(id);
    if (!v) {
        PF_ROW(r, QStringLiteral("Allgemein"), QStringLiteral("Hinweis"));
        r.text = QStringLiteral("Der Ausschnitt ist nicht mehr vorhanden.");
        p.props.push_back(r);
        return p;
    }
    p.name = v->name;
    const QString cat = QStringLiteral("Allgemein");
    PF_ROW(nm, cat, QStringLiteral("Name"));
    nm.kind = Prop::Text;
    nm.text = v->name;
    nm.setText = [this, id](const QString& t) { return !t.trimmed().isEmpty() && m_ctx.views().rename(id, t.trimmed()); };
    p.props.push_back(nm);
    PF_ROW(ki, cat, QStringLiteral("Kennung"));
    ki.text = id;
    p.props.push_back(ki);
    PF_ROW(sh, cat, QStringLiteral("Im Hauptfenster angezeigt"));
    sh.kind = Prop::Check;
    sh.checked = vm.isActive(id);
    sh.setCheck = [this, id](bool on) {
        if (on)
            m_ctx.views().setActive(id, true);
        else
            m_ctx.views().setActive(id, false);
        return true;
    };
    p.props.push_back(sh);
    PF_ROW(gr, cat, QStringLiteral("Gruppe"));
    gr.kind = Prop::Choice;
    gr.choices << QStringLiteral("(ohne Gruppe)");
    QStringList groupIds;
    groupIds << QString();
    for (const core::ViewGroup& g : vm.groups()) {
        gr.choices << g.name;
        groupIds << g.id;
    }
    gr.index = std::max(0, static_cast<int>(groupIds.indexOf(v->groupId)));
    gr.setChoice = [this, id, groupIds](int i) { return i >= 0 && i < groupIds.size() && m_ctx.views().setViewGroup(id, groupIds[i]); };
    p.props.push_back(gr);

    // Geometrie in Projektkoordinaten: Mitte, Groesse, Drehung (Quader vor dem Drehen um seine Mitte)
    const QString geo = QStringLiteral("Geometrie (Projektkoordinaten)");
    const auto box = v->box;
    const double yaw = v->yaw;
    const double mid[3] = {0.5 * (box[0] + box[1]), 0.5 * (box[2] + box[3]), 0.5 * (box[4] + box[5])};
    const double size[3] = {box[1] - box[0], box[3] - box[2], box[5] - box[4]};
    const char* axes[3] = {"X", "Y", "Z"};
    auto write = [this, id](std::array<double, 3> m, std::array<double, 3> s, double yw) {
        core::ViewManager::Box b{m[0] - 0.5 * s[0], m[0] + 0.5 * s[0], m[1] - 0.5 * s[1], m[1] + 0.5 * s[1], m[2] - 0.5 * s[2], m[2] + 0.5 * s[2]};
        return m_ctx.views().updateBox(id, b, yw);
    };
    for (int k = 0; k < 3; ++k) {
        PF_ROW(m, geo, QStringLiteral("Mitte %1").arg(QLatin1String(axes[k])));
        m.kind = Prop::Number;
        m.value = mid[k];
        m.decimals = 4;
        m.suffix = QStringLiteral("m");
        m.setNumber = [=](double nv) {
            std::array<double, 3> mm{mid[0], mid[1], mid[2]}, ss{size[0], size[1], size[2]};
            mm[static_cast<size_t>(k)] = nv;
            return write(mm, ss, yaw);
        };
        p.props.push_back(m);
    }
    for (int k = 0; k < 3; ++k) {
        PF_ROW(s, geo, QStringLiteral("Größe %1").arg(QLatin1String(axes[k])));
        s.kind = Prop::Number;
        s.value = size[k];
        s.min = 0.001;
        s.decimals = 4;
        s.suffix = QStringLiteral("m");
        s.setNumber = [=](double nv) {
            std::array<double, 3> mm{mid[0], mid[1], mid[2]}, ss{size[0], size[1], size[2]};
            ss[static_cast<size_t>(k)] = nv;
            return write(mm, ss, yaw);
        };
        p.props.push_back(s);
    }
    PF_ROW(dr, geo, QStringLiteral("Drehung um Z"));
    dr.tip = QStringLiteral("Drehung des Quaders um die Hochachse durch seine Mitte (gegen den Uhrzeigersinn).");
    dr.kind = Prop::Number;
    dr.value = yaw * 180.0 / kPi;
    dr.decimals = 4;
    dr.suffix = QStringLiteral("°");
    dr.setNumber = [=](double nv) { return write({mid[0], mid[1], mid[2]}, {size[0], size[1], size[2]}, nv * kPi / 180.0); };
    p.props.push_back(dr);
    PF_ROW(fl, geo, QStringLiteral("Grundfläche"));
    fl.text = QStringLiteral("%1 m²").arg(fmtNum(size[0] * size[1], 2));
    p.props.push_back(fl);
    PF_ROW(vo, geo, QStringLiteral("Volumen"));
    vo.text = QStringLiteral("%1 m³").arg(fmtNum(size[0] * size[1] * size[2], 2));
    p.props.push_back(vo);
    {   // Liegt der Ausschnitt ueberhaupt bei den Punkten? (Quader um die gedrehte Grundflaeche gegen die Ausdehnung aller Scans)
        std::array<double, 6> all{};
        bool have = false;
        for (const core::PointCloudDataset& d : m_ctx.data().datasets()) {
            std::array<double, 6> b{};
            if (datasetWorldBounds(m_ctx, d, b))
                unite(all, have, b);
        }
        PF_ROW(lg, geo, QStringLiteral("Lage zur Punktwolke"));
        lg.tip = QStringLiteral("Prüft, ob der Quader die Ausdehnung der geladenen Scans berührt. Ein Ausschnitt außerhalb zeigt keine Punkte.");
        if (!have) {
            lg.text = QStringLiteral("keine Punkte geladen");
        } else {
            const double c = std::cos(yaw), sn = std::sin(yaw);
            double lo[2] = {1e300, 1e300}, hi[2] = {-1e300, -1e300};
            for (int i = 0; i < 4; ++i) {
                const double lx = ((i & 1) ? 0.5 : -0.5) * size[0], ly = ((i & 2) ? 0.5 : -0.5) * size[1];
                const double wx = mid[0] + c * lx - sn * ly, wy = mid[1] + sn * lx + c * ly;
                lo[0] = std::min(lo[0], wx); hi[0] = std::max(hi[0], wx);
                lo[1] = std::min(lo[1], wy); hi[1] = std::max(hi[1], wy);
            }
            const bool hit = hi[0] >= all[0] && lo[0] <= all[1] && hi[1] >= all[2] && lo[1] <= all[3] && box[5] >= all[4] && box[4] <= all[5];
            lg.text = hit ? QStringLiteral("bei den Punkten") : QStringLiteral("AUSSERHALB der Punktwolke");
        }
        p.props.push_back(lg);
    }

    // Punkte (im Hintergrund gezaehlt)
    qint64 total = 0;
    QString sig;
    for (const core::PointCloudDataset& d : m_ctx.data().datasets()) {
        total += d.pointCount;
        const pc::base::Matrix4d T = m_ctx.transforms().get(d.datasetId);
        sig += QStringLiteral("%1:%2:%3:%4:%5;").arg(d.datasetId).arg(d.pointCount).arg(T(0, 3), 0, 'f', 4).arg(T(1, 3), 0, 'f', 4).arg(T(2, 3), 0, 'f', 4);
    }
    PF_ROW(pc, QStringLiteral("Punkte"), QStringLiteral("Punkte im Ausschnitt"));
    pc.tip = QStringLiteral("Anzahl der Punkte aller Scans innerhalb des Quaders (wird im Hintergrund gezählt).");
    pc.isCount = true;
    pc.text = QStringLiteral("wird gezählt …");
    p.props.push_back(pc);
    PF_ROW(ps, QStringLiteral("Punkte"), QStringLiteral("Punkte im Projekt gesamt"));
    ps.text = fmtInt(total);
    p.props.push_back(ps);
    p.hasCount = true;
    p.totalPoints = total;
    p.count.box = box;
    p.count.yaw = yaw;
    p.count.key = QStringLiteral("%1|%2,%3,%4,%5,%6,%7|%8|%9").arg(id).arg(box[0], 0, 'f', 4).arg(box[1], 0, 'f', 4).arg(box[2], 0, 'f', 4)
                      .arg(box[3], 0, 'f', 4).arg(box[4], 0, 'f', 4).arg(box[5], 0, 'f', 4).arg(yaw, 0, 'f', 6).arg(sig);
    return p;
}

PropertiesPanel::Page PropertiesPanel::viewGroupPage(const QString& id) const
{
    Page p;
    p.typeName = QStringLiteral("Ausschnittgruppe");
    auto& vm = m_ctx.views();
    const core::ViewGroup* g = vm.group(id);
    if (!g) {
        PF_ROW(r, QStringLiteral("Allgemein"), QStringLiteral("Hinweis"));
        r.text = QStringLiteral("Die Gruppe ist nicht mehr vorhanden.");
        p.props.push_back(r);
        return p;
    }
    p.name = g->name;
    PF_ROW(nm, QStringLiteral("Allgemein"), QStringLiteral("Name"));
    nm.kind = Prop::Text;
    nm.text = g->name;
    nm.setText = [this, id](const QString& t) { return !t.trimmed().isEmpty() && m_ctx.views().renameGroup(id, t.trimmed()); };
    p.props.push_back(nm);
    const auto members = vm.viewsOfGroup(id);
    int shown = 0;
    bool have = false;
    std::array<double, 6> bb{};
    for (const QString& vid : members) {
        const core::SavedView* v = vm.view(vid);
        if (!v)
            continue;
        shown += vm.isActive(vid) ? 1 : 0;
        // Huelle um den gedrehten Quader (acht Ecken)
        const double cx = 0.5 * (v->box[0] + v->box[1]), cy = 0.5 * (v->box[2] + v->box[3]);
        const double hx = 0.5 * (v->box[1] - v->box[0]), hy = 0.5 * (v->box[3] - v->box[2]);
        const double c = std::cos(v->yaw), s = std::sin(v->yaw);
        for (int k = 0; k < 4; ++k) {
            const double lx = (k & 1) ? hx : -hx, ly = (k & 2) ? hy : -hy;
            const double x = cx + c * lx - s * ly, y = cy + s * lx + c * ly;
            unite(bb, have, {x, x, y, y, v->box[4], v->box[5]});
        }
    }
    PF_ROW(an, QStringLiteral("Inhalt"), QStringLiteral("Anzahl Ausschnitte"));
    an.text = QStringLiteral("%1 (im Hauptfenster angezeigt: %2)").arg(members.size()).arg(shown);
    p.props.push_back(an);
    PF_ROW(sh, QStringLiteral("Inhalt"), QStringLiteral("Alle angezeigt"));
    sh.kind = Prop::Check;
    sh.checked = !members.empty() && shown == static_cast<int>(members.size());
    sh.setCheck = [this, members](bool on) { m_ctx.views().setActive(members, on); return true; };
    p.props.push_back(sh);
    if (have) {
        const char* axes[3] = {"X", "Y", "Z"};
        for (int k = 0; k < 3; ++k) {
            PF_ROW(e, QStringLiteral("Gesamtausdehnung (Projektkoordinaten)"), QLatin1String(axes[k]));
            e.text = QStringLiteral("%1  …  %2 m   (%3 m)").arg(fmtNum(bb[static_cast<size_t>(2 * k)]), fmtNum(bb[static_cast<size_t>(2 * k + 1)]),
                                                                  fmtNum(bb[static_cast<size_t>(2 * k + 1)] - bb[static_cast<size_t>(2 * k)]));
            p.props.push_back(e);
        }
    }
    return p;
}

PropertiesPanel::Page PropertiesPanel::sectionPage(const QString& id) const
{
    Page p;
    p.typeName = QStringLiteral("Schnitt");
    auto& sm = m_ctx.sections();
    const core::Section* s = sm.find(id);
    if (!s) {
        PF_ROW(r, QStringLiteral("Allgemein"), QStringLiteral("Hinweis"));
        r.text = QStringLiteral("Der Schnitt ist nicht mehr vorhanden.");
        p.props.push_back(r);
        return p;
    }
    p.name = s->name;
    const core::Section sec = *s;
    const QString cat = QStringLiteral("Allgemein");
    PF_ROW(nm, cat, QStringLiteral("Name"));
    nm.kind = Prop::Text;
    nm.text = sec.name;
    nm.setText = [this, id](const QString& t) { return !t.trimmed().isEmpty() && m_ctx.sections().setName(id, t.trimmed()); };
    p.props.push_back(nm);
    PF_ROW(ar, cat, QStringLiteral("Art"));
    ar.text = sec.kind == 1 ? QStringLiteral("senkrecht (Längs-/Querschnitt)") : QStringLiteral("waagerecht (Grundriss)");
    p.props.push_back(ar);
    PF_ROW(ki, cat, QStringLiteral("Kennung"));
    ki.text = id;
    p.props.push_back(ki);
    PF_ROW(vi, cat, QStringLiteral("In der 3D-Ansicht zeigen"));
    vi.kind = Prop::Check;
    vi.checked = sec.visible;
    vi.setCheck = [this, id](bool on) { return m_ctx.sections().setVisible(id, on); };
    p.props.push_back(vi);

    const QString geo = QStringLiteral("Geometrie (Projektkoordinaten)");
    auto num = [&](const QString& label, double value, const QString& suffix, std::function<bool(double)> fn, int dec = 4, double mn = -1e12) {
        PF_ROW(r, geo, label);
        r.kind = Prop::Number;
        r.value = value;
        r.decimals = dec;
        r.suffix = suffix;
        r.min = mn;
        r.setNumber = std::move(fn);
        p.props.push_back(r);
    };
    if (sec.kind == 0) {
        num(QStringLiteral("Höhe Z"), sec.z, QStringLiteral("m"), [this, id](double v) { return m_ctx.sections().setZ(id, v); });
        num(QStringLiteral("Schnittbreite"), sec.width, QStringLiteral("m"), [this, id](double v) { return m_ctx.sections().setWidth(id, v); }, 4, 0.001);
        PF_ROW(ex, geo, QStringLiteral("Ausdehnung"));
        ex.text = sec.hasExtent ? QStringLiteral("eigene (unten änderbar)") : QStringLiteral("ganze Szene");
        p.props.push_back(ex);
        if (sec.hasExtent) {
            const double w = sec.width;
            num(QStringLiteral("X von"), sec.x0, QStringLiteral("m"), [this, id, sec, w](double v) { return m_ctx.sections().setGeometry(id, v, sec.x1, sec.y0, sec.y1, w); });
            num(QStringLiteral("X bis"), sec.x1, QStringLiteral("m"), [this, id, sec, w](double v) { return m_ctx.sections().setGeometry(id, sec.x0, v, sec.y0, sec.y1, w); });
            num(QStringLiteral("Y von"), sec.y0, QStringLiteral("m"), [this, id, sec, w](double v) { return m_ctx.sections().setGeometry(id, sec.x0, sec.x1, v, sec.y1, w); });
            num(QStringLiteral("Y bis"), sec.y1, QStringLiteral("m"), [this, id, sec, w](double v) { return m_ctx.sections().setGeometry(id, sec.x0, sec.x1, sec.y0, v, w); });
        }
    } else {
        auto set = [this, id](core::Section n) {
            return m_ctx.sections().setVertical(id, n.cx, n.cy, n.azimuth, n.u0, n.u1, n.z0, n.z1, n.width);
        };
        num(QStringLiteral("Mitte X"), sec.cx, QStringLiteral("m"), [=](double v) { core::Section n = sec; n.cx = v; return set(n); });
        num(QStringLiteral("Mitte Y"), sec.cy, QStringLiteral("m"), [=](double v) { core::Section n = sec; n.cy = v; return set(n); });
        num(QStringLiteral("Richtung (Azimut)"), sec.azimuth, QStringLiteral("°"), [=](double v) { core::Section n = sec; n.azimuth = v; return set(n); });
        num(QStringLiteral("Länge von"), sec.u0, QStringLiteral("m"), [=](double v) { core::Section n = sec; n.u0 = v; return set(n); });
        num(QStringLiteral("Länge bis"), sec.u1, QStringLiteral("m"), [=](double v) { core::Section n = sec; n.u1 = v; return set(n); });
        num(QStringLiteral("Höhe von (Z)"), sec.z0, QStringLiteral("m"), [=](double v) { core::Section n = sec; n.z0 = v; return set(n); });
        num(QStringLiteral("Höhe bis (Z)"), sec.z1, QStringLiteral("m"), [=](double v) { core::Section n = sec; n.z1 = v; return set(n); });
        num(QStringLiteral("Schnittbreite"), sec.width, QStringLiteral("m"), [=](double v) { core::Section n = sec; n.width = v; return set(n); }, 4, 0.001);
        PF_ROW(le, geo, QStringLiteral("Länge"));
        le.text = QStringLiteral("%1 m").arg(fmtNum(sec.u1 - sec.u0, 3));
        p.props.push_back(le);
    }
    return p;
}

PropertiesPanel::Page PropertiesPanel::coordinateSystemPage(const QString& id) const
{
    Page p;
    p.typeName = QStringLiteral("Koordinatensystem");
    auto& cm = m_ctx.coordinateSystems();
    const core::CoordinateSystem* c = cm.find(id);
    if (!c) {
        PF_ROW(r, QStringLiteral("Allgemein"), QStringLiteral("Hinweis"));
        r.text = QStringLiteral("Das Koordinatensystem ist nicht mehr vorhanden.");
        p.props.push_back(r);
        return p;
    }
    const core::CoordinateSystem cs = *c;
    p.name = cs.name;
    const bool std_ = cm.isStandard(id);
    const QString cat = QStringLiteral("Allgemein");
    PF_ROW(nm, cat, QStringLiteral("Name"));
    nm.kind = Prop::Text;
    nm.text = cs.name;
    if (!std_)
        nm.setText = [this, id](const QString& t) { return !t.trimmed().isEmpty() && m_ctx.coordinateSystems().rename(id, t.trimmed()); };
    p.props.push_back(nm);
    PF_ROW(ki, cat, QStringLiteral("Kennung"));
    ki.text = id + (std_ ? QStringLiteral("  (Standard, nicht änderbar)") : QString());
    p.props.push_back(ki);
    PF_ROW(ak, cat, QStringLiteral("Aktiv"));
    ak.kind = Prop::Check;
    ak.checked = cm.activeId() == id;
    ak.tip = QStringLiteral("Das aktive System gilt für Anzeige, Schnitte und Standardansichten.");
    ak.setCheck = [this, id](bool on) { return on ? m_ctx.coordinateSystems().setActive(id) : m_ctx.coordinateSystems().setActive(core::CoordinateSystemManager::standardId()); };
    p.props.push_back(ak);
    PF_ROW(au, cat, QStringLiteral("Erzeugt"));
    au.text = std_ ? QStringLiteral("Standard (aus dem Einlesen der Standpunkte)") : cs.automatic ? QStringLiteral("automatisch aus den Wänden") : QStringLiteral("von Hand / durch Picken");
    p.props.push_back(au);
    PF_ROW(td, cat, QStringLiteral("Art"));
    td.text = cs.is3D() ? QStringLiteral("3D (geneigt)") : QStringLiteral("2D (um die Hochachse)");
    p.props.push_back(td);

    const QString geo = QStringLiteral("Lage (Projektkoordinaten)");
    auto num = [&](const QString& label, double value, const QString& suffix, std::function<bool(double)> fn) {
        PF_ROW(r, geo, label);
        r.kind = Prop::Number;
        r.value = value;
        r.decimals = 4;
        r.suffix = suffix;
        if (!std_)
            r.setNumber = std::move(fn);
        p.props.push_back(r);
    };
    auto upd = [this, id](core::CoordinateSystem n) { return m_ctx.coordinateSystems().update(id, n.ox, n.oy, n.oz, n.yawDeg, n.pitchDeg, n.rollDeg); };
    num(QStringLiteral("Ursprung X"), cs.ox, QStringLiteral("m"), [=](double v) { auto n = cs; n.ox = v; return upd(n); });
    num(QStringLiteral("Ursprung Y"), cs.oy, QStringLiteral("m"), [=](double v) { auto n = cs; n.oy = v; return upd(n); });
    num(QStringLiteral("Ursprung Z"), cs.oz, QStringLiteral("m"), [=](double v) { auto n = cs; n.oz = v; return upd(n); });
    num(QStringLiteral("Drehung (Richtung der X-Achse)"), cs.yawDeg, QStringLiteral("°"), [=](double v) { auto n = cs; n.yawDeg = v; return upd(n); });
    num(QStringLiteral("Neigung"), cs.pitchDeg, QStringLiteral("°"), [=](double v) { auto n = cs; n.pitchDeg = v; return upd(n); });
    num(QStringLiteral("Rollen"), cs.rollDeg, QStringLiteral("°"), [=](double v) { auto n = cs; n.rollDeg = v; return upd(n); });
    return p;
}

PropertiesPanel::Page PropertiesPanel::cadLinePage(const QString& id) const
{
    Page p;
    p.typeName = QStringLiteral("CAD-Linie");
    auto& cm = m_ctx.cad();
    const core::CadLine* l = cm.find(id);
    if (!l) {
        PF_ROW(r, QStringLiteral("Allgemein"), QStringLiteral("Hinweis"));
        r.text = QStringLiteral("Die Linie ist nicht mehr vorhanden.");
        p.props.push_back(r);
        return p;
    }
    p.name = l->name;
    const QString cat = QStringLiteral("Allgemein");
    PF_ROW(nm, cat, QStringLiteral("Name"));
    nm.kind = Prop::Text;
    nm.text = l->name;
    nm.setText = [this, id](const QString& t) { return !t.trimmed().isEmpty() && m_ctx.cad().setName(id, t.trimmed()); };
    p.props.push_back(nm);
    PF_ROW(ly, cat, QStringLiteral("Layer"));
    ly.kind = Prop::Text;
    ly.text = l->layer;
    ly.setText = [this, id](const QString& t) { return !t.trimmed().isEmpty() && m_ctx.cad().setLayer(id, t.trimmed()); };
    p.props.push_back(ly);
    PF_ROW(cl, cat, QStringLiteral("Geschlossen"));
    cl.kind = Prop::Check;
    cl.checked = l->closed;
    cl.setCheck = [this, id](bool on) { return m_ctx.cad().setClosed(id, on); };
    p.props.push_back(cl);
    PF_ROW(au, cat, QStringLiteral("Entstehung"));
    au.text = l->automatic ? QStringLiteral("automatisch erkannt") : QStringLiteral("von Hand gezeichnet");
    p.props.push_back(au);
    PF_ROW(sc, cat, QStringLiteral("Schnitt"));
    const core::Section* sec = m_ctx.sections().find(l->sectionId);
    sc.text = sec ? sec->name : QStringLiteral("(gelöscht)");
    p.props.push_back(sc);
    const QString geo = QStringLiteral("Geometrie");
    PF_ROW(np, geo, QStringLiteral("Anzahl Punkte"));
    np.text = QString::number(l->pts.size());
    p.props.push_back(np);
    PF_ROW(le, geo, QStringLiteral("Länge"));
    le.text = QStringLiteral("%1 m").arg(fmtNum(core::CadManager::length(*l), 3));
    p.props.push_back(le);
    if (!l->pts.empty()) {
        const auto& a = l->pts.front();
        const auto& b = l->pts.back();
        PF_ROW(s, geo, QStringLiteral("Anfang"));
        s.text = QStringLiteral("%1 / %2 / %3 m").arg(fmtNum(a[0]), fmtNum(a[1]), fmtNum(a[2]));
        p.props.push_back(s);
        PF_ROW(e, geo, QStringLiteral("Ende"));
        e.text = QStringLiteral("%1 / %2 / %3 m").arg(fmtNum(b[0]), fmtNum(b[1]), fmtNum(b[2]));
        p.props.push_back(e);
    }
    return p;
}

PropertiesPanel::Page PropertiesPanel::registrationGroupPage(const QString& id) const
{
    Page p;
    p.typeName = QStringLiteral("Registriergruppe");
    auto& reg = m_ctx.registration();
    const core::RegistrationGroup* g = reg.group(id);
    if (!g) {
        PF_ROW(r, QStringLiteral("Allgemein"), QStringLiteral("Hinweis"));
        r.text = QStringLiteral("Die Gruppe ist nicht mehr vorhanden.");
        p.props.push_back(r);
        return p;
    }
    p.name = g->name;
    PF_ROW(nm, QStringLiteral("Allgemein"), QStringLiteral("Name"));
    nm.kind = Prop::Text;
    nm.text = g->name;
    nm.setText = [this, id](const QString& t) { return !t.trimmed().isEmpty() && m_ctx.registration().renameGroup(id, t.trimmed()); };
    p.props.push_back(nm);
    const QStringList members = reg.members(id);
    PF_ROW(mc, QStringLiteral("Allgemein"), QStringLiteral("Anzahl Scans"));
    mc.text = QString::number(members.size());
    p.props.push_back(mc);
    qint64 pts = 0;
    for (const QString& m : members)
        if (const core::PointCloudDataset* d = m_ctx.data().dataset(m))
            pts += d->pointCount;
    PF_ROW(pp, QStringLiteral("Allgemein"), QStringLiteral("Punkte gesamt"));
    pp.text = fmtInt(pts);
    p.props.push_back(pp);
    PF_ROW(fx, QStringLiteral("Allgemein"), QStringLiteral("Festgehalten"));
    fx.kind = Prop::Check;
    fx.checked = g->fixed;
    fx.setCheck = [this, id](bool on) { m_ctx.registration().setGroupFixed(id, on); return true; };
    p.props.push_back(fx);
    const int unit = m_ctx.settings().intValue(QStringLiteral("registration/angleUnit"));
    if (const core::ITransformModel* model = reg.model(g->transform.modelId)) {
        PF_ROW(mo, QStringLiteral("Gruppentransformation"), QStringLiteral("Transformationsart"));
        mo.text = model->name();
        p.props.push_back(mo);
        const auto defs = model->params();
        core::TransformSpec spec = g->transform;
        spec.params.resize(defs.size(), 0.0);
        for (size_t i = 0; i < defs.size(); ++i) {
            PF_ROW(pr, QStringLiteral("Gruppentransformation"), defs[i].title);
            pr.kind = Prop::Number;
            const double f = defs[i].isAngle ? angleFactor(unit) : 1.0;
            pr.value = spec.params[i] * f;
            pr.decimals = defs[i].isAngle ? 6 : 4;
            pr.suffix = defs[i].isAngle ? (unit == 1 ? QStringLiteral("°") : QStringLiteral("gon")) : defs[i].unit;
            if (!g->fixed)
                pr.setNumber = [this, id, spec, i, f](double v) mutable {
                    spec.params[i] = v / f;
                    return m_ctx.registration().setGroupTransform(id, spec);
                };
            p.props.push_back(pr);
        }
    }
    return p;
}

}  // namespace pc::gui
