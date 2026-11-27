#include <pc/gui/DockSideBars.h>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif
#include <QAction>
#include <QPointer>
#include <QStringList>
#include <QApplication>
#include <QCursor>
#include <QTimer>
#include <algorithm>
#include <QDockWidget>
#include <QMouseEvent>
#include <QFont>
#include <QIcon>
#include <QMainWindow>
#include <QPainter>
#include <QPixmap>
#include <QSettings>
#include <QToolBar>
#include <QToolButton>
#include <QAbstractButton>
#include <QEvent>
#include <QFrame>

namespace pc::gui {

namespace {

// Einfaches Symbol aus den Anfangsbuchstaben des Titels (abgerundetes Feld), bis es eigene Symbole gibt.
QIcon letterIcon(const QString& title, const QColor& color)
{
    QString letters;
    for (const QString& w : title.split(QLatin1Char(' '), Qt::SkipEmptyParts))
        if (letters.size() < 2)
            letters += w.at(0).toUpper();
    if (letters.isEmpty())
        letters = QStringLiteral("?");
    QPixmap pm(48, 48);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(color);
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(QRectF(4, 4, 40, 40), 8, 8);
    p.setPen(Qt::white);
    QFont f = p.font();
    f.setBold(true);
    f.setPixelSize(letters.size() > 1 ? 20 : 26);
    p.setFont(f);
    p.drawText(QRectF(4, 4, 40, 40), Qt::AlignCenter, letters);
    return QIcon(pm);
}

bool leftButtonDown()
{
#ifdef Q_OS_WIN
    return (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
#else
    return QApplication::mouseButtons() & Qt::LeftButton;
#endif
}

const char* kBarStyle = "QToolBar { background: #3b4a5e; border: none; spacing: 6px; padding: 4px 2px; }"
                        "QToolButton { border: none; border-radius: 6px; padding: 2px; }"
                        "QToolButton:hover { background: #55698a; }"
                        "QToolButton:checked { background: #6b83ad; }";
const char* kBarStyleHot = "QToolBar { background: #2f7de1; border: none; spacing: 6px; padding: 4px 2px; }"
                           "QToolButton { border: none; border-radius: 6px; padding: 2px; }"
                           "QToolButton:hover { background: #55698a; }"
                           "QToolButton:checked { background: #6b83ad; }";

QToolBar* makeBar(QMainWindow* win, const QString& objectName, Qt::ToolBarArea area)
{
    auto* bar = new QToolBar(objectName, win);
    bar->setObjectName(objectName);
    bar->setMovable(false);
    bar->setFloatable(false);
    bar->setOrientation(Qt::Vertical);
    bar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    bar->setIconSize(QSize(28, 28));
    bar->setAllowedAreas(area);
    bar->setContextMenuPolicy(Qt::DefaultContextMenu);
    // Eine leere Leiste waere sonst unsichtbar: deutlich abgesetzter Streifen (auch als Ablageflaeche)
    bar->setStyleSheet(QLatin1String(kBarStyle));
    win->addToolBar(area, bar);
    bar->hide();
    return bar;
}

}  // namespace

DockSideBars::DockSideBars(QMainWindow* window) : QObject(window), m_win(window)
{
    m_left = makeBar(window, QStringLiteral("DockSideBarLeft"), Qt::LeftToolBarArea);
    m_right = makeBar(window, QStringLiteral("DockSideBarRight"), Qt::RightToolBarArea);
    // Die Leisten bleiben sichtbar (auch leer), damit man Fenster darauf ablegen kann.
    for (QToolBar* b : {m_left, m_right}) {
        b->setMinimumWidth(30);
        b->setToolTip(QStringLiteral("Fenster hier ablegen, um es in die Leiste einzureihen"));
        b->show();
    }
    m_poll = new QTimer(this);
    m_poll->setInterval(40);
    connect(m_poll, &QTimer::timeout, this, [this] { poll(); });
    m_poll->start();
}

int DockSideBars::barAt(const QPoint& g) const
{
    const int tol = 8;
    if (m_left->rect().adjusted(-tol, 0, tol, 0).contains(m_left->mapFromGlobal(g)))
        return 1;
    if (m_right->rect().adjusted(-tol, 0, tol, 0).contains(m_right->mapFromGlobal(g)))
        return 2;
    return 0;
}

// Qt legt ein Fenster, das ueber einer Werkzeugleiste losgelassen wird, nicht an: es bleibt schweben. Deshalb beobachten wir
// schwebende Fenster, die an der Titelleiste gegriffen werden, und docken sie beim Loslassen ueber einer Leiste selbst an
// (und heften sie an). Unter Windows verschiebt das System schwebende Fenster in einer eigenen Schleife, in der Qt keine
// Mausereignisse bekommt; deshalb wird die Taste ueber GetAsyncKeyState abgefragt.
// Angeheftetes, sichtbares Fenster (Ausklappfenster) unter dem Zeiger, ausser "except".
QDockWidget* DockSideBars::pinnedAt(const QPoint& g, QDockWidget* except) const
{
    for (auto it = m_primary.begin(); it != m_primary.end(); ++it) {
        QDockWidget* k = it.key();
        if (k == except || !k->isVisible())
            continue;
        const QRect r = k->isFloating() ? k->frameGeometry() : QRect(k->mapToGlobal(QPoint(0, 0)), k->size());
        if (r.contains(g))
            return k;
    }
    return nullptr;
}

// Qt legt ein Fenster, das ueber einer Werkzeugleiste losgelassen wird, nicht an: es bleibt schweben. Deshalb beobachten wir
// schwebende Fenster, die an der Titelleiste gegriffen werden, und werten das Loslassen selbst aus. Unter Windows verschiebt das
// System schwebende Fenster in einer eigenen Schleife, in der Qt keine Mausereignisse bekommt; deshalb wird die Taste ueber
// GetAsyncKeyState abgefragt.
void DockSideBars::poll()
{
    const bool down = leftButtonDown();
    const QPoint cur = QCursor::pos();
    if (down && !m_gripped) {
        for (QDockWidget* d : m_known)
            if (d->isFloating() && d->isVisible()) {
                const QRect fr = d->frameGeometry();
                if (QRect(fr.left(), fr.top(), fr.width(), 48).contains(cur)) {      // Titelleiste
                    m_gripped = d;
                    m_gripStart = cur;
                    break;
                }
            }
    }
    // Ziel waehrend des Ziehens merken: nach dem Loslassen hat Qt das Fenster evtl. schon angedockt und das Layout veraendert.
    if (down && m_gripped && m_gripped->isFloating()) {
        m_lastAt = barAt(cur);
        m_lastTarget = pinnedAt(cur, m_gripped);
        if (m_lastTarget) {
            const QRect tr = m_lastTarget->isFloating() ? m_lastTarget->frameGeometry()
                                                        : QRect(m_lastTarget->mapToGlobal(QPoint(0, 0)), m_lastTarget->size());
            m_lastUpper = cur.y() < tr.center().y();
        }
    }
    const int bar = (down && m_gripped && m_gripped->isFloating()) ? barAt(cur) : 0;
    if (bar != m_hot) {                                     // Ablageziel hervorheben
        m_hot = bar;
        m_left->setStyleSheet(QLatin1String(bar == 1 ? kBarStyleHot : kBarStyle));
        m_right->setStyleSheet(QLatin1String(bar == 2 ? kBarStyleHot : kBarStyle));
    }
    if (down || !m_gripped)
        return;
    // Maus losgelassen
    QDockWidget* d = m_gripped;
    m_gripped = nullptr;
    const bool moved = (cur - m_gripStart).manhattanLength() > 12;
    const int at = m_lastAt;
    QDockWidget* target = m_lastTarget;
    const bool upper = m_lastUpper;
    m_lastAt = 0;
    m_lastTarget = nullptr;
    if (at != 0) {
        // Auf eine Leiste abgelegt: eigener Eintrag. Das Fenster klappt nur auf Klick aus und teilt die Ansicht nicht (wie angeheftete
        // Paletten in AutoCAD).
        const bool left = at == 1;
        const bool wasPinned = m_primary.contains(d);
        if (wasPinned)
            unpin(d);
        pinOwn(d, left);
        for (auto it = m_primary.begin(); it != m_primary.end(); ++it)      // andere Eintraege dieser Seite ausblenden (Umschalten)
            if (it.value() != d && m_left_.value(it.value(), false) == left && it.key()->isVisible())
                it.key()->hide();
        layoutGroup(d);                                     // sofort einblenden, mit den anderen Fenstern der Seite gestapelt
        return;
    }
    if (!moved)
        return;                                             // nur angeklickt
    if (QDockWidget* t = target) {
        // Auf einem angehefteten Fenster abgelegt: zu dessen Eintrag nehmen und uebereinander anordnen.
        if (m_primary.value(t) != m_primary.value(d, nullptr)) {
            if (m_primary.contains(d))
                unpin(d);
            QDockWidget* P = m_primary.value(t);
            joinGroup(d, P);
            m_order[P].removeAll(d);
            const int ti = std::max(0, static_cast<int>(m_order[P].indexOf(t)));
            m_order[P].insert(upper ? ti : ti + 1, d);
            layoutGroup(P);
        }
        return;
    }
    if (m_primary.contains(d))
        unpin(d);                                           // aus dem Rand herausgezogen: Eintrag entfaellt
}

void DockSideBars::ensureVisible()
{
    m_win->addToolBar(Qt::LeftToolBarArea, m_left);
    m_win->addToolBar(Qt::RightToolBarArea, m_right);
    for (QToolBar* b : {m_left, m_right}) {
        b->setOrientation(Qt::Vertical);
        b->setMinimumWidth(30);
        b->show();
    }
}

void DockSideBars::add(QDockWidget* dock)
{
    if (!dock || m_known.contains(dock))
        return;
    m_known.append(dock);
    connect(dock, &QDockWidget::visibilityChanged, this, [this, dock] {
        if (m_primary.contains(dock))
            refreshAction(m_primary.value(dock));
    });
    connect(dock, &QDockWidget::windowTitleChanged, this, [this, dock] {
        if (m_primary.contains(dock))
            refreshAction(m_primary.value(dock));
    });
    connect(dock, &QObject::destroyed, this, [this, dock] { remove(dock); });
}

void DockSideBars::ensureOwn(QDockWidget* dock)
{
    if (m_actions.contains(dock))
        return;
    auto* act = new QAction(this);
    act->setCheckable(true);
    m_actions.insert(dock, act);
    m_primary[dock] = dock;
    connect(act, &QAction::triggered, this, [this, dock] { toggle(dock); });
    place(dock, m_left_.value(dock, false));
    refreshAction(dock);
}

void DockSideBars::dropOwn(QDockWidget* dock)
{
    QAction* a = m_actions.take(dock);
    if (!a)
        return;
    m_left->removeAction(a);
    m_right->removeAction(a);
    a->deleteLater();
}

QList<QDockWidget*> DockSideBars::members(QDockWidget* primary) const
{
    QList<QDockWidget*> out;
    for (auto it = m_primary.begin(); it != m_primary.end(); ++it)
        if (it.value() == primary)
            out.append(it.key());
    return out;
}

void DockSideBars::refreshAction(QDockWidget* primary)
{
    QAction* a = m_actions.value(primary);
    if (!a)
        return;
    bool any = false;
    QStringList titles;
    for (QDockWidget* d : members(primary)) {
        any = any || d->isVisible();
        titles << d->windowTitle();
    }
    a->setChecked(any);
    a->setText(primary->windowTitle());
    a->setToolTip(titles.join(QStringLiteral(" + ")));
    a->setIcon(letterIcon(primary->windowTitle(), QColor(70, 100, 150)));
}

void DockSideBars::remove(QDockWidget* dock)
{
    unpin(dock);
    m_known.removeAll(dock);
    if (m_gripped == dock)
        m_gripped = nullptr;
    m_left_.remove(dock);
}

void DockSideBars::place(QDockWidget* dock, bool left)
{
    QAction* a = m_actions.value(dock);
    if (!a)
        return;
    m_left_[dock] = left;
    QToolBar* to = left ? m_left : m_right;
    QToolBar* from = left ? m_right : m_left;
    from->removeAction(a);
    if (!to->actions().contains(a))
        to->addAction(a);
    if (QWidget* w = to->widgetForAction(a))
        w->installEventFilter(this);                          // fuer das Umsortieren per Ziehen
}

void DockSideBars::pinOwn(QDockWidget* dock, bool left)
{
    unpin(dock);
    m_left_[dock] = left;
    ensureOwn(dock);
    savePins();
}

void DockSideBars::joinGroup(QDockWidget* dock, QDockWidget* primary)
{
    unpin(dock);
    m_primary[dock] = primary;
    refreshAction(primary);
    savePins();
}

// Fenster aus der Leiste nehmen. War es der Eintrag einer Gruppe, uebernimmt ein anderes Mitglied den Eintrag.
void DockSideBars::unpin(QDockWidget* dock)
{
    if (!m_primary.contains(dock))
        return;
    QDockWidget* p = m_primary.value(dock);
    m_primary.remove(dock);
    if (p == dock) {
        const bool left = m_left_.value(dock, false);
        QDockWidget* np = nullptr;
        for (QDockWidget* o : members(dock)) {
            if (!np)
                np = o;
            m_primary[o] = np;
        }
        dropOwn(dock);
        QList<QDockWidget*> ord = m_order.take(dock);
        ord.removeAll(dock);
        if (np) {
            m_order[np] = ord;
            m_left_[np] = left;
            ensureOwn(np);
        }
    } else {
        refreshAction(p);
    }
    savePins();
}

void DockSideBars::restorePins()
{
    QSettings qs("PointForge", "PointForge");
    const QStringList list = qs.value("ui/sidebarPins").toStringList();
    auto find = [this](const QString& name) -> QDockWidget* {
        for (QDockWidget* d : m_known)
            if (d->objectName() == name)
                return d;
        return nullptr;
    };
    for (const QString& e : list) {                          // Name|links/rechts|Primaerfenster
        const QStringList f = e.split(QLatin1Char('|'));
        if (f.size() != 3)
            continue;
        QDockWidget* d = find(f[0]);
        QDockWidget* p = find(f[2]);
        if (!d || !p || m_primary.contains(d))
            continue;
        if (d == p) {
            m_left_[d] = f[1] == QLatin1String("l");
            ensureOwn(d);
        }
    }
    for (const QString& e : list) {
        const QStringList f = e.split(QLatin1Char('|'));
        if (f.size() != 3 || f[0] == f[2])
            continue;
        QDockWidget* d = find(f[0]);
        QDockWidget* p = find(f[2]);
        if (d && p && !m_primary.contains(d) && m_primary.contains(p)) {
            m_primary[d] = m_primary.value(p);
            refreshAction(m_primary.value(p));
        }
    }
}

QStringList DockSideBars::pinList() const
{
    // Reihenfolge wie in den Leisten (von oben nach unten, links vor rechts); Gruppenmitglieder nach ihrem Eintrag
    QStringList list;
    auto line = [this](QDockWidget* d, QDockWidget* primary) {
        return QStringLiteral("%1|%2|%3").arg(d->objectName(), m_left_.value(primary, false) ? QStringLiteral("l") : QStringLiteral("r"),
                                              primary->objectName());
    };
    QList<QDockWidget*> done;
    for (const QToolBar* bar : {m_left, m_right})
        for (QAction* a : bar->actions())
            for (auto it = m_actions.begin(); it != m_actions.end(); ++it) {
                if (it.value() != a)
                    continue;
                QDockWidget* primary = it.key();
                list << line(primary, primary);
                done << primary;
                QList<QDockWidget*> rest = members(primary);
                rest.removeAll(primary);
                const QList<QDockWidget*> ord = m_order.value(primary);
                std::stable_sort(rest.begin(), rest.end(), [&ord](QDockWidget* x, QDockWidget* y) {
                    const int ix = ord.indexOf(x), iy = ord.indexOf(y);
                    return (ix < 0 ? 1 << 20 : ix) < (iy < 0 ? 1 << 20 : iy);
                });
                for (QDockWidget* d : rest) {
                    list << line(d, primary);
                    done << d;
                }
            }
    for (auto it = m_primary.begin(); it != m_primary.end(); ++it)          // Sicherheitsnetz: was nicht in einer Leiste lag
        if (!done.contains(it.key()))
            list << line(it.key(), it.value());
    return list;
}

void DockSideBars::savePins() const
{
    QSettings("PointForge", "PointForge").setValue("ui/sidebarPins", pinList());
}

void DockSideBars::applyPinList(const QStringList& list)
{
    for (QDockWidget* d : m_known)
        unpin(d);
    QSettings("PointForge", "PointForge").setValue("ui/sidebarPins", list);
    restorePins();
}

void DockSideBars::layoutGroup(QDockWidget* primary)
{
    QList<QDockWidget*> list = m_order.value(primary);
    const QList<QDockWidget*> mem = members(primary);
    for (int i = list.size() - 1; i >= 0; --i)
        if (!mem.contains(list[i]))
            list.removeAt(i);
    for (QDockWidget* d : mem)
        if (!list.contains(d))
            list.append(d);
    if (list.isEmpty())
        return;
    m_order[primary] = list;
    const bool left = m_left_.value(primary, false);
    const Qt::DockWidgetArea area = left ? Qt::LeftDockWidgetArea : Qt::RightDockWidgetArea;
    QDockWidget* host = nullptr;                            // sichtbares Fenster derselben Seite ausserhalb der Gruppe
    for (QDockWidget* o : m_known)
        if (!list.contains(o) && !o->isFloating() && o->isVisible() && m_win->dockWidgetArea(o) == area) {
            host = o;
            break;
        }
    ++m_busy;
    QDockWidget* first = list.first();
    if (first->isFloating() || m_win->dockWidgetArea(first) != area) {
        m_win->addDockWidget(area, first);
        first->setFloating(false);
    }
    if (host)
        m_win->tabifyDockWidget(host, first);
    first->show();
    first->raise();
    for (int i = 1; i < list.size(); ++i) {
        QDockWidget* d = list[i];
        if (d->isFloating() || m_win->dockWidgetArea(d) != area) {
            m_win->addDockWidget(area, d);
            d->setFloating(false);
        }
        m_win->splitDockWidget(first, d, Qt::Vertical);
        d->show();
    }
    --m_busy;
}

void DockSideBars::toggle(QDockWidget* primary)
{
    const QList<QDockWidget*> group = members(primary);
    bool shown = false;
    for (QDockWidget* d : group)
        shown = shown || d->isVisible();
    if (shown) {
        // Die Eintraege schalten um (wie Reiter): der angeklickte bleibt sichtbar. Ausgeblendet wird ein Eintrag, indem ein anderer
        // gewaehlt wird oder das Fenster geschlossen wird.
        for (QDockWidget* d : group)
            d->raise();
        return;
    }
    showEntry(primary);
}

void DockSideBars::showEntry(QDockWidget* primary)
{
    const bool left = m_left_.value(primary, false);
    for (auto it = m_primary.begin(); it != m_primary.end(); ++it)          // andere Eintraege derselben Seite ausblenden
        if (it.value() != primary && m_left_.value(it.value(), false) == left && it.key()->isVisible())
            it.key()->hide();
    layoutGroup(primary);
}

int DockSideBars::pinnedSide(QDockWidget* dock) const
{
    if (!m_primary.contains(dock))
        return 0;
    return m_left_.value(m_primary.value(dock), false) ? 1 : 2;
}

void DockSideBars::setPinned(QDockWidget* dock, int side)
{
    unpin(dock);
    if (side == 0)
        return;
    pinOwn(dock, side == 1);
    showEntry(dock);
}

void DockSideBars::setDockVisible(QDockWidget* dock, bool visible)
{
    if (!visible) {
        if (m_primary.contains(dock))
            for (QDockWidget* d : members(m_primary.value(dock)))
                d->hide();
        else
            dock->hide();
        return;
    }
    if (m_primary.contains(dock)) {
        showEntry(m_primary.value(dock));
        return;
    }
    dock->show();
    dock->raise();
}

QToolBar* DockSideBars::barOf(QAction* a) const
{
    for (QToolBar* b : {m_left, m_right})
        if (b && b->actions().contains(a))
            return b;
    return nullptr;
}

QAction* DockSideBars::dropBefore(QToolBar* bar, QAction* dragged, int globalY) const
{
    for (QAction* a : bar->actions()) {
        if (a == dragged)
            continue;
        QWidget* w = bar->widgetForAction(a);
        if (!w || !w->isVisible())
            continue;
        if (w->mapToGlobal(QPoint(0, w->height() / 2)).y() > globalY)
            return a;
    }
    return nullptr;
}

void DockSideBars::showIndicator(QToolBar* bar, QAction* before)
{
    if (!m_indicator) {
        m_indicator = new QFrame(bar);
        m_indicator->setStyleSheet(QStringLiteral("background: #ffd54a;"));
        m_indicator->setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    m_indicator->setParent(bar);
    int y = 4;
    if (before) {
        if (QWidget* w = bar->widgetForAction(before))
            y = w->geometry().top() - 3;
    } else {
        for (QAction* a : bar->actions())
            if (QWidget* w = bar->widgetForAction(a))
                y = std::max(y, w->geometry().bottom() + 3);
    }
    m_indicator->setGeometry(2, y - 1, bar->width() - 4, 3);
    m_indicator->show();
    m_indicator->raise();
}

void DockSideBars::hideIndicator()
{
    if (m_indicator)
        m_indicator->hide();
}

void DockSideBars::moveEntry(QAction* a, QAction* before)
{
    QToolBar* bar = barOf(a);
    if (!bar)
        return;
    bar->removeAction(a);                                      // die Schaltflaeche wird dabei neu angelegt
    bar->insertAction(before, a);
    if (QWidget* w = bar->widgetForAction(a))
        w->installEventFilter(this);
    savePins();
}

bool DockSideBars::eventFilter(QObject* watched, QEvent* event)
{
    auto* w = qobject_cast<QWidget*>(watched);
    if (!w)
        return QObject::eventFilter(watched, event);
    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() != Qt::LeftButton)
            break;
        m_dragAct = nullptr;
        m_dragging = false;
        for (QToolBar* bar : {m_left, m_right})
            for (QAction* a : bar->actions())
                if (bar->widgetForAction(a) == w)
                    m_dragAct = a;
        m_dragStart = me->globalPosition().toPoint();
        break;
    }
    case QEvent::MouseMove: {
        if (!m_dragAct)
            break;
        auto* me = static_cast<QMouseEvent*>(event);
        if (!(me->buttons() & Qt::LeftButton))
            break;
        const QPoint g = me->globalPosition().toPoint();
        if (!m_dragging && (g - m_dragStart).manhattanLength() >= QApplication::startDragDistance() + 4) {
            m_dragging = true;
            w->setCursor(Qt::ClosedHandCursor);
        }
        if (m_dragging) {
            if (QToolBar* bar = barOf(m_dragAct))
                showIndicator(bar, dropBefore(bar, m_dragAct, g.y()));
            return true;
        }
        break;
    }
    case QEvent::MouseButtonRelease: {
        if (!m_dragAct)
            break;
        QAction* a = m_dragAct;
        const bool dragged = m_dragging;
        m_dragAct = nullptr;
        m_dragging = false;
        hideIndicator();
        if (!dragged)
            break;                                              // normaler Klick
        w->unsetCursor();
        if (auto* btn = qobject_cast<QAbstractButton*>(w))
            btn->setDown(false);
        auto* me = static_cast<QMouseEvent*>(event);
        QToolBar* bar = barOf(a);
        if (bar) {
            QAction* before = dropBefore(bar, a, me->globalPosition().toPoint().y());
            const QList<QAction*> acts = bar->actions();
            const int i = acts.indexOf(a);
            const bool same = (before == nullptr && i == acts.size() - 1) || (before != nullptr && i + 1 < acts.size() && acts.at(i + 1) == before);
            if (!same)
                QTimer::singleShot(0, this, [this, a, before] { moveEntry(a, before); });   // nicht im Ereignis der Schaltflaeche loeschen
        }
        return true;                                            // kein Klick (sonst wuerde das Fenster ein-/ausgeblendet)
    }
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

}  // namespace pc::gui
