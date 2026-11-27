#include <pc/gui/RibbonBar.h>
#include <pc/core/Translation.h>
#include <pc/core/ApplicationContext.h>
#include <QFrame>
#include <QIcon>
#include <QHash>
#include <QHBoxLayout>
#include <QLabel>
#include <QMap>
#include <QMenu>
#include <QAction>
#include <QScrollArea>
#include <QScrollBar>
#include <QWheelEvent>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>

namespace pc::gui {

namespace {

QString tabTitle(const QString& id)
{
    static const QMap<QString, QString> titles = {
        {QStringLiteral("home"), QStringLiteral("Start")},
        {QStringLiteral("view"), QStringLiteral("Ansicht")},
        {QStringLiteral("register"), QStringLiteral("Registrieren")},
        {QStringLiteral("tools"), QStringLiteral("Werkzeuge")},
        {QStringLiteral("points"), QStringLiteral("Punkte")},
        {QStringLiteral("analysis"), QStringLiteral("Analyse")},
        {QStringLiteral("sections"), QStringLiteral("Schnitte")},
    };
    if (titles.contains(id))
        return titles.value(id);
    return id.left(1).toUpper() + id.mid(1);
}

// Lange Titel in zwei Zeilen umbrechen (QToolButton bricht selbst nicht um).
QString wrapTitle(const QString& t)
{
    if (t.size() <= 13 || !t.contains(' '))
        return t;
    int best = -1;
    for (int i = 0; i < t.size(); ++i)
        if (t[i] == ' ' && (best < 0 || qAbs(i - t.size() / 2) < qAbs(best - t.size() / 2)))
            best = i;
    QString r = t;
    r[best] = QChar('\n');
    return r;
}

// Versuch: Reiter "Ansicht" mit Symbolen. Zeile = Befehl, Gruppe, Reihenfolge, gross/klein, Symbol bei gesetztem und bei nicht gesetztem
// Schalter (Ressource :/pc/icons/<Name>.png), kurze Beschriftung. Alles, was hier nicht steht, folgt hinten in seiner alten Gruppe.
struct ViewItem {
    const char* id; const char* group; int order; bool large;
    const char* checkedIcon; const char* uncheckedIcon; const char* label;
};
const ViewItem kViewLayout[] = {
    {"view.stations.toggle", "Darstellung", 20, false, "stations_on", "stations_off", "Standpunkte"},
    {"view.hideHorizontal",  "Darstellung", 21, false, "horizontal_off", "horizontal_on", "Horizontalflächen"},
    {"view.hideNoNormal",    "Darstellung", 22, false, "nonormal_off", "nonormal_on", "Punkte ohne Normale"},
    {"view.clip.all",        "Ausschnitte", 25, true,  "clip_all", "clip_all", "Gesamt"},          // Aufklappknopf, siehe fillClipMenu
    {"view.clip.overview",   "Ausschnitte", 26, true,  "clip_overview_on", "clip_overview_off", "3D Auswahl"},
    {"view.clip.grid",       "Ausschnitte", 27, true,  "clip_grid", "clip_grid", "Rastern"},
    {"view.clip.edit",       "Ausschnitte", 28, true,  "clip_box_on", "clip_box_off", "Begrenzung"},
    {"view.clip.update",     "Ausschnitte", 29, false, "clip_update", "clip_update", "Ausschnitt ändern"},
    {"view.clip.save",       "Ausschnitte", 30, false, "clip_new", "clip_new", "Neuer Ausschnitt"},
    {"view.clip.fromview",   "Ausschnitte", 31, false, "clip_fromview", "clip_fromview", "Ausschnitt aus Ansicht"},
    {"view.zoom.world",      "Ausrichtung/Ausdehnung", 29, true,  "zoom_world", "zoom_world", "Auf World\nzoomen"},
    {"view.dir.px", "Ausrichtung/Ausdehnung", 30, false, "dir_px", "dir_px", "+X (Rechts)"},
    {"view.dir.py", "Ausrichtung/Ausdehnung", 31, false, "dir_py", "dir_py", "+Y (Hinten)"},
    {"view.dir.pz", "Ausrichtung/Ausdehnung", 32, false, "dir_pz", "dir_pz", "+Z (Oben)"},
    {"view.dir.nx", "Ausrichtung/Ausdehnung", 33, false, "dir_nx", "dir_nx", "\u2212X (Links)"},
    {"view.dir.ny", "Ausrichtung/Ausdehnung", 34, false, "dir_ny", "dir_ny", "\u2212Y (Vorne)"},
    {"view.dir.nz", "Ausrichtung/Ausdehnung", 35, false, "dir_nz", "dir_nz", "\u2212Z (Unten)"},
    {"view.rebuild",         "Ansicht", 40, true,  "regen", "regen", "Regenerieren"},
    {"view.projection",      "Ansicht", 41, true,  "proj_parallel", "proj_central", "Zentral-/\nParallel"},
    {"view.turntable",       "Ansicht", 42, false, "rot_z", "rot_free", "Rotation"},
    {"view.axes.toggle",     "Ansicht", 43, false, "axes_on", "axes_off", "Koordinatenkreuz"},
    {"view.horizon.toggle",  "Ansicht", 44, false, "grid_on", "grid_off", "Koordinatengitter"},
};

const ViewItem* viewItem(const QString& id)
{
    for (const ViewItem& v : kViewLayout)
        if (id == QLatin1String(v.id))
            return &v;
    return nullptr;
}

// Farbmodi als Aufklappknopf: Befehl, Symbol, Kurzname, Reihenfolge.
struct ColorItem { const char* id; const char* icon; const char* label; int order; };
const ColorItem kColorLayout[] = {
    {"view.color.rgb", "color_rgb", "RGB", 10},
    {"view.color.intensity", "color_intensity", "Intensität", 11},
    {"view.color.height", "color_height", "Höhenfarben", 12},
    {"view.color.normal", "color_normal", "Normale", 13},
    {"view.color.reflectance", "color_reflectance", "Reflektivität", 14},
    {"view.color.class", "color_class", "Klassen", 15},
    {"view.color.station", "color_scans", "Scans", 16},        // Farbe je Scannerstandpunkt
};

const ColorItem* colorItem(const QString& id)
{
    for (const ColorItem& c : kColorLayout)
        if (id == QLatin1String(c.id))
            return &c;
    return nullptr;
}

QIcon rsIcon(const char* name)
{
    static QHash<QByteArray, QIcon> cache;
    const QByteArray key(name);
    auto it = cache.find(key);
    if (it == cache.end())
        it = cache.insert(key, QIcon(QStringLiteral(":/pc/icons/") + QString::fromLatin1(name) + QStringLiteral(".png")));
    return it.value();
}

// Mausrad ueber dem Reiter verschiebt ihn waagerecht (nur wenn er breiter als das Fenster ist).
class WheelToHorizontal : public QObject {
public:
    explicit WheelToHorizontal(QScrollArea* a) : QObject(a), m_area(a) {}
protected:
    bool eventFilter(QObject* o, QEvent* e) override
    {
        if (e->type() == QEvent::Wheel) {
            auto* w = static_cast<QWheelEvent*>(e);
            QScrollBar* bar = m_area->horizontalScrollBar();
            if (bar && bar->maximum() > 0) {
                const int d = w->angleDelta().y() != 0 ? w->angleDelta().y() : w->angleDelta().x();
                bar->setValue(bar->value() - d);
                return true;
            }
        }
        return QObject::eventFilter(o, e);
    }
private:
    QScrollArea* m_area;
};

}  // namespace

RibbonBar::RibbonBar(core::ApplicationContext& ctx, QWidget* parent)
    : QTabWidget(parent), m_ctx(ctx)
{
    setDocumentMode(true);
    setFixedHeight(130);               // Platz fuer die schmale Bildlaufleiste, falls das Fenster schmaler als der Reiter ist
    setUsesScrollButtons(true);
    // Pfeil nach unten rechts neben den Reitern: zeigt die Befehle, die bei dieser Fensterbreite nicht in die Leiste passen.
    m_more = new QToolButton(this);
    m_more->setText(QStringLiteral("»  ▾"));
    m_more->setToolTip(core::uiText(QStringLiteral("Weitere Befehle dieses Reiters (die in der Leiste nicht sichtbar sind)")));
    m_more->setAutoRaise(true);
    m_more->setPopupMode(QToolButton::InstantPopup);
    m_moreMenu = new QMenu(m_more);
    m_more->setMenu(m_moreMenu);
    connect(m_moreMenu, &QMenu::aboutToShow, this, [this] { fillMoreMenu(); });
    setCornerWidget(m_more, Qt::TopRightCorner);
    connect(&m_ctx.views(), &core::ViewManager::changed, this, [this] { updateStates(); });
    connect(&m_ctx.views(), &core::ViewManager::editingChanged, this, [this] { updateStates(); });   // Ausschnitt-Knopf folgt der Auswahl
}

void RibbonBar::rebuild()
{
    const int keepTab = currentIndex();
    while (count() > 0) {              // QTabWidget::clear() loescht die Seiten nicht
        QWidget* page = widget(0);
        removeTab(0);
        page->deleteLater();           // nicht sofort: der Aufbau kann aus dem Klick einer dieser Schaltflaechen heraus laufen
    }
    m_buttons.clear();
    m_iconButtons.clear();
    m_dropdowns.clear();

    auto commands = m_ctx.commands().all();
    commands.erase(std::remove_if(commands.begin(), commands.end(),
                                  [](const core::CommandDescriptor& c) {
                                      return c.ribbonTab.isEmpty() || c.ribbonGroup.isEmpty();
                                  }),
                   commands.end());
    const bool icons = m_ctx.settings().boolValue(QStringLiteral("ui/ribbonIcons"));
    if (icons) {                                // Versuch: Reiter "Ansicht" nach dem Vorbild mit Symbolen anordnen
        for (auto& c : commands) {
            if (c.ribbonTab != QLatin1String("view"))
                continue;
            if (const ViewItem* v = viewItem(c.id)) {
                c.ribbonGroup = QString::fromUtf8(v->group);
                c.order = v->order;
            } else if (const ColorItem* ci = colorItem(c.id)) {
                c.ribbonGroup = QStringLiteral("Darstellung");
                c.order = ci->order;
            } else {
                c.order += 1000;                // Rest hinten anhaengen
            }
        }
    }
    std::stable_sort(commands.begin(), commands.end(),
                     [](const core::CommandDescriptor& a, const core::CommandDescriptor& b) {
                         return a.order != b.order ? a.order < b.order : a.id < b.id;
                     });

    // Reiter: feste Reihenfolge fuer bekannte, danach in der Reihenfolge des ersten Befehls.
    QStringList tabs;
    for (const QString& t : {QStringLiteral("home"), QStringLiteral("view"), QStringLiteral("points")})
        for (const auto& c : commands)
            if (c.ribbonTab == t) { tabs << t; break; }
    for (const auto& c : commands)
        if (!tabs.contains(c.ribbonTab))
            tabs << c.ribbonTab;
    {   // Reihenfolge der Reiter nach Wunsch des Benutzers (die übrigen folgen)
        QStringList custom;
        for (const auto& s : m_ctx.commands().ui().tabOrder) {
            const QString q = QString::fromStdString(s);
            if (tabs.contains(q) && !custom.contains(q))
                custom << q;
        }
        if (!custom.isEmpty()) {
            for (const QString& t : tabs)
                if (!custom.contains(t))
                    custom << t;
            tabs = custom;
        }
    }

    for (const QString& tab : tabs) {
        auto* page = new QWidget;
        auto* row = new QHBoxLayout(page);
        row->setContentsMargins(6, 4, 6, 2);
        row->setSpacing(4);

        QStringList groups;
        for (const auto& c : commands)
            if (c.ribbonTab == tab && !groups.contains(c.ribbonGroup))
                groups << c.ribbonGroup;

        for (int gi = 0; gi < groups.size(); ++gi) {
            auto* box = new QWidget;
            auto* col = new QVBoxLayout(box);
            col->setContentsMargins(4, 0, 4, 0);
            col->setSpacing(2);
            auto* buttons = new QHBoxLayout;
            buttons->setSpacing(2);

            auto makeButton = [&](const core::CommandDescriptor& c) {
                auto* b = new QToolButton;
                b->setText(wrapTitle(core::uiText(c.title)));
                b->setToolButtonStyle(Qt::ToolButtonTextOnly);
                b->setAutoRaise(true);
                b->setMinimumSize(76, 54);
                if (c.isChecked)
                    b->setCheckable(true);              // Schalter: gedrueckt = aktiv
                QString tip = core::uiText(c.tooltip.isEmpty() ? c.title : c.tooltip);
                if (!c.shortcut.isEmpty())
                    tip += QStringLiteral(" (%1)").arg(c.shortcut);
                b->setToolTip(tip);
                const QString id = c.id;
                connect(b, &QToolButton::clicked, this, [this, id] {
                    m_ctx.commands().execute(id, m_ctx);
                    updateStates();
                });
                m_buttons.append({b, id});
                return b;
            };

            QVBoxLayout* smallCol = nullptr;            // kleine Knoepfe stehen zu dritt untereinander
            int smallCount = 0;
            bool dropdownDone = false;
            for (const auto& c : commands) {
                if (c.ribbonTab != tab || c.ribbonGroup != groups[gi])
                    continue;
                const ViewItem* vi = icons ? viewItem(c.id) : nullptr;
                const ColorItem* ci = icons ? colorItem(c.id) : nullptr;
                if (vi && c.id == QLatin1String("view.clip.all")) {     // Gesamt/Ausschnitte als Aufklappknopf
                    smallCol = nullptr;
                    auto* b = new QToolButton;
                    b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
                    b->setIconSize(QSize(32, 32));
                    b->setAutoRaise(true);
                    b->setMinimumSize(76, 62);
                    b->setPopupMode(QToolButton::InstantPopup);
                    b->setStyleSheet(QStringLiteral("QToolButton::menu-indicator { image: none; }"));
                    b->setToolTip(core::uiText(QStringLiteral("Gesamt oder einen gespeicherten Ausschnitt anzeigen")));
                    auto* menu = new QMenu(b);
                    connect(menu, &QMenu::aboutToShow, this, [this] { fillClipMenu(); });
                    b->setMenu(menu);
                    m_clipButton = b;
                    m_clipMenu = menu;
                    buttons->addWidget(b);
                    continue;
                }
                if (ci) {                               // alle Farbmodi: ein Aufklappknopf an der Stelle des ersten
                    if (dropdownDone)
                        continue;
                    dropdownDone = true;
                    smallCol = nullptr;
                    auto* b = new QToolButton;
                    b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
                    b->setIconSize(QSize(32, 32));
                    b->setAutoRaise(true);
                    b->setMinimumSize(76, 62);
                    b->setPopupMode(QToolButton::InstantPopup);
                    b->setStyleSheet(QStringLiteral("QToolButton::menu-indicator { image: none; }"));
                    b->setToolTip(core::uiText(QStringLiteral("Farbmodus: wie die Punkte eingefärbt werden")));
                    auto* menu = new QMenu(b);
                    QStringList ids;
                    for (const auto& m : commands) {
                        const ColorItem* mi = m.ribbonTab == tab ? colorItem(m.id) : nullptr;
                        if (!mi)
                            continue;
                        ids << m.id;
                        QAction* a = menu->addAction(rsIcon(mi->icon), core::uiText(QString::fromUtf8(mi->label)));
                        a->setCheckable(true);
                        a->setData(m.id);
                        a->setToolTip(core::uiText(m.tooltip.isEmpty() ? m.title : m.tooltip));
                        const QString id = m.id;
                        connect(a, &QAction::triggered, this, [this, id] {
                            m_ctx.commands().execute(id, m_ctx);
                            updateStates();
                        });
                    }
                    connect(menu, &QMenu::aboutToShow, this, [this] { updateStates(); });
                    b->setMenu(menu);
                    buttons->addWidget(b);
                    m_dropdowns.append({b, ids});
                    continue;
                }
                if (!vi) {                              // ohne Symbol: wie bisher
                    smallCol = nullptr;
                    buttons->addWidget(makeButton(c));
                    continue;
                }
                QToolButton* b = makeButton(c);
                b->setText(core::uiText(QString::fromUtf8(vi->label)));
                b->setIcon(rsIcon(vi->uncheckedIcon));
                m_iconButtons.append({b, c.id, QString::fromLatin1(vi->checkedIcon), QString::fromLatin1(vi->uncheckedIcon)});
                if (vi->large) {
                    smallCol = nullptr;
                    b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
                    b->setIconSize(QSize(32, 32));
                    b->setMinimumSize(76, 62);
                    buttons->addWidget(b);
                } else {
                    if (!smallCol || smallCount >= 3) {
                        smallCol = new QVBoxLayout;
                        smallCol->setSpacing(0);
                        smallCol->setAlignment(Qt::AlignTop);
                        buttons->addLayout(smallCol);
                        smallCount = 0;
                    }
                    b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
                    b->setIconSize(QSize(18, 18));
                    b->setMinimumSize(0, 24);
                    b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
                    smallCol->addWidget(b);
                    ++smallCount;
                }
            }
            col->addLayout(buttons, 1);

            auto* label = new QLabel(core::uiText(groups[gi]));
            label->setAlignment(Qt::AlignHCenter);
            label->setStyleSheet(QStringLiteral("color: gray; font-size: 9pt;"));
            col->addWidget(label);
            row->addWidget(box);

            auto* sep = new QFrame;
            sep->setFrameShape(QFrame::VLine);
            sep->setFrameShadow(QFrame::Sunken);
            row->addWidget(sep);
        }
        row->addStretch(1);
        const auto& titles = m_ctx.commands().ui().tabTitles;
        const auto custom = titles.find(tab.toStdString());
        // Der Reiter darf breiter sein als das Fenster (viele Befehle): waagerechte Bildlaufleiste statt riesiger Mindestbreite.
        auto* scroll = new QScrollArea;
        scroll->setWidget(page);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scroll->horizontalScrollBar()->setStyleSheet(QStringLiteral("QScrollBar:horizontal { height: 10px; }"));
        scroll->viewport()->installEventFilter(new WheelToHorizontal(scroll));
        scroll->setMinimumWidth(0);
        addTab(scroll, custom != titles.end() ? QString::fromStdString(custom->second) : core::uiText(tabTitle(tab)));
    }
    if (keepTab > 0 && keepTab < count())
        setCurrentIndex(keepTab);
    updateStates();
}

// Gesamt und die gespeicherten Ausschnitte: Gruppen als Untermenue (mit "Alle anzeigen"), Ausschnitte ohne Gruppe darunter.
void RibbonBar::fillClipMenu()
{
    if (!m_clipMenu)
        return;
    auto& vm = m_ctx.views();
    m_clipMenu->clear();
    QAction* all = m_clipMenu->addAction(rsIcon("clip_all"), core::uiText(QStringLiteral("Gesamt")));
    all->setCheckable(true);
    all->setChecked(!vm.clipActive());
    connect(all, &QAction::triggered, this, [this] {
        m_ctx.commands().execute(QStringLiteral("view.clip.all"), m_ctx);
        updateStates();
    });
    m_clipMenu->addSection(core::uiText(QStringLiteral("Gespeicherte Ausschnitte")) + QStringLiteral(" (%1)").arg(vm.views().size()));
    auto addView = [&](QMenu* menu, const core::SavedView& v) {
        QAction* a = menu->addAction(rsIcon("clip_view"), v.name);
        a->setCheckable(true);
        a->setChecked(vm.isActive(v.id));
        const QString id = v.id;
        connect(a, &QAction::triggered, this, [this, id] {
            m_ctx.views().activate(id);
            updateStates();
        });
    };
    for (const core::ViewGroup& g : vm.groups()) {
        QMenu* sub = m_clipMenu->addMenu(rsIcon("clip_view"), g.name);
        const std::vector<QString> ids = vm.viewsOfGroup(g.id);
        QAction* allOf = sub->addAction(core::uiText(QStringLiteral("Alle der Gruppe anzeigen")));
        allOf->setEnabled(!ids.empty());
        connect(allOf, &QAction::triggered, this, [this, ids] {
            if (ids.empty())
                return;
            m_ctx.views().activate(ids.front());
            m_ctx.views().setActive(ids, true);
            updateStates();
        });
        sub->addSeparator();
        for (const core::SavedView& v : vm.views())
            if (v.groupId == g.id)
                addView(sub, v);
    }
    for (const core::SavedView& v : vm.views())
        if (v.groupId.isEmpty())
            addView(m_clipMenu, v);
    if (vm.views().empty())
        m_clipMenu->addAction(core::uiText(QStringLiteral("(noch keine Ausschnitte)")))->setEnabled(false);
}

void RibbonBar::fillMoreMenu()
{
    m_moreMenu->clear();
    QWidget* cur = currentWidget();
    auto* sa = qobject_cast<QScrollArea*>(cur);
    int hidden = 0;
    QString lastGroup;
    for (const auto& entry : m_buttons) {
        QToolButton* b = entry.first;
        if (!cur || !cur->isAncestorOf(b))
            continue;
        bool clipped = false;
        if (sa && sa->widget() && sa->horizontalScrollBar()) {
            const int x0 = b->mapTo(sa->widget(), QPoint(0, 0)).x();
            const int vs = sa->horizontalScrollBar()->value(), vw = sa->viewport()->width();
            clipped = x0 + b->width() > vs + vw + 1 || x0 < vs - 1;
        }
        if (!clipped)
            continue;
        const core::CommandDescriptor* c = m_ctx.commands().find(entry.second);
        if (!c)
            continue;
        if (c->ribbonGroup != lastGroup) {
            lastGroup = c->ribbonGroup;
            m_moreMenu->addSection(core::uiText(lastGroup));
        }
        const QString id = entry.second;
        QAction* a = m_moreMenu->addAction(core::uiText(c->title).replace(QLatin1Char('\n'), QLatin1Char(' ')));
        a->setToolTip(core::uiText(c->tooltip.isEmpty() ? c->title : c->tooltip));
        a->setEnabled(!c->isEnabled || c->isEnabled(m_ctx));
        if (c->isChecked) {
            a->setCheckable(true);
            a->setChecked(c->isChecked(m_ctx));
        }
        connect(a, &QAction::triggered, this, [this, id] {
            m_ctx.commands().execute(id, m_ctx);
            updateStates();
        });
        ++hidden;
    }
    if (hidden == 0)
        m_moreMenu->addAction(core::uiText(QStringLiteral("Alle Befehle dieses Reiters sind sichtbar")))->setEnabled(false);
}

void RibbonBar::updateStates()
{
    for (const IconButton& ib : m_iconButtons) {            // Symbol folgt dem Schaltzustand (ein/aus)
        const core::CommandDescriptor* c = m_ctx.commands().find(ib.id);
        if (c && c->isChecked)
            ib.button->setIcon(rsIcon((c->isChecked(m_ctx) ? ib.checkedIcon : ib.uncheckedIcon).toLatin1().constData()));
    }
    for (const Dropdown& d : m_dropdowns) {                 // Aufklappknopf zeigt den gewaehlten Farbmodus
        for (QAction* a : d.button->menu()->actions()) {
            const core::CommandDescriptor* c = m_ctx.commands().find(a->data().toString());
            const bool on = c && c->isChecked && c->isChecked(m_ctx);
            a->setChecked(on);
            if (on) {
                d.button->setIcon(a->icon());
                d.button->setText(a->text() + QStringLiteral(" \u25BE"));
            }
        }
    }
    if (m_clipButton) {                                     // Text und Symbol: Gesamt, ein Ausschnitt oder "n Ausschnitte"
        const auto& vm = m_ctx.views();
        QString text = core::uiText(QStringLiteral("Gesamt"));
        const char* icon = "clip_all";
        if (vm.clipActive()) {
            icon = "clip_view";
            if (vm.multi()) {
                text = QStringLiteral("%1 %2").arg(vm.regions().size()).arg(core::uiText(QStringLiteral("Ausschnitte")));
            } else {
                text = core::uiText(QStringLiteral("Ausschnitt"));
                for (const core::SavedView& v : vm.views())
                    if (vm.isActive(v.id))
                        text = v.name;
            }
        }
        m_clipButton->setText(wrapTitle(text) + QStringLiteral("\n\u25BE"));
        m_clipButton->setIcon(rsIcon(icon));
    }
    for (const auto& entry : m_buttons) {
        const core::CommandDescriptor* c = m_ctx.commands().find(entry.second);
        const bool enabled = c && (!c->isEnabled || c->isEnabled(m_ctx));
        entry.first->setEnabled(enabled);
        if (c && c->isChecked) {
            QSignalBlocker block(entry.first);
            entry.first->setChecked(c->isChecked(m_ctx));
        }
    }
}

}  // namespace pc::gui
