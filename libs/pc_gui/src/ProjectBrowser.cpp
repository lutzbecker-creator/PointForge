#include <pc/core/PerfLog.h>
#include <pc/gui/ProjectBrowser.h>
#include <pc/core/ApplicationContext.h>
#include <pc/core/Classification.h>
#include <pc/core/ScanStation.h>
#include <pc/core/Translation.h>
#include <QAction>
#include <QColor>
#include <QColorDialog>
#include <QApplication>
#include <QCursor>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QFont>
#include <algorithm>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QPolygonF>
#include <QStyledItemDelegate>
#include <QStyleOptionButton>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>
#include <QDropEvent>
#include <QHeaderView>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <pc/gui/RegistrationDialogs.h>
#include <QSet>
#include <QKeySequence>
#include <QShortcut>
#include <cmath>
#include <map>
#include <set>
#include <algorithm>
#include <functional>
#include <QSettings>
#include <QStyle>
#include <QScrollBar>
#include <QPointer>
#include <QTimer>
#include <QShowEvent>
#include <string>
#include <QSignalBlocker>
#include <QTreeWidgetItemIterator>
#include <QTreeWidget>

namespace pc::gui {

namespace {

constexpr int kIdRole = Qt::UserRole;
constexpr int kKindRole = Qt::UserRole + 1;      // 0 = Ordner (auch Wurzel), 1 = Objekt, 2 = gespeicherte Ansicht, 3 = "Gesamt"
constexpr int kKindView = 2;
constexpr int kKindAll = 3;
constexpr int kKindPano = -2;                     // 360-Grad-Bild unter einem Scan (Id = Standpunkt)
constexpr int kKindReg = -3;                      // Registrierung unter einem Scan (Id = Datensatz)
constexpr int kKindRegInfo = -4;                  // Zeile unter "Registrierung" (Koordinaten, Parameter)
constexpr int kKindRegRoot = -5;                  // Sammelpunkt "Registrierung"
constexpr int kKindRegRef = -6;                   // Referenzscans: Kopfzeile (Id leer) und festgehaltene Scans (Id = Datensatz)
constexpr int kKindRegGroup = -7;                 // Registrierungsgruppe (Id = Gruppen-Id)
constexpr int kKindRegTargets = -8;               // Zeile "Ziele" (Platzhalter bis zur Zielerkennung)
constexpr int kKindRegTarget = -10;                  // gefundenes Ziel (Id = Ziel-Id)
constexpr int kKindPanoVariant = -12;               // Fassung des 360-Grad-Bilds unter dem Eintrag "360°-Bild" (Id = Standpunkt + "|0" Original bzw. "|1" verbessert)
constexpr int kKindRegPoint = -11;                  // Zielpunkt = alle Ziele mit gleicher Punktnummer (Id = "reg.pt:" + Nummer bzw. Ziel-Id)
constexpr int kKindRegReport = -13;                  // Bericht (PDF) unter "Berichte" (Id = Berichts-Id)
constexpr int kKindSection = -14;                   // Schnitt (Id = Schnitt-Id)
constexpr int kKindSectionRoot = -15;               // Sammelpunkt "Schnitte"
constexpr int kKindCsRoot = -16;                    // Sammelpunkt "Koordinatensysteme"
constexpr int kKindCs = -17;                        // Koordinatensystem (Id = KS-Id)
constexpr int kKindClassRoot = -18;                 // Sammelpunkt "Klassen"
constexpr int kKindClass = -19;                     // Klasse (Id = Klassennummer)
constexpr int kKindTrashRoot = -20;                 // Sammelpunkt "Papierkorb"
constexpr int kKindTrashDeletion = -22;             // Loeschvorgang im Papierkorb (Id = "delN")
constexpr int kKindTrashDelScan = -23;              // Scan innerhalb eines Loeschvorgangs (Id = "delN|D0001")
constexpr int kKindTrash = -21;                     // Scan mit Punkten im Papierkorb (Id = Datensatz-Id)
constexpr int kKindCadRoot = -22;                   // Sammelpunkt "CAD"
constexpr int kKindCadLayer = -23;                  // CAD-Layer (Id = "cad.layer:" + Name), z. B. LINIE
constexpr int kKindCadLine = -24;                   // CAD-Linie (Id = Linien-Id)
constexpr int kKindRegTemplate = -9;                // Zielvorlage (Id = Vorlagen-Id)
constexpr int kKindGroup = 4;                     // Gruppe von Teilansichten unter "View"
const QString kViewRootId = QStringLiteral("root.view");
const QString kRegRootId = QStringLiteral("root.registration");
constexpr int kRootRole = Qt::UserRole + 2;      // true bei den festen Wurzeln

// Spalte ohne Bearbeitung (Punktzahl).
class ReadOnlyDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QWidget* createEditor(QWidget*, const QStyleOptionViewItem&, const QModelIndex&) const override { return nullptr; }
};

// Mischzustand: leeres Kaestchen mit hellblauem Quadrat darin (statt des Striches des Standardstils).
void drawPartialSquare(QPainter* p, QStyle* st, const QRect& box, const QWidget* widget)
{
    QStyleOptionButton b;
    b.rect = box;
    b.state = QStyle::State_Enabled | QStyle::State_Off;
    st->drawPrimitive(QStyle::PE_IndicatorCheckBox, &b, p, widget);
    const QRect in = box.adjusted(3, 3, -3, -3);
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    p->setPen(Qt::NoPen);
    p->setBrush(QColor(110, 180, 240));
    p->drawRoundedRect(in, 1.5, 1.5);
    p->restore();
}

// Haken mittig in der Spalte (Qt zeichnet sie sonst links an den Rand der Zelle).
class CenteredCheckDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        QStyleOptionViewItem o = option;
        initStyleOption(&o, index);
        o.features &= ~QStyleOptionViewItem::HasCheckIndicator;      // Hintergrund und Auswahl, ohne eigenen Haken
        o.text.clear();
        o.icon = QIcon();
        QStyle* st = option.widget ? option.widget->style() : QApplication::style();
        st->drawControl(QStyle::CE_ItemViewItem, &o, p, option.widget);
        const QVariant v = index.data(Qt::CheckStateRole);
        if (!v.isValid())
            return;
        if (static_cast<Qt::CheckState>(v.toInt()) == Qt::PartiallyChecked) {
            drawPartialSquare(p, st, indicatorRect(option), option.widget);
            return;
        }
        QStyleOptionButton b;
        b.rect = indicatorRect(option);
        b.state = QStyle::State_Enabled;
        switch (static_cast<Qt::CheckState>(v.toInt())) {
        case Qt::Checked:          b.state |= QStyle::State_On; break;
        case Qt::PartiallyChecked: b.state |= QStyle::State_NoChange; break;
        default:                   b.state |= QStyle::State_Off; break;
        }
        if (option.state & QStyle::State_MouseOver)
            b.state |= QStyle::State_MouseOver;
        st->drawPrimitive(QStyle::PE_IndicatorCheckBox, &b, p, option.widget);
    }

    QWidget* createEditor(QWidget*, const QStyleOptionViewItem&, const QModelIndex&) const override { return nullptr; }

    bool editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option,
                     const QModelIndex& index) override
    {
        const QVariant v = index.data(Qt::CheckStateRole);
        if (!v.isValid())
            return false;
        const auto type = event->type();
        if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick)
            return true;                                       // Klick gehoert dem Haken, keine Auswahl/Bearbeitung
        if (type == QEvent::MouseButtonRelease) {
            const auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton && option.rect.contains(me->position().toPoint())) {
                toggle(model, index, v);
                return true;
            }
        }
        return false;
    }

private:
    static QRect indicatorRect(const QStyleOptionViewItem& option)
    {
        QStyle* st = option.widget ? option.widget->style() : QApplication::style();
        QStyleOptionButton b;
        QRect r = st->subElementRect(QStyle::SE_CheckBoxIndicator, &b, option.widget);
        r.moveCenter(option.rect.center());
        return r;
    }
    static void toggle(QAbstractItemModel* model, const QModelIndex& index, const QVariant& v)
    {
        const bool on = static_cast<Qt::CheckState>(v.toInt()) == Qt::Checked;
        model->setData(index, on ? Qt::Unchecked : Qt::Checked, Qt::CheckStateRole);   // Teilzustand -> an
    }
};

// Baum mit eigener Behandlung des Ablegens: Qt verschiebt nichts selbst, die Anfrage geht an ProjectTree,
// und der Browser baut sich danach aus dem Modell neu auf. Eigene Aufklapp-Pfeile.
// Namensspalte: Haken von Gruppen im Mischzustand und "Gesamt" (aktiv) als hellblaues Quadrat.
class NameDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        QStyledItemDelegate::paint(p, option, index);
        const QVariant v = index.data(Qt::CheckStateRole);
        if (!v.isValid())
            return;
        const auto cs = static_cast<Qt::CheckState>(v.toInt());
        const bool all = index.data(kKindRole).toInt() == kKindAll && cs == Qt::Checked;
        if (cs != Qt::PartiallyChecked && !all)
            return;
        QStyleOptionViewItem o = option;
        initStyleOption(&o, index);
        QStyle* st = option.widget ? option.widget->style() : QApplication::style();
        const QRect box = st->subElementRect(QStyle::SE_ItemViewItemCheckIndicator, &o, option.widget);
        drawPartialSquare(p, st, box, option.widget);
    }
};

class BrowserTree : public QTreeWidget {
    Q_OBJECT
public:
    using QTreeWidget::QTreeWidget;
signals:
    void moveRequested(const QStringList& nodeIds, const QString& targetFolderId);
    void viewsMoveRequested(const QStringList& viewIds, const QString& groupId);   // leer = ohne Gruppe
protected:
    // Verschieben nur, wenn die Maus auf dem Piktogramm gedrueckt wird; sonst markiert Ziehen (wie Klicken) nur.
    void mousePressEvent(QMouseEvent* event) override
    {
        bool onIcon = false;
        if (event->button() == Qt::LeftButton) {
            const QPoint pos = event->position().toPoint();
            if (QTreeWidgetItem* it = itemAt(pos)) {
                if (columnAt(pos.x()) == 0) {
                    const QRect r = visualItemRect(it);
                    const int w = std::max(iconSize().width(), 16) + 8;
                    // Bei Teilansichten steht vor dem Piktogramm das Haekchen
                    const int off = it->data(0, Qt::CheckStateRole).isValid()
                                        ? style()->pixelMetric(QStyle::PM_IndicatorWidth) + 8 : 0;
                    onIcon = pos.x() >= r.left() + off && pos.x() < r.left() + off + w;
                }
            }
        }
        setDragEnabled(onIcon);
        QTreeWidget::mousePressEvent(event);
    }
    void dropEvent(QDropEvent* event) override
    {
        QTreeWidgetItem* target = itemAt(event->position().toPoint());
        event->setDropAction(Qt::IgnoreAction);
        event->ignore();
        if (!target)
            return;
        const int targetKind = target->data(0, kKindRole).toInt();
        const QString targetId = target->data(0, kIdRole).toString();
        if (targetKind >= kKindView || targetId == kViewRootId) {
            // Teilansichten in eine Gruppe legen (auf Gruppe oder eine Ansicht darin), sonst aus der Gruppe nehmen
            QStringList viewIds;
            for (QTreeWidgetItem* it : selectedItems())
                if (it->data(0, kKindRole).toInt() == kKindView)
                    viewIds << it->data(0, kIdRole).toString();
            if (viewIds.isEmpty())
                return;
            QString gid;
            if (targetKind == kKindGroup)
                gid = targetId;
            else if (targetKind == kKindView && target->parent() && target->parent()->data(0, kKindRole).toInt() == kKindGroup)
                gid = target->parent()->data(0, kIdRole).toString();
            emit viewsMoveRequested(viewIds, gid);
            return;
        }
        // Auf einem Ordner: hinein. Auf einem Objekt: in dessen Ordner.
        QTreeWidgetItem* folder = target->data(0, kKindRole).toInt() == 0 ? target : target->parent();
        if (!folder)
            return;
        // Alle markierten Eintraege (ohne Wurzeln, ohne Eintraege, deren Ordner schon mitwandert)
        QStringList ids;
        const auto items = selectedItems();
        for (QTreeWidgetItem* it : items) {
            if (it->data(0, kRootRole).toBool() || it->data(0, kKindRole).toInt() >= kKindView
                || it->data(0, kKindRole).toInt() < 0)
                continue;
            bool ancestorSelected = false;
            for (QTreeWidgetItem* p = it->parent(); p; p = p->parent())
                if (p->isSelected()) { ancestorSelected = true; break; }
            if (!ancestorSelected)
                ids << it->data(0, kIdRole).toString();
        }
        if (!ids.isEmpty())
            emit moveRequested(ids, folder->data(0, kIdRole).toString());
    }
    void drawBranches(QPainter* painter, const QRect& rect, const QModelIndex& index) const override
    {
        if (!model()->hasChildren(index))
            return;
        // Kleines Dreieck in der letzten Einrueckungszelle: rechts = zugeklappt, unten = aufgeklappt
        const int w = indentation();
        const QRect cell(rect.right() - w + 1, rect.top(), w, rect.height());
        const QPointF c = cell.center();
        const double h = 3.5;
        QPolygonF tri;
        if (isExpanded(index))
            tri << QPointF(c.x() - h, c.y() - h * 0.5) << QPointF(c.x() + h, c.y() - h * 0.5) << QPointF(c.x(), c.y() + h * 0.8);
        else
            tri << QPointF(c.x() - h * 0.5, c.y() - h) << QPointF(c.x() - h * 0.5, c.y() + h) << QPointF(c.x() + h * 0.8, c.y());
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(palette().color(QPalette::Text));
        painter->drawPolygon(tri);
        painter->restore();
    }
};

// Farbfeld (abgerundetes Quadrat mit dunklem Rand) als Symbol vor Scans und Klassen.
QIcon swatchIcon(const QColor& c)
{
    constexpr int S = 32;
    QPixmap pm(S, S);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(50, 50, 50), 2));
    p.setBrush(c);
    p.drawRoundedRect(QRectF(3, 3, S - 6, S - 6), 5, 5);
    p.end();
    return QIcon(pm);
}

// Symbol mit rotem Ausrufezeichen unten rechts (z. B. Scan, bei dem die Neigung zugelassen ist).
QIcon withRedExclamation(const QIcon& base)
{
    constexpr int S = 32;
    QPixmap pm = base.pixmap(S, S);
    if (pm.isNull())
        pm = QPixmap(S, S);
    pm = pm.scaled(S, S, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF r(S * 0.46, S * 0.40, S * 0.58, S * 0.58);
    p.setPen(QPen(Qt::white, 1.5));
    p.setBrush(QColor(220, 30, 30));
    p.drawEllipse(r);
    QFont f;
    f.setBold(true);
    f.setPixelSize(static_cast<int>(S * 0.46));
    p.setFont(f);
    p.setPen(Qt::white);
    p.drawText(r, Qt::AlignCenter, QStringLiteral("!"));
    p.end();
    return QIcon(pm);
}


}  // namespace

ProjectBrowser::ProjectBrowser(core::ApplicationContext& ctx, QWidget* parent, const QString& title, const QStringList& baseIds,
                               const QString& objectName)
    : QDockWidget(title, parent), m_ctx(ctx), m_baseIds(baseIds)
{
    setObjectName(objectName);
    setProperty("helpTopic", QStringLiteral("projektbrowser"));      // F1
    setAllowedAreas(Qt::AllDockWidgetAreas);
    setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);

    auto* tree = new BrowserTree(this);
    m_view = tree;
    m_view->setColumnCount(4);
    m_view->setHeaderLabels({QStringLiteral("Name"), QStringLiteral("Punkte"), QStringLiteral("Obj."),
                             QStringLiteral("Stpkt.")});
    m_view->headerItem()->setToolTip(2, QStringLiteral("Objekt: Punktwolke in der Ansicht ein- und ausblenden"));
    m_view->headerItem()->setToolTip(3, QStringLiteral("Standpunkt: Kugel in der Ansicht ein- und ausblenden"));
    for (int c = 0; c < 4; ++c)
        m_view->headerItem()->setTextAlignment(c, Qt::AlignCenter);      // Ueberschriften mittig
    m_view->header()->setStretchLastSection(false);
    m_view->header()->setMinimumSectionSize(20);
    m_view->header()->setSectionsMovable(true);                          // Spalten per Ziehen der Kopfzeile verschieben
    m_view->header()->setDefaultAlignment(Qt::AlignCenter);
    // Spaltenbreiten lassen sich an den Trennlinien ziehen (die Reihenfolge der Spalten 2-4 per Ziehen der Ueberschrift)
    for (int c = 0; c < 4; ++c)
        m_view->header()->setSectionResizeMode(c, QHeaderView::Interactive);
    m_view->header()->resizeSection(0, 280);
    m_view->header()->resizeSection(1, 70);
    m_view->header()->resizeSection(2, 40);
    m_view->header()->resizeSection(3, 50);
    m_view->setRootIsDecorated(true);            // Platz fuer die Pfeile (gezeichnet in BrowserTree::drawBranches)
    m_view->setIndentation(16);
    m_view->setUniformRowHeights(true);
    m_view->setItemDelegateForColumn(0, new NameDelegate(m_view));
    m_view->setItemDelegateForColumn(1, new ReadOnlyDelegate(m_view));
    m_view->setItemDelegateForColumn(2, new CenteredCheckDelegate(m_view));
    m_view->setItemDelegateForColumn(3, new CenteredCheckDelegate(m_view));
    m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_view->setDragEnabled(true);
    m_view->setAcceptDrops(true);
    m_view->setDropIndicatorShown(true);
    m_view->setDragDropMode(QAbstractItemView::InternalMove);
    // Umbenennen: F2 oder Doppelklick auf den Namen
    m_view->setEditTriggers(QAbstractItemView::EditKeyPressed | QAbstractItemView::DoubleClicked);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);

    // Spaltenreihenfolge merken
    {
        QSettings settings("PointForge", "PointForge");
        const QByteArray state = settings.value("projectBrowser/header").toByteArray();
        if (!state.isEmpty())
            m_view->header()->restoreState(state);
        m_view->header()->setSectionsMovable(true);
        for (int c = 0; c < 4; ++c)                          // gespeicherter Zustand kennt evtl. noch die alten festen Breiten
            m_view->header()->setSectionResizeMode(c, QHeaderView::Interactive);
        auto saveHeader = [this] {
            QSettings s2("PointForge", "PointForge");
            s2.setValue("projectBrowser/header", m_view->header()->saveState());
        };
        connect(m_view->header(), &QHeaderView::sectionMoved, this, saveHeader);
        connect(m_view->header(), &QHeaderView::sectionResized, this, saveHeader);
    }

    // Schaltflaechen ueber dem Baum
    auto* bar = new QWidget;
    auto* barLay = new QHBoxLayout(bar);
    barLay->setContentsMargins(2, 2, 2, 0);
    barLay->setSpacing(2);
    auto addButton = [&](const QString& text, const QString& tip, auto slot) {
        auto* b = new QToolButton;
        b->setText(text);
        b->setToolTip(tip);
        b->setAutoRaise(true);
        connect(b, &QToolButton::clicked, this, slot);
        barLay->addWidget(b);
    };
    addButton(QStringLiteral("Neuer Ordner"), QStringLiteral("Legt einen Ordner im markierten Ordner an"),
              [this] { newFolder(currentFolderId()); });
    addButton(QStringLiteral("Gruppieren"),
              QStringLiteral("Markierte Einträge in einen neuen Ordner legen (Mehrfachauswahl mit Strg/Umschalt)"),
              [this] { groupSelected(); });
    barLay->addStretch(1);
    addButton(QStringLiteral("＋"), QStringLiteral("Alle aufklappen"), [this] { m_view->expandAll(); });
    addButton(QStringLiteral("－"), QStringLiteral("Alle zuklappen"), [this] { m_view->collapseAll(); });

    auto* holder = new QWidget;
    auto* holderLay = new QVBoxLayout(holder);
    holderLay->setContentsMargins(0, 0, 0, 0);
    holderLay->setSpacing(0);
    holderLay->addWidget(bar);
    holderLay->addWidget(m_view, 1);
    setWidget(holder);

    connect(tree, &BrowserTree::moveRequested, this, [this](const QStringList& ids, const QString& target) {
        for (const QString& id : ids)
            m_ctx.tree().move(id, target);      // ungueltige Ziele (andere Kategorie, eigener Unterordner) lehnt der Baum ab
        scheduleRebuild();                      // auch bei Ablehnung: Ansicht wieder auf Modellstand
    });
    connect(tree, &BrowserTree::viewsMoveRequested, this, [this](const QStringList& ids, const QString& gid) {
        for (const QString& id : ids)
            m_ctx.views().setViewGroup(id, gid);
        scheduleRebuild();
    });
    connect(m_view, &QTreeWidget::customContextMenuRequested, this, &ProjectBrowser::showContextMenu);
    auto* delKey = new QShortcut(QKeySequence(Qt::Key_Delete), m_view);          // Entf: markierte Zielpunkte loeschen
    delKey->setContext(Qt::WidgetShortcut);
    connect(delKey, &QShortcut::activated, this, [this] { deleteSelectedTargets(); });
    connect(m_view, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
        m_checkColumn = column;
        if (item) {
            const int k = item->data(0, kKindRole).toInt();
            if (k == kKindPanoVariant) {
                if (!m_rebuilding)
                    onPanoVariantChanged(item);          // Haken: Original oder verbessertes Kamerabild anzeigen
                return;
            }
            if (k == kKindClass) {
                if (!m_rebuilding)
                    m_ctx.settings().setValue(QStringLiteral("view/showClass") + QString::fromLatin1(core::classKeySuffix(static_cast<uint8_t>(item->data(0, kIdRole).toString().toInt()))),
                                              item->checkState(0) != Qt::Unchecked);    // Haken: Klasse in der Ansicht zeigen
                return;
            }
            if (k == kKindSection) {
                if (!m_rebuilding)
                    m_ctx.sections().setVisible(item->data(0, kIdRole).toString(), item->checkState(0) != Qt::Unchecked);   // Haken: Ebene in der 3D-Ansicht
                return;
            }
            if (k == kKindRegTarget || k == kKindRegPoint || (k == kKindRegTargets && item->data(0, kIdRole).toString().startsWith(QStringLiteral("reg.targets")))) {
                if (!m_rebuilding)
                    onTargetItemChanged(item);          // Haken bei Zielen: in der 3D-Ansicht zeigen
                return;
            }
        }
        if (item && !m_rebuilding && item->data(0, kKindRole).toInt() >= kKindView) {
            onViewItemChanged(item);                // Haken bei Teilansichten und Gruppen
            return;
        }
        onItemChanged(item);
    });
    connect(m_view, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it, int col) {
        if (!it || col != 0)
            return;
        const int kind = it->data(0, kKindRole).toInt();
        if (kind == kKindClass) {
            editClassColor(it->data(0, kIdRole).toString().toInt());       // Doppelklick auf die Klasse: Farbe aendern
        } else if (kind == 1) {
            // Objekt (Scan): nur ein Doppelklick auf das Farbfeld aendert die Farbe
            const QRect r = m_view->visualRect(m_view->indexFromItem(it, 0));
            const QPoint pt = m_view->viewport()->mapFromGlobal(QCursor::pos());
            if (pt.x() >= r.left() && pt.x() <= r.left() + 24) {
                // Der Doppelklick wuerde danach auch das Umbenennen starten: Eintrag kurz nicht bearbeitbar machen, der Neuaufbau stellt das wieder her.
                it->setFlags(it->flags() & ~Qt::ItemIsEditable);
                if (const core::TreeNode* n = m_ctx.tree().node(it->data(0, kIdRole).toString()))
                    editScanColor(n->objectId);
                scheduleRebuild();
            }
        }
    });
    connect(&m_ctx.settings(), &core::SettingsRegistry::changed, this, [this](const QString& key) {
        if (key.startsWith(QStringLiteral("view/showClass")) || key.startsWith(QStringLiteral("view/classColor")))
            scheduleRebuild();
    });
    connect(&m_ctx.data(), &core::DataManager::datasetClassesChanged, this, &ProjectBrowser::scheduleRebuild);
    connect(&m_ctx.trashLog(), &core::TrashLog::changed, this, &ProjectBrowser::scheduleRebuild);
    connect(m_view, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* it, int) { activateViewItem(it); });
    connect(m_view, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* it, int) {
        if (it && it->data(0, kKindRole).toInt() == kKindPano)
            m_ctx.stations().requestPanorama(it->data(0, kIdRole).toString());
        else if (it && it->data(0, kKindRole).toInt() == kKindPanoVariant) {
            const QStringList parts = it->data(0, kIdRole).toString().split(QLatin1Char('|'));
            if (parts.size() == 2) {
                m_ctx.stations().setPanoramaShown(parts[0], parts[1].toInt());
                m_ctx.stations().requestPanorama(parts[0]);
            }
        }
        else if (it && (it->data(0, kKindRole).toInt() == kKindReg || it->data(0, kKindRole).toInt() == kKindRegInfo))
            editScanTransform(it->data(0, kIdRole).toString());
        else if (it && it->data(0, kKindRole).toInt() == kKindRegGroup)
            editGroupTransform(it->data(0, kIdRole).toString());
        else if (it && it->data(0, kKindRole).toInt() == kKindRegTarget)
            m_ctx.targets().requestPanorama(it->data(0, kIdRole).toString());
        else if (it && it->data(0, kKindRole).toInt() == kKindRegPoint)
            it->setExpanded(!it->isExpanded());
        else if (it && it->data(0, kKindRole).toInt() == kKindRegReport)
            openReport(it->data(0, kIdRole).toString());
        else if (it && it->data(0, kKindRole).toInt() == kKindSection)
            m_ctx.sections().requestOpen(it->data(0, kIdRole).toString());
        else if (it && it->data(0, kKindRole).toInt() == kKindCs)
            m_ctx.coordinateSystems().setActive(it->data(0, kIdRole).toString());      // Doppelklick: aktivieren
        else if (it && it->data(0, kKindRole).toInt() == kKindCsRoot)
            it->setExpanded(!it->isExpanded());
        else if (it && (it->data(0, kKindRole).toInt() == kKindClassRoot || it->data(0, kKindRole).toInt() == kKindTrashRoot))
            it->setExpanded(!it->isExpanded());
        else if (it && it->data(0, kKindRole).toInt() == kKindSectionRoot)
            it->setExpanded(!it->isExpanded());
        else if (it && (it->data(0, kKindRole).toInt() == kKindCadRoot || it->data(0, kKindRole).toInt() == kKindCadLayer))
            it->setExpanded(!it->isExpanded());
        else if (it && it->data(0, kKindRole).toInt() == kKindCadLine) {
            if (const core::CadLine* cl = m_ctx.cad().find(it->data(0, kIdRole).toString()); cl && m_ctx.sections().find(cl->sectionId))
                m_ctx.sections().requestOpen(cl->sectionId);
        }
        else if (it && it->data(0, kKindRole).toInt() == kKindRegTemplate && m_ctx.windowHost())
            m_ctx.windowHost()->openTargetTemplateDialog(it->data(0, kIdRole).toString());
        else if (it && it->data(0, kKindRole).toInt() == kKindRegRef && !it->data(0, kIdRole).toString().isEmpty())
            editScanTransform(it->data(0, kIdRole).toString());
        else
            activateViewItem(it);
    });
    connect(&m_ctx.views(), &core::ViewManager::changed, this, &ProjectBrowser::scheduleRebuild);
    connect(&m_ctx.registration(), &core::RegistrationManager::changed, this, &ProjectBrowser::scheduleRebuild);
    connect(&m_ctx.tree(), &core::ProjectTree::changed, this, &ProjectBrowser::scheduleRebuild);
    connect(&m_ctx.targets(), &core::TargetManager::changed, this, &ProjectBrowser::scheduleRebuild);
    connect(&m_ctx.reports(), &core::ReportManager::changed, this, &ProjectBrowser::scheduleRebuild);
    connect(&m_ctx.sections(), &core::SectionManager::changed, this, [this] {
        // Nur Ein-/Ausblenden: kein Neuaufbau des ganzen Baums, nur die Haken der Schnitte nachziehen
        std::vector<core::Section> sig = m_ctx.sections().sections();
        for (core::Section& x : sig)
            x.visible = true;
        if (pc::core::PerfLog::enabled())
            pc::core::PerfLog::note(std::string("Schnitte geaendert, Browser ") + windowTitle().toStdString()
                                    + ((m_haveSecSig && sig == m_secSig) ? ": nur Haken/Name nachziehen" : ": Schnittliste anders, Neuaufbau"));
        if (m_haveSecSig && sig == m_secSig) {
            const QSignalBlocker block(m_view);
            QTreeWidgetItemIterator it(m_view);
            for (; *it; ++it)
                if ((*it)->data(0, kKindRole).toInt() == kKindSection)
                    if (const core::Section* sc = m_ctx.sections().find((*it)->data(0, kIdRole).toString()))
                        (*it)->setCheckState(0, sc->visible ? Qt::Checked : Qt::Unchecked);
            return;
        }
        m_secSig = std::move(sig);
        m_haveSecSig = true;
        scheduleRebuild();
    });
    connect(&m_ctx.cad(), &core::CadManager::changed, this, &ProjectBrowser::scheduleRebuild);
    connect(&m_ctx.coordinateSystems(), &core::CoordinateSystemManager::changed, this, &ProjectBrowser::scheduleRebuild);
    // Sichtbarkeit kann auch von anderswo kommen (Befehl, Projekt laden): Haken nachziehen.
    connect(&m_ctx.data(), &core::DataManager::datasetVisibilityChanged, this, &ProjectBrowser::scheduleRebuild);
    connect(&m_ctx.stations(), &core::ScanStationManager::changed, this, &ProjectBrowser::scheduleRebuild);
    // Im Viewer gepickte/gewaehlte Scans im Baum markieren und umgekehrt
    connect(&m_ctx.selection(), &core::SelectionManager::changed, this, &ProjectBrowser::applySelectionToTree);
    connect(m_view, &QTreeWidget::itemSelectionChanged, this, &ProjectBrowser::applyTreeToSelection);
    connect(m_view, &QTreeWidget::itemSelectionChanged, this, &ProjectBrowser::emitSelectedObjects);     // Eigenschaftenfenster
    connect(m_view, &QTreeWidget::currentItemChanged, this, [this] { emitSelectedObjects(); });

    rebuild();
}

void ProjectBrowser::editScanTransform(const QString& scanId)
{
    TransformDialog dlg(m_ctx, TransformDialog::Target::Scan, scanId, this);
    dlg.exec();
}

void ProjectBrowser::editTargetNumber(const QString& targetId)
{
    const core::DetectedTarget* t = m_ctx.targets().findTarget(targetId);
    if (!t)
        return;
    bool ok = false;
    const QString nr = QInputDialog::getText(this, core::uiText(QStringLiteral("Punktnummer")),
                                             core::uiText(QStringLiteral("Punktnummer des Ziels (wie auf dem Papier):")),
                                             QLineEdit::Normal, t->number, &ok);
    if (ok)
        m_ctx.targets().setTargetNumber(targetId, nr);
}

// Bericht als PDF in einen temporaeren Ordner schreiben und mit dem Standardprogramm oeffnen
void ProjectBrowser::openReport(const QString& reportId)
{
    const core::Report* r = m_ctx.reports().find(reportId);
    if (!r)
        return;
    QDir dir(QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/PointForge-Berichte"));
    dir.mkpath(QStringLiteral("."));
    QString base = r->name;
    for (QChar& c : base)
        if (!c.isLetterOrNumber() && c != QLatin1Char('-') && c != QLatin1Char('_') && c != QLatin1Char(' '))
            c = QLatin1Char('_');
    const QString path = dir.filePath(r->id + QLatin1Char('_') + base.simplified().replace(QLatin1Char(' '), QLatin1Char('_')) + QStringLiteral(".pdf"));
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(r->pdf) != r->pdf.size() || !f.commit()) {
        QMessageBox::warning(this, core::uiText(QStringLiteral("Bericht")),
                             core::uiText(QStringLiteral("Der Bericht lässt sich nicht in den temporären Ordner schreiben.")));
        return;
    }
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
        QMessageBox::information(this, core::uiText(QStringLiteral("Bericht")),
                                 core::uiText(QStringLiteral("Es ist kein Programm für PDF-Dateien eingerichtet. Der Bericht liegt hier:")) + QStringLiteral("\n") + path);
}

void ProjectBrowser::saveReportAs(const QString& reportId)
{
    const core::Report* r = m_ctx.reports().find(reportId);
    if (!r)
        return;
    QSettings settings("PointForge", "PointForge");
    QString base = r->name;
    for (QChar& c : base)
        if (!c.isLetterOrNumber() && c != QLatin1Char('-') && c != QLatin1Char('_') && c != QLatin1Char(' '))
            c = QLatin1Char('_');
    const QString start = settings.value("reports/dir").toString() + QLatin1Char('/') + base.simplified().replace(QLatin1Char(' '), QLatin1Char('_')) + QStringLiteral(".pdf");
    const QString path = QFileDialog::getSaveFileName(this, core::uiText(QStringLiteral("Bericht speichern")), start,
                                                      core::uiText(QStringLiteral("PDF-Dateien (*.pdf)")));
    if (path.isEmpty())
        return;
    settings.setValue("reports/dir", QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(r->pdf) != r->pdf.size() || !f.commit())
        QMessageBox::warning(this, core::uiText(QStringLiteral("Bericht")),
                             core::uiText(QStringLiteral("Die Datei lässt sich nicht schreiben:")) + QLatin1Char(' ') + path);
}

void ProjectBrowser::renameReport(const QString& reportId)
{
    const core::Report* r = m_ctx.reports().find(reportId);
    if (!r)
        return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, core::uiText(QStringLiteral("Bericht umbenennen")), core::uiText(QStringLiteral("Name:")),
                                               QLineEdit::Normal, r->name, &ok);
    if (ok && !name.trimmed().isEmpty())
        m_ctx.reports().rename(reportId, name.trimmed());
}

void ProjectBrowser::editGroupTransform(const QString& groupId)
{
    TransformDialog dlg(m_ctx, TransformDialog::Target::Group, groupId, this);
    dlg.exec();
}

// Objektart und Kennung eines Baumeintrags fuer das Eigenschaftenfenster.
void ProjectBrowser::setWindowConfig(const QString& title, const QStringList& baseIds)
{
    setWindowTitle(title);
    if (baseIds != m_baseIds) {
        m_baseIds = baseIds;
        m_built = false;                                    // neu aufgeklappt
        scheduleRebuild();
    }
}

// Knoten, die als Basis eines Projektfensters taugen: Wurzeln, Ordner und die festen Sammelpunkte.
QList<QPair<QString, QString>> ProjectBrowser::baseNodeChoices(const core::ApplicationContext& ctx)
{
    QList<QPair<QString, QString>> out;
    out.append({QStringLiteral("(alles)"), QString()});
    std::function<void(const QString&, const QString&)> walk = [&](const QString& id, const QString& prefix) {
        const core::TreeNode* n = ctx.tree().node(id);
        if (!n || n->kind == core::NodeKind::Object)
            return;
        const QString name = prefix + n->name;
        out.append({name, id});
        for (const core::TreeNode* c : ctx.tree().children(id))
            walk(c->id, name + QStringLiteral(" / "));
    };
    for (const core::TreeNode& n : ctx.tree().nodes())
        if (n.isRoot())
            walk(n.id, QString());
    out.append({QStringLiteral("Ausschnitte"), kViewRootId});
    out.append({QStringLiteral("Registrierung"), kRegRootId});
    out.append({QStringLiteral("Koordinatensysteme"), QStringLiteral("root.coordsys")});
    out.append({QStringLiteral("Klassen"), QStringLiteral("root.classes")});
    out.append({QStringLiteral("Papierkorb"), QStringLiteral("root.trash")});
    out.append({QStringLiteral("Schnitte"), QStringLiteral("root.sections")});
    return out;
}

void ProjectBrowser::emitSelectedObjects()
{
    if (m_objectsPending)
        return;
    m_objectsPending = true;
    QTimer::singleShot(0, this, [this] {
        m_objectsPending = false;
        QStringList types, ids;
        QList<QTreeWidgetItem*> items = m_view->selectedItems();
        if (items.isEmpty() && m_view->currentItem())
            items << m_view->currentItem();
        for (QTreeWidgetItem* it : items) {
            const int kind = it->data(0, kKindRole).toInt();
            const QString id = it->data(0, kIdRole).toString();
            QString type = QStringLiteral("other"), oid = id;
            if (kind == 1) {
                const core::TreeNode* n = m_ctx.tree().node(id);
                if (n && n->kind == core::NodeKind::Object) {
                    type = QStringLiteral("scan");
                    oid = n->objectId;
                }
            } else if (kind == 0) {
                if (m_ctx.tree().node(id))
                    type = QStringLiteral("folder");
            } else if (kind == kKindView) {
                type = QStringLiteral("view");
            } else if (kind == kKindAll) {
                type = QStringLiteral("viewall");
            } else if (kind == kKindGroup) {
                type = QStringLiteral("viewgroup");
            } else if (kind == kKindSection) {
                type = QStringLiteral("section");
            } else if (kind == kKindCs) {
                type = QStringLiteral("cs");
            } else if (kind == kKindCadLine) {
                type = QStringLiteral("cadline");
            } else if (kind == kKindRegGroup) {
                type = QStringLiteral("reggroup");
            } else if (kind == kKindReg || kind == kKindTrash) {
                type = QStringLiteral("scan");                 // Registrierung / Papierkorb eines Scans (Id = Datensatz)
            } else if (kind == kKindTrashDelScan) {
                type = QStringLiteral("scan");
                oid = oid.section(QLatin1Char('|'), 1);        // "delN|D0001" -> Datensatz-Id
            }
            types << type;
            ids << oid;
        }
        emit selectedObjectsChanged(types, ids);
    });
}

void ProjectBrowser::showEvent(QShowEvent* e)
{
    QDockWidget::showEvent(e);
    if (m_dirty) {                                   // waehrend der Verborgenheit angefallene Aenderungen nachholen
        m_dirty = false;
        scheduleRebuild();
    }
}

void ProjectBrowser::scheduleRebuild()
{
    if (pc::core::PerfLog::enabled())                // Diagnose: welches Signal loest den Neuaufbau aus, und in welchem Fenster
        pc::core::PerfLog::note(std::string("Browser-Neuaufbau angefordert: ") + windowTitle().toStdString() + " <- "
                                + (sender() ? sender()->metaObject()->className() : "direkt")
                                + (isVisible() ? "" : " (verborgen, wird verschoben)"));
    // Verborgenes Fenster (zugeklappt, in der Seitenleiste, Reiter im Hintergrund): nichts aufbauen, beim Zeigen nachholen.
    if (!isVisible() && m_built) {
        m_dirty = true;
        return;
    }
    // Nicht direkt umbauen: Der Aufruf kann aus einem Signal eines Eintrags kommen, der dabei geloescht wuerde.
    if (m_rebuildPending)
        return;
    m_rebuildPending = true;
    QTimer::singleShot(0, this, [this] {
        m_rebuildPending = false;
        rebuild();
    });
}

QStringList ProjectBrowser::datasetsUnder(const QString& nodeId) const
{
    QStringList ids;
    const core::TreeNode* n = m_ctx.tree().node(nodeId);
    if (!n)
        return ids;
    if (n->kind == core::NodeKind::Object) {
        ids << n->objectId;
        return ids;
    }
    for (const core::TreeNode* child : m_ctx.tree().children(nodeId))
        ids << datasetsUnder(child->id);
    return ids;
}

void ProjectBrowser::setCheckStates(QTreeWidgetItem* item, const QString& nodeId, bool)
{
    int objects = 0, objectsOn = 0, stations = 0, stationsOn = 0;
    for (const QString& id : datasetsUnder(nodeId)) {
        if (const core::PointCloudDataset* ds = m_ctx.data().dataset(id)) {
            ++objects;
            if (ds->visible)
                ++objectsOn;
        }
        if (const core::ScanStation* st = m_ctx.stations().stationOfScan(id)) {
            ++stations;
            if (st->visible)
                ++stationsOn;
        }
    }
    auto state = [](int total, int on) {
        return on == 0 ? Qt::Unchecked : (on == total ? Qt::Checked : Qt::PartiallyChecked);
    };
    if (objects > 0) {
        item->setCheckState(2, state(objects, objectsOn));
        item->setTextAlignment(2, Qt::AlignCenter);
    }
    if (stations > 0) {
        item->setCheckState(3, state(stations, stationsOn));
        item->setTextAlignment(3, Qt::AlignCenter);
    }
}

qint64 ProjectBrowser::pointsOf(const QString& nodeId) const
{
    const core::TreeNode* n = m_ctx.tree().node(nodeId);
    if (!n)
        return 0;
    if (n->kind == core::NodeKind::Object) {
        const core::PointCloudDataset* ds = m_ctx.data().dataset(n->objectId);
        return ds ? ds->pointCount : 0;
    }
    qint64 sum = 0;
    for (const core::TreeNode* child : m_ctx.tree().children(nodeId))
        sum += pointsOf(child->id);
    return sum;
}

void ProjectBrowser::addChildren(QTreeWidgetItem* parentItem, const QString& parentId)
{
    const auto kids = m_ctx.tree().children(parentId);
    // Ordner zuerst, danach die Objekte; innerhalb davon die Reihenfolge des Modells.
    for (int pass = 0; pass < 2; ++pass) {
        for (const core::TreeNode* n : kids) {
            const bool isObject = n->kind == core::NodeKind::Object;
            if (isObject != (pass == 1))
                continue;
            auto* item = new QTreeWidgetItem(parentItem);
            item->setText(0, n->name);
            item->setData(0, kIdRole, n->id);
            item->setData(0, kKindRole, isObject ? 1 : 0);
            item->setData(0, kRootRole, false);
            item->setIcon(0, style()->standardIcon(isObject ? QStyle::SP_FileIcon : QStyle::SP_DirIcon));
            Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable | Qt::ItemIsDragEnabled
                                | Qt::ItemIsUserCheckable;
            if (!isObject)
                flags |= Qt::ItemIsDropEnabled;
            item->setFlags(flags);
            setCheckStates(item, n->id, isObject);
            const qint64 pts = pointsOf(n->id);
            if (pts > 0) {
                item->setText(1, QLocale().toString(pts));
                item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
            }
            if (isObject) {
                if (const core::ScanStation* sst = m_ctx.stations().stationOfScan(n->objectId)) {   // Farbfeld = Scanfarbe (Farbmodus Scannerstandpunkt)
                    item->setIcon(0, swatchIcon(QColor(sst->color.r, sst->color.g, sst->color.b)));
                }
                if (const core::PointCloudDataset* ds = m_ctx.data().dataset(n->objectId))
                    item->setToolTip(0, QStringLiteral("%1\nFormat: %2\nQuelle: %3")
                                            .arg(n->name, ds->sourceFormat, ds->sourceFile)
                                            + core::uiText(QStringLiteral("\n\nDoppelklick auf das Farbfeld ändert die Scanfarbe.")));
                // Rotes Ausrufezeichen: Neigung (vertikale Drehung) ist fuer diesen Scan zugelassen
                if (!m_ctx.registration().keepsHorizontal(n->objectId)) {
                    item->setIcon(0, withRedExclamation(item->icon(0)));
                    item->setToolTip(0, item->toolTip(0) + core::uiText(QStringLiteral("\n\nVertikale Drehung (Neigung) ist eingeschaltet: Der Scan darf bei der Registrierung auch um X und Y gekippt werden. Abschalten: Rechtsklick > Horizontale beibehalten.")));
                }
                // 360-Grad-Bild des Scans: aufklappbarer Eintrag darunter, Doppelklick zeigt es an
                if (const core::ScanStation* st = m_ctx.stations().stationOfScan(n->objectId)) {
                    auto* pano = new QTreeWidgetItem(item);
                    pano->setText(0, st->panorama.isEmpty() ? QStringLiteral("360°-Ansicht (aus Punkten)") : QStringLiteral("360°-Bild"));
                    pano->setData(0, kIdRole, st->internalId);
                    pano->setData(0, kKindRole, kKindPano);
                    pano->setData(0, kRootRole, false);
                    pano->setIcon(0, style()->standardIcon(QStyle::SP_FileDialogContentsView));
                    pano->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);      // nicht umbenennbar, nicht verschiebbar
                    pano->setToolTip(0, st->panorama.isEmpty()
                                            ? QStringLiteral("Keine Kamerabilder in der Datei: Das 360°-Bild wird aus den Scanpunkten berechnet. Doppelklick zeigt es an.")
                                            : QStringLiteral("360°-Bild aus der Datei (%1). Doppelklick zeigt es an. Haken bei Original oder Verbessert wählt das angezeigte Bild.")
                                                  .arg(st->panoramaFormat.toUpper()));
                    if (!st->panorama.isEmpty()) {
                        auto addVariant = [&](int which, const QString& text, const QString& tip) {
                            auto* v = new QTreeWidgetItem(pano);
                            v->setText(0, text);
                            v->setData(0, kIdRole, st->internalId + QStringLiteral("|") + QString::number(which));
                            v->setData(0, kKindRole, kKindPanoVariant);
                            v->setData(0, kRootRole, false);
                            v->setIcon(0, style()->standardIcon(QStyle::SP_FileDialogContentsView));
                            v->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
                            v->setCheckState(0, st->panoramaShown == which ? Qt::Checked : Qt::Unchecked);
                            v->setToolTip(0, tip);
                        };
                        addVariant(0, core::uiText(QStringLiteral("Original")),
                                   core::uiText(QStringLiteral("Kamerabild aus der Datei. Haken: dieses Bild anzeigen")));
                        if (!st->panoramaEnhanced.isEmpty())
                            addVariant(1, core::uiText(QStringLiteral("Verbessert")) + (st->panoramaEnhancedInfo.isEmpty() ? QString() : QStringLiteral(" (") + st->panoramaEnhancedInfo + QStringLiteral(")")),
                                       core::uiText(QStringLiteral("Mit der Intensität geschärftes Kamerabild. Haken: dieses Bild anzeigen. Rechtsklick: löschen")));
                    }
                }
                addScanTargetItems(item, n->objectId);
                addRegistrationItems(item, n->objectId);
            } else {
                addChildren(item, n->id);
            }
        }
    }
}

// Ein gefundenes Ziel als Zeile (Haken = in der 3D-Ansicht zeigen).
QTreeWidgetItem* ProjectBrowser::addTargetItem(QTreeWidgetItem* parent, const core::DetectedTarget& t, bool asView)
{
    const core::ScanStation* st = m_ctx.stations().station(t.stationId);
    const QString station = st ? (st->sourceName.isEmpty() ? st->internalId : st->sourceName) : t.stationId;
    const QString way = t.isManual() ? core::uiText(QStringLiteral("Passpunkt (von Hand)")) :
                        t.byPoints && t.byCamera ? core::uiText(QStringLiteral("Punkte + Kamera"))
                        : t.byPoints ? core::uiText(QStringLiteral("nur Punkte")) : core::uiText(QStringLiteral("nur Kamera"));
    QString text = asView
        ? QStringLiteral("%1  ·  %2  ·  %3").arg(core::uiText(QStringLiteral("360°-Ansicht")), station, way)
        : QStringLiteral("%1  ·  %2  ·  %3").arg(t.number.isEmpty() ? QStringLiteral("Nr. –") : QStringLiteral("Nr. ") + t.number,
                                                   station, way);
    if (t.deviationM >= 0)
        text += QStringLiteral("  ·  Δ %1 mm").arg(t.deviationM * 1000.0, 0, 'f', 1);
    auto* it = new QTreeWidgetItem(parent);
    it->setText(0, text);
    it->setData(0, kIdRole, t.id);
    it->setData(0, kKindRole, kKindRegTarget);
    it->setData(0, kRootRole, false);
    it->setIcon(0, style()->standardIcon(asView ? QStyle::SP_FileDialogContentsView : QStyle::SP_DialogApplyButton));
    it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
    it->setCheckState(0, t.visible ? Qt::Checked : Qt::Unchecked);
    it->setToolTip(0, QStringLiteral("%1 %2\nX %3  Y %4  Z %5 m (Scankoordinaten)\n%6 %7 m, %8 %9 mm\n%10")
                          .arg(t.id, t.number.isEmpty() ? QString() : QStringLiteral("(Nr. ") + t.number + QStringLiteral(")"))
                          .arg(t.local[0], 0, 'f', 3).arg(t.local[1], 0, 'f', 3).arg(t.local[2], 0, 'f', 3)
                          .arg(core::uiText(QStringLiteral("Entfernung")), QString::number(t.rangeM, 'f', 1))
                          .arg(core::uiText(QStringLiteral("Ebene, Rauheit")), QString::number(t.hasPlane ? t.planeRmsM * 1000.0 : 0.0, 'f', 1))
                          .arg(core::uiText(QStringLiteral("Doppelklick: 360°-Ansicht öffnen. Rechtsklick: Standpunkt auswählen, Punktnummer, Ziel löschen"))));
    return it;
}

// Unter einem Scan: seine Ziele (Haken an der Zeile "Ziele" schaltet alle Ziele dieses Scans).
void ProjectBrowser::addScanTargetItems(QTreeWidgetItem* scanItem, const QString& scanId)
{
    std::vector<const core::DetectedTarget*> mine;
    for (const core::DetectedTarget& t : m_ctx.targets().targets())
        if (t.scanId == scanId)
            mine.push_back(&t);
    if (mine.empty())
        return;
    auto* head = new QTreeWidgetItem(scanItem);
    head->setText(0, core::uiText(QStringLiteral("Ziele")) + QStringLiteral(" (%1)").arg(mine.size()));
    head->setData(0, kIdRole, QStringLiteral("reg.targets:") + scanId);
    head->setData(0, kKindRole, kKindRegTargets);
    head->setData(0, kRootRole, false);
    head->setIcon(0, style()->standardIcon(QStyle::SP_DirIcon));
    head->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
    size_t on = 0;
    for (const core::DetectedTarget* t : mine) {
        on += t->visible ? 1 : 0;
        addTargetItem(head, *t);
    }
    head->setCheckState(0, on == 0 ? Qt::Unchecked : (on == mine.size() ? Qt::Checked : Qt::PartiallyChecked));
    head->setToolTip(0, core::uiText(QStringLiteral("Haken: die Ziele dieses Scans in der 3D-Ansicht zeigen")));
}

// Haken bei "Original" / "Verbessert" unter dem 360°-Bild: die gewaehlte Fassung anzeigen (genau eine ist gewaehlt)
void ProjectBrowser::onPanoVariantChanged(QTreeWidgetItem* item)
{
    const QStringList parts = item->data(0, kIdRole).toString().split(QLatin1Char('|'));
    if (parts.size() != 2)
        return;
    const QString sid = parts[0];
    const int which = parts[1].toInt();
    const bool on = item->checkState(0) == Qt::Checked;
    const core::ScanStation* st = m_ctx.stations().station(sid);
    if (!st)
        return;
    const int target = on ? which : (which == 1 ? 0 : (!st->panoramaEnhanced.isEmpty() ? 1 : 0));   // Haken weg: zur anderen Fassung
    m_ctx.stations().setPanoramaShown(sid, target);
    scheduleRebuild();                                          // Haken neu setzen, auch wenn sich nichts geaendert hat
}

// Ziel-Ids aller markierten Zielpunkte und Ansichten (ohne Doppelte)
QStringList ProjectBrowser::selectedTargetIds() const
{
    QStringList ids;
    for (QTreeWidgetItem* it : m_view->selectedItems()) {
        const int k = it->data(0, kKindRole).toInt();
        QStringList add;
        if (k == kKindRegTarget)
            add << it->data(0, kIdRole).toString();
        else if (k == kKindRegPoint)
            add = targetIdsOfPoint(it);
        for (const QString& id : add)
            if (!ids.contains(id))
                ids << id;
    }
    return ids;
}

// Loescht alle markierten Zielpunkte bzw. Ziele; bei mehreren nach Rueckfrage.
void ProjectBrowser::deleteSelectedTargets()
{
    const QStringList ids = selectedTargetIds();
    if (ids.isEmpty())
        return;
    if (ids.size() > 1 && QMessageBox::question(this, core::uiText(QStringLiteral("Ziele löschen")),
                                                core::uiText(QStringLiteral("%1 Ziele (alle markierten Zielpunkte mit ihren Ansichten) löschen?")).arg(ids.size()))
                              != QMessageBox::Yes)
        return;
    for (const QString& id : ids)
        m_ctx.targets().removeTarget(id);
}

// Ziel-Ids unter einem Zielpunkt
QStringList ProjectBrowser::targetIdsOfPoint(QTreeWidgetItem* point) const
{
    QStringList ids;
    for (int i = 0; point && i < point->childCount(); ++i)
        if (point->child(i)->data(0, kKindRole).toInt() == kKindRegTarget)
            ids << point->child(i)->data(0, kIdRole).toString();
    return ids;
}

void ProjectBrowser::onTargetItemChanged(QTreeWidgetItem* item)
{
    const int kind = item->data(0, kKindRole).toInt();
    const QString id = item->data(0, kIdRole).toString();
    const bool on = item->checkState(0) != Qt::Unchecked;
    if (kind == kKindRegTarget) {
        m_ctx.targets().setTargetVisible(id, on);
        return;
    }
    if (kind == kKindRegPoint) {
        m_ctx.targets().setTargetsVisible(targetIdsOfPoint(item), on);
        return;
    }
    QStringList ids;
    const QString scanId = id.startsWith(QStringLiteral("reg.targets:")) ? id.mid(QStringLiteral("reg.targets:").size()) : QString();
    for (const core::DetectedTarget& t : m_ctx.targets().targets())
        if (scanId.isEmpty() || t.scanId == scanId)
            ids << t.id;
    m_ctx.targets().setTargetsVisible(ids, on);
}

// Sammelpunkt "Schnitte": alle Schnitte des Projekts; Haken = Ebene in der 3D-Ansicht, Doppelklick = Schnittfenster.
void ProjectBrowser::addSectionsRoot()
{
    const auto& secs = m_ctx.sections().sections();
    auto* root = new QTreeWidgetItem(m_view);
    root->setText(0, core::uiText(QStringLiteral("Schnitte")) + QStringLiteral(" (%1)").arg(secs.size()));
    root->setData(0, kIdRole, QStringLiteral("root.sections"));
    root->setData(0, kKindRole, kKindSectionRoot);
    root->setData(0, kRootRole, true);
    root->setIcon(0, style()->standardIcon(QStyle::SP_DirIcon));
    root->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    root->setToolTip(0, core::uiText(QStringLiteral("Schnitte durch die Punktwolke. Rechtsklick: Schnitt anlegen")));
    QFont f = root->font(0);
    f.setBold(true);
    root->setFont(0, f);
    if (secs.empty()) {
        auto* none = new QTreeWidgetItem(root);
        none->setText(0, core::uiText(QStringLiteral("Noch keine Schnitte – Rechtsklick: Schnitt anlegen")));
        none->setData(0, kIdRole, QStringLiteral("sections.none"));
        none->setData(0, kKindRole, kKindSectionRoot);
        none->setData(0, kRootRole, false);
        none->setFlags(Qt::ItemIsEnabled);
    }
    const QLocale loc;
    const core::CoordinateSystem& cs = m_ctx.coordinateSystems().active();            // Anzeige im aktiven Koordinatensystem
    for (const core::Section& s : secs) {
        auto* it = new QTreeWidgetItem(root);
        if (s.kind == 1)
            it->setText(0, QStringLiteral("%1  ·  ").arg(s.name) + core::uiText(QStringLiteral("senkrecht"))
                               + QStringLiteral(" %1°, %2 m ").arg(loc.toString(std::fmod(s.azimuth - cs.yawDeg, 360.0), 'f', 1), loc.toString(s.width, 'f', 3))
                               + core::uiText(QStringLiteral("breit")));
        else
            it->setText(0, QStringLiteral("%1  ·  Z %2 m, %3 m ").arg(s.name, loc.toString(s.z - cs.oz, 'f', 3), loc.toString(s.width, 'f', 3))
                               + core::uiText(QStringLiteral("breit")));
        it->setData(0, kIdRole, s.id);
        it->setData(0, kKindRole, kKindSection);
        it->setData(0, kRootRole, false);
        it->setIcon(0, style()->standardIcon(QStyle::SP_FileDialogDetailedView));
        it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        it->setCheckState(0, s.visible ? Qt::Checked : Qt::Unchecked);
        it->setToolTip(0, core::uiText(QStringLiteral("Doppelklick öffnet das Schnittfenster. Haken: Schnittebene in der 3D-Ansicht zeigen. Rechtsklick: umbenennen, Breite, löschen")));
    }
}

// Sammelpunkt "Koordinatensysteme": Standardsystem (Projektkoordinaten) und eigene; Doppelklick aktiviert.
void ProjectBrowser::addCoordinateRoot()
{
    const auto& all = m_ctx.coordinateSystems().systems();
    auto* root = new QTreeWidgetItem(m_view);
    root->setText(0, core::uiText(QStringLiteral("Koordinatensysteme")) + QStringLiteral(" (%1)").arg(all.size()));
    root->setData(0, kIdRole, QStringLiteral("root.coordsys"));
    root->setData(0, kKindRole, kKindCsRoot);
    root->setData(0, kRootRole, true);
    root->setIcon(0, style()->standardIcon(QStyle::SP_DirIcon));
    root->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    root->setToolTip(0, core::uiText(QStringLiteral("Koordinatensysteme: Die Punkte behalten ihre internen Koordinaten, das aktive System gilt für Anzeige und Export. Rechtsklick: automatisch erzeugen oder neu anlegen")));
    QFont f = root->font(0);
    f.setBold(true);
    root->setFont(0, f);
    const QLocale loc;
    const QString activeId = m_ctx.coordinateSystems().activeId();
    for (const core::CoordinateSystem& c : all) {
        auto* it = new QTreeWidgetItem(root);
        const bool act = c.id == activeId;
        QString text = c.name;
        if (m_ctx.coordinateSystems().isStandard(c.id))
            text += QStringLiteral("  ·  ") + core::uiText(QStringLiteral("aus dem Einlesen der Standpunkte"));
        else
            text += QStringLiteral("  ·  ") + core::uiText(QStringLiteral("Drehung")) + QStringLiteral(" %1°").arg(loc.toString(std::fmod(c.yawDeg, 360.0), 'f', 2))
                    + (c.is3D() ? QStringLiteral("  ·  3D (Neigung %1°, Rollen %2°)").arg(loc.toString(c.pitchDeg, 'f', 2), loc.toString(c.rollDeg, 'f', 2)) : QString());
        if (act)
            text += QStringLiteral("  ·  ") + core::uiText(QStringLiteral("aktiv"));
        it->setText(0, text);
        it->setData(0, kIdRole, c.id);
        it->setData(0, kKindRole, kKindCs);
        it->setData(0, kRootRole, false);
        it->setIcon(0, style()->standardIcon(act ? QStyle::SP_DialogApplyButton : QStyle::SP_FileDialogContentsView));
        it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        if (act) {
            QFont fi = it->font(0);
            fi.setBold(true);
            it->setFont(0, fi);
        }
        it->setToolTip(0, m_ctx.coordinateSystems().isStandard(c.id)
                              ? core::uiText(QStringLiteral("Standard: das Koordinatensystem, das beim Einlesen der Standpunkte entstanden ist (Projektkoordinaten, Ursprung 0/0/0, keine Drehung). Es ist immer vorhanden und lässt sich nicht ändern. Doppelklick aktiviert."))
                              : core::uiText(QStringLiteral("Ursprung (Projektkoordinaten)")) + QStringLiteral(": X %1  Y %2  Z %3\n").arg(loc.toString(c.ox, 'f', 3), loc.toString(c.oy, 'f', 3), loc.toString(c.oz, 'f', 3))
                                    + core::uiText(QStringLiteral("Doppelklick aktiviert, Rechtsklick: bearbeiten, umbenennen, löschen")));
    }
}

// Sammelpunkt "Klassen": je Klasse Farbfeld (Doppelklick aendert die Farbe) und Haken (in der Ansicht zeigen).
void ProjectBrowser::addClassRoot()
{
    bool classified = false;
    for (const auto& ds : m_ctx.data().datasets()) {
        if (ds.octree && ds.octree->hasClasses())
            classified = true;
        for (const auto& c : ds.chunks)
            if (!c->classId.empty())
                classified = true;
    }
    auto* root = new QTreeWidgetItem(m_view);
    QString text = core::uiText(QStringLiteral("Klassen"));
    if (!classified)
        text += QStringLiteral("  ·  ") + core::uiText(QStringLiteral("noch nicht klassifiziert"));
    root->setText(0, text);
    root->setData(0, kIdRole, QStringLiteral("root.classes"));
    root->setData(0, kKindRole, kKindClassRoot);
    root->setData(0, kRootRole, true);
    root->setIcon(0, style()->standardIcon(QStyle::SP_DirIcon));
    root->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    root->setToolTip(0, core::uiText(QStringLiteral("Klassen der Punkte: Boden, Bauten, Vegetation, Überirdisch. Haken blendet die Klasse in der Ansicht ein oder aus, Doppelklick ändert die Farbe. Rechtsklick: Klassifizieren")));
    QFont f = root->font(0);
    f.setBold(true);
    root->setFont(0, f);
    for (uint8_t cid : core::standardClasses()) {
        auto* it = new QTreeWidgetItem(root);
        const QString suffix = QString::fromLatin1(core::classKeySuffix(cid));
        const QColor col(m_ctx.settings().stringValue(QStringLiteral("view/classColor") + suffix));
        const auto def = core::classColor(cid);
        it->setText(0, QString::fromUtf8(core::classNameUtf8(cid).c_str()));
        it->setIcon(0, swatchIcon(col.isValid() ? col : QColor(def[0], def[1], def[2])));
        it->setData(0, kIdRole, QString::number(cid));
        it->setData(0, kKindRole, kKindClass);
        it->setData(0, kRootRole, false);
        it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        it->setCheckState(0, m_ctx.settings().boolValue(QStringLiteral("view/showClass") + suffix) ? Qt::Checked : Qt::Unchecked);
        it->setToolTip(0, core::uiText(QStringLiteral("Haken: Klasse in der Ansicht zeigen. Doppelklick: Farbe ändern. Wirkt, sobald die Punktwolke klassifiziert ist (Punkte > Klassifizieren).")));
    }
}

// Sammelpunkt "Papierkorb": je Scan mit gelöschten Punkten ein Eintrag (Anzahl). Rechtsklick: wiederherstellen / endgültig löschen.
// Die Polylinien aus den Schnittfenstern haengen als Unterknoten je Layer (LINIE) am bestehenden Knoten "CAD (Objekte)"
// (Wurzel der Kategorie CAD im Projektbaum). Doppelklick auf eine Linie oeffnet das Schnittfenster, in dem sie entstand.
void ProjectBrowser::addCadRoot()
{
    const auto& lines = m_ctx.cad().lines();
    QTreeWidgetItem* root = nullptr;
    for (int i = 0; i < m_view->topLevelItemCount() && !root; ++i)
        if (m_view->topLevelItem(i)->data(0, kIdRole).toString() == core::ProjectTree::rootId(core::Category::Cad))
            root = m_view->topLevelItem(i);
    if (!root || lines.empty())
        return;
    root->setToolTip(0, core::uiText(QStringLiteral("CAD-Objekte und CAD-Linien (Polylinien aus den Schnittfenstern: „Linie zeichnen“ oder „Linie automatisch“).")));
    QStringList layers;
    for (const core::CadLine& l : lines)
        if (!layers.contains(l.layer))
            layers << l.layer;
    layers.sort();
    const QLocale loc;
    for (const QString& layer : layers) {
        int n = 0;
        for (const core::CadLine& l : lines)
            n += l.layer == layer ? 1 : 0;
        auto* ln = new QTreeWidgetItem(root);
        ln->setText(0, QStringLiteral("%1 (%2)").arg(layer).arg(n));
        ln->setData(0, kIdRole, QStringLiteral("cad.layer:") + layer);
        ln->setData(0, kKindRole, kKindCadLayer);
        ln->setData(0, kRootRole, false);
        ln->setIcon(0, style()->standardIcon(QStyle::SP_DirIcon));
        ln->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        for (const core::CadLine& l : lines) {
            if (l.layer != layer)
                continue;
            auto* it = new QTreeWidgetItem(ln);
            const core::Section* sec = m_ctx.sections().find(l.sectionId);
            it->setText(0, QStringLiteral("%1  ·  %2 ").arg(l.name).arg(l.pts.size()) + core::uiText(QStringLiteral("Punkte"))
                               + QStringLiteral(", %1 m").arg(loc.toString(core::CadManager::length(l), 'f', 3))
                               + (l.closed ? QStringLiteral(", ") + core::uiText(QStringLiteral("geschlossen")) : QString())
                               + (sec ? QStringLiteral("  ·  ") + sec->name : QString())
                               + (l.automatic ? QStringLiteral("  ·  ") + core::uiText(QStringLiteral("automatisch")) : QString()));
            it->setData(0, kIdRole, l.id);
            it->setData(0, kKindRole, kKindCadLine);
            it->setData(0, kRootRole, false);
            it->setIcon(0, style()->standardIcon(QStyle::SP_FileDialogContentsView));
            it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            it->setToolTip(0, core::uiText(QStringLiteral("Doppelklick öffnet das Schnittfenster der Linie. Rechtsklick: umbenennen, Layer, schließen, löschen")));
        }
    }
}

void ProjectBrowser::addTrashRoot()
{
    struct Entry { QString id, name; uint64_t trashed; };
    std::vector<Entry> entries;
    uint64_t total = 0;
    for (const auto& ds : m_ctx.data().datasets()) {
        if (!ds.octree || !ds.octree->hasClasses())
            continue;
        uint64_t tr = 0, pu = 0;
        ds.octree->classByteCounts(tr, pu);
        if (tr == 0)
            continue;
        QString name = ds.displayName.isEmpty() ? QFileInfo(ds.sourceFile).fileName() : ds.displayName;
        if (name.isEmpty())
            name = ds.datasetId;
        entries.push_back({ds.datasetId, name, tr});
        total += tr;
    }
    auto* root = new QTreeWidgetItem(m_view);
    QString text = core::uiText(QStringLiteral("Papierkorb"));
    text += QStringLiteral("  ·  ") + (entries.empty() ? core::uiText(QStringLiteral("leer")) : QLocale().toString(static_cast<qulonglong>(total)) + QStringLiteral(" ") + core::uiText(QStringLiteral("Punkte")));
    root->setText(0, text);
    root->setData(0, kIdRole, QStringLiteral("root.trash"));
    root->setData(0, kKindRole, kKindTrashRoot);
    root->setData(0, kRootRole, true);
    root->setIcon(0, style()->standardIcon(QStyle::SP_TrashIcon));
    root->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    root->setToolTip(0, core::uiText(QStringLiteral("Gelöschte Punkte (Punkte > Auswahl löschen). Rechtsklick: wiederherstellen oder endgültig löschen.")));
    QFont f = root->font(0);
    f.setBold(true);
    root->setFont(0, f);
    // Je Loeschvorgang ein Knoten mit den betroffenen Scans; Punkte ohne Eintrag im Protokoll (aeltere Projekte) darunter gesammelt
    const auto nameOf = [this](const QString& id) {
        const auto* ds = m_ctx.data().dataset(id);
        QString n = ds ? (ds->displayName.isEmpty() ? QFileInfo(ds->sourceFile).fileName() : ds->displayName) : QString();
        return n.isEmpty() ? id : n;
    };
    std::map<QString, uint64_t> logged;                    // Punkte je Scan, die das Protokoll erklaert (hoechstens die tatsaechlich im Papierkorb)
    for (const auto& d : m_ctx.trashLog().deletions()) {
        uint64_t sum = 0;
        for (const auto& part : d.parts)
            sum += part.count;
        auto* dn = new QTreeWidgetItem(root);
        dn->setText(0, d.name + QStringLiteral("  ·  ") + QLocale().toString(static_cast<qulonglong>(sum)) + QStringLiteral(" ")
                           + core::uiText(QStringLiteral("Punkte")) + QStringLiteral("  ·  ") + QLocale().toString(d.time, QLocale::ShortFormat));
        dn->setData(0, kIdRole, d.id);
        dn->setData(0, kKindRole, kKindTrashDeletion);
        dn->setData(0, kRootRole, false);
        dn->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        dn->setToolTip(0, core::uiText(QStringLiteral("Ein Löschvorgang (Auswahl löschen). Rechtsklick: wiederherstellen.")));
        for (const auto& part : d.parts) {
            logged[part.scanId] += part.count;
            auto* sn = new QTreeWidgetItem(dn);
            sn->setText(0, nameOf(part.scanId) + QStringLiteral("  ·  ") + QLocale().toString(static_cast<qulonglong>(part.count)) + QStringLiteral(" ")
                               + core::uiText(QStringLiteral("Punkte")));
            sn->setData(0, kIdRole, d.id + QLatin1Char('|') + part.scanId);
            sn->setData(0, kKindRole, kKindTrashDelScan);
            sn->setData(0, kRootRole, false);
            sn->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            sn->setToolTip(0, core::uiText(QStringLiteral("Rechtsklick: diese Punkte wiederherstellen.")));
        }
    }
    QTreeWidgetItem* rest = nullptr;
    for (Entry& e : entries) {
        const uint64_t l = logged.count(e.id) ? logged[e.id] : 0;
        if (l >= e.trashed)
            continue;
        e.trashed -= l;
        if (!rest) {
            rest = new QTreeWidgetItem(root);
            rest->setText(0, core::uiText(QStringLiteral("Ohne Zuordnung")));
            rest->setData(0, kIdRole, QStringLiteral("trash.unassigned"));
            rest->setData(0, kKindRole, kKindTrashRoot + 100);   // reiner Sammelknoten ohne Menue
            rest->setData(0, kRootRole, false);
            rest->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            rest->setToolTip(0, core::uiText(QStringLiteral("Punkte im Papierkorb, die zu keinem protokollierten Löschvorgang gehören (z. B. aus einer älteren Projektdatei).")));
        }
        auto* it = new QTreeWidgetItem(rest);
        it->setText(0, e.name + QStringLiteral("  ·  ") + QLocale().toString(static_cast<qulonglong>(e.trashed)) + QStringLiteral(" ") + core::uiText(QStringLiteral("Punkte")));
        it->setData(0, kIdRole, e.id);
        it->setData(0, kKindRole, kKindTrash);
        it->setData(0, kRootRole, false);
        it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        it->setToolTip(0, core::uiText(QStringLiteral("Rechtsklick: wiederherstellen oder endgültig löschen.")));
    }
}

void ProjectBrowser::editClassColor(int classId)
{
    const QString key = QStringLiteral("view/classColor") + QString::fromLatin1(core::classKeySuffix(static_cast<uint8_t>(classId)));
    const QColor cur(m_ctx.settings().stringValue(key));
    const QColor c = QColorDialog::getColor(cur.isValid() ? cur : QColor(Qt::gray), this,
                                            core::uiText(QStringLiteral("Farbe der Klasse")) + QStringLiteral(" ") + QString::fromUtf8(core::classNameUtf8(static_cast<uint8_t>(classId)).c_str()));
    if (c.isValid())
        m_ctx.settings().setValue(key, c.name());
}

void ProjectBrowser::editScanColor(const QString& datasetId)
{
    const core::ScanStation* st = m_ctx.stations().stationOfScan(datasetId);
    if (!st)
        return;
    const QColor c = QColorDialog::getColor(QColor(st->color.r, st->color.g, st->color.b), this, core::uiText(QStringLiteral("Scanfarbe")));
    if (c.isValid())
        m_ctx.stations().setColor(st->internalId, base::Rgb8{static_cast<uint8_t>(c.red()), static_cast<uint8_t>(c.green()), static_cast<uint8_t>(c.blue())});
}

// Neues Koordinatensystem anlegen (id leer) oder Ursprung/Winkel eines vorhandenen aendern.
void ProjectBrowser::editCoordinateSystem(const QString& id)
{
    const core::CoordinateSystem* c = id.isEmpty() ? nullptr : m_ctx.coordinateSystems().find(id);
    QDialog dlg(this);
    dlg.setWindowTitle(core::uiText(c ? QStringLiteral("Koordinatensystem bearbeiten") : QStringLiteral("Neues Koordinatensystem")));
    auto* form = new QFormLayout(&dlg);
    auto* name = new QLineEdit(c ? c->name : QString(), &dlg);
    auto spin = [&](double v, double lo, double hi, int dec, const QString& suffix) {
        auto* sp = new QDoubleSpinBox(&dlg);
        sp->setRange(lo, hi); sp->setDecimals(dec); sp->setSuffix(suffix);
        sp->setValue(v);
        return sp;
    };
    auto* ox = spin(c ? c->ox : 0.0, -1e9, 1e9, 3, QStringLiteral(" m"));
    auto* oy = spin(c ? c->oy : 0.0, -1e9, 1e9, 3, QStringLiteral(" m"));
    auto* oz = spin(c ? c->oz : 0.0, -1e6, 1e6, 3, QStringLiteral(" m"));
    auto* yaw = spin(c ? c->yawDeg : 0.0, -360.0, 360.0, 3, QStringLiteral(" °"));
    yaw->setToolTip(core::uiText(QStringLiteral("Richtung der X-Achse des neuen Systems, von der internen X-Achse gegen den Uhrzeigersinn (von oben gesehen).")));
    form->addRow(core::uiText(QStringLiteral("Name:")), name);
    form->addRow(core::uiText(QStringLiteral("Ursprung X (intern):")), ox);
    form->addRow(core::uiText(QStringLiteral("Ursprung Y (intern):")), oy);
    form->addRow(core::uiText(QStringLiteral("Ursprung Z (intern):")), oz);
    form->addRow(core::uiText(QStringLiteral("Drehung um Z:")), yaw);
    auto* pitch = spin(c ? c->pitchDeg : 0.0, -90.0, 90.0, 3, QStringLiteral(" °"));
    auto* roll = spin(c ? c->rollDeg : 0.0, -180.0, 180.0, 3, QStringLiteral(" °"));
    pitch->setToolTip(core::uiText(QStringLiteral("Nur für 3D-Systeme: Neigung der X-Achse gegen die Waagerechte. 0 = Z-Achse senkrecht.")));
    roll->setToolTip(core::uiText(QStringLiteral("Nur für 3D-Systeme: Drehung um die eigene X-Achse. 0 = Z-Achse senkrecht.")));
    form->addRow(core::uiText(QStringLiteral("Neigung (3D):")), pitch);
    form->addRow(core::uiText(QStringLiteral("Rollen (3D):")), roll);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    form->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted)
        return;
    if (c) {
        m_ctx.coordinateSystems().rename(id, name->text());
        m_ctx.coordinateSystems().update(id, ox->value(), oy->value(), oz->value(), yaw->value(), pitch->value(), roll->value());
    } else {
        m_ctx.coordinateSystems().add(name->text(), ox->value(), oy->value(), oz->value(), yaw->value(), false, pitch->value(), roll->value());
    }
}

void ProjectBrowser::renameSection(const QString& id)
{
    const core::Section* s = m_ctx.sections().find(id);
    if (!s)
        return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, core::uiText(QStringLiteral("Schnitt umbenennen")), core::uiText(QStringLiteral("Name:")),
                                               QLineEdit::Normal, s->name, &ok);
    if (ok && !name.trimmed().isEmpty())
        m_ctx.sections().setName(id, name.trimmed());
}

// Sammelpunkt "Registrierung": Referenzscan, Gruppen und (spaeter) Ziele des Projekts.
void ProjectBrowser::addRegistrationRoot()
{
    const core::RegistrationManager& reg = m_ctx.registration();
    auto make = [&](QTreeWidgetItem* parent, const QString& text, const QString& id, int kind, bool root, QStyle::StandardPixmap icon,
                    const QString& tip) {
        auto* it = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_view);
        it->setText(0, text);
        it->setData(0, kIdRole, id);
        it->setData(0, kKindRole, kind);
        it->setData(0, kRootRole, root);
        it->setIcon(0, style()->standardIcon(icon));
        it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        it->setToolTip(0, tip);
        return it;
    };
    QTreeWidgetItem* rroot = make(nullptr, core::uiText(QStringLiteral("Registrierung")), kRegRootId, kKindRegRoot, true, QStyle::SP_DirIcon,
                                  core::uiText(QStringLiteral("Referenzscan, Gruppen und Ziele für die Registrierung der Scans")));
    QFont f = rroot->font(0);
    f.setBold(true);
    rroot->setFont(0, f);

    // Referenzscans: festgehaltene Scans (auch ueber eine festgehaltene Gruppe)
    const QStringList fixedScans = reg.fixedScans();
    QTreeWidgetItem* refRoot = make(rroot, core::uiText(QStringLiteral("Referenzscans")) + QStringLiteral(" (%1)").arg(fixedScans.size()),
                                    QString(), kKindRegRef, false, QStyle::SP_DirIcon,
                                    core::uiText(QStringLiteral("Festgehaltene Scans bleiben bei der Registrierung an ihrem Platz. Festhalten: Rechtsklick auf einen Scan oder seine Registrierung.")));
    for (const QString& id : fixedScans) {
        const core::TreeNode* n = m_ctx.tree().findObject(id);
        make(refRoot, n ? n->name : id, id, kKindRegRef, false, QStyle::SP_FileDialogDetailedView,
             core::uiText(QStringLiteral("Festgehalten. Rechtsklick: Festhaltung aufheben; Doppelklick öffnet die Transformation.")));
    }

    if (fixedScans.isEmpty()) {
        auto* none = new QTreeWidgetItem(refRoot);
        none->setText(0, core::uiText(QStringLiteral("Noch keine Referenzscans – Rechtsklick auf einen Scan: festhalten")));
        none->setData(0, kIdRole, QStringLiteral("reg.ref.none"));
        none->setData(0, kKindRole, kKindRegTargets);
        none->setData(0, kRootRole, false);
        none->setFlags(Qt::ItemIsEnabled);
    }

    // Gruppen
    const auto& groups = reg.groups();
    QTreeWidgetItem* gRoot = make(rroot, core::uiText(QStringLiteral("Gruppen")) + QStringLiteral(" (%1)").arg(groups.size()),
                                  QStringLiteral("reg.groups"), kKindRegTargets, false, QStyle::SP_DirIcon,
                                  core::uiText(QStringLiteral("Gruppen von Scans, die gemeinsam bewegt werden")));
    for (const core::RegistrationGroup& g : groups) {
        const QString text = QStringLiteral("%1 (%2 ").arg(g.name).arg(reg.members(g.id).size())
                             + core::uiText(QStringLiteral("Scans")) + QStringLiteral(")")
                             + (g.fixed ? core::uiText(QStringLiteral(" · fixiert")) : QString());
        make(gRoot, text, g.id, kKindRegGroup, false, QStyle::SP_FileDialogContentsView,
             core::uiText(QStringLiteral("Doppelklick öffnet die Gruppentransformation")));
    }

    // Ziele: Platzhalter, bis Vorlagen und Zielerkennung vorhanden sind
    QTreeWidgetItem* tRoot = make(rroot, core::uiText(QStringLiteral("Ziele")), QStringLiteral("reg.targets"), kKindRegTargets, false,
                                  QStyle::SP_DirIcon,
                                  core::uiText(QStringLiteral("Erkannte Zielmarken (Papiertargets, Kugeln)")));
    const auto& found = m_ctx.targets().targets();
    tRoot->setText(0, core::uiText(QStringLiteral("Ziele")) + QStringLiteral(" (%1)").arg(found.size()));
    if (found.empty()) {
        auto* none = new QTreeWidgetItem(tRoot);
        none->setText(0, core::uiText(QStringLiteral("Noch keine Ziele")));
        none->setData(0, kIdRole, QStringLiteral("reg.targets.none"));
        none->setData(0, kKindRole, kKindRegTargets);
        none->setData(0, kRootRole, false);
        none->setFlags(Qt::ItemIsEnabled);
    }
    // Zielpunkte: Ziele mit gleicher Punktnummer bilden einen Zielpunkt, darunter die 360°-Ansichten der Standpunkte
    {
        std::vector<QString> keys;                              // Reihenfolge des ersten Auftretens
        std::map<QString, std::vector<const core::DetectedTarget*>> byKey;
        for (const core::DetectedTarget& t : found) {
            const QString nr = t.number.trimmed();
            const QString key = nr.isEmpty() ? QStringLiteral("#") + t.id : nr;
            if (!byKey.count(key))
                keys.push_back(key);
            byKey[key].push_back(&t);
        }
        std::stable_sort(keys.begin(), keys.end(), [](const QString& a, const QString& b) {
            const bool an = a.startsWith(QLatin1Char('#')), bn = b.startsWith(QLatin1Char('#'));
            if (an != bn)
                return bn;                                      // nummerierte zuerst
            return QString::compare(a, b, Qt::CaseInsensitive) < 0 && !an;
        });
        tRoot->setText(0, core::uiText(QStringLiteral("Ziele")) + QStringLiteral(" (%1 ").arg(keys.size())
                              + core::uiText(QStringLiteral("Zielpunkte")) + QStringLiteral(", %1 ").arg(found.size())
                              + core::uiText(QStringLiteral("Ansichten")) + QStringLiteral(")"));
        for (const QString& key : keys) {
            const auto& list = byKey[key];
            const bool unnumbered = key.startsWith(QLatin1Char('#'));
            auto* pt = new QTreeWidgetItem(tRoot);
            pt->setText(0, (unnumbered ? core::uiText(QStringLiteral("Zielpunkt ohne Nummer")) + QStringLiteral(" (") + key.mid(1) + QStringLiteral(")")
                                       : core::uiText(QStringLiteral("Zielpunkt")) + QStringLiteral(" ") + key)
                              + QStringLiteral("  ·  %1 ").arg(list.size()) + core::uiText(QStringLiteral("Standpunkt(e)")));
            pt->setData(0, kIdRole, QStringLiteral("reg.pt:") + key);
            pt->setData(0, kKindRole, kKindRegPoint);
            pt->setData(0, kRootRole, false);
            pt->setIcon(0, style()->standardIcon(QStyle::SP_DialogApplyButton));
            pt->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            pt->setToolTip(0, core::uiText(QStringLiteral("Alle Ziele mit dieser Punktnummer. Rechtsklick: alle Standpunkte auswählen, Nummer ändern, löschen")));
            size_t on = 0;
            for (const core::DetectedTarget* t : list) {
                on += t->visible ? 1 : 0;
                addTargetItem(pt, *t, true);
            }
            pt->setCheckState(0, on == 0 ? Qt::Unchecked : (on == list.size() ? Qt::Checked : Qt::PartiallyChecked));
        }
    }
    {
        size_t on = 0;
        for (const core::DetectedTarget& t : found)
            on += t.visible ? 1 : 0;
        tRoot->setFlags(tRoot->flags() | Qt::ItemIsUserCheckable);
        tRoot->setCheckState(0, found.empty() || on == 0 ? Qt::Unchecked : (on == found.size() ? Qt::Checked : Qt::PartiallyChecked));
        tRoot->setToolTip(0, core::uiText(QStringLiteral("Haken: erkannte Ziele in der 3D-Ansicht zeigen")));
    }

    // Vorlagen
    const auto& templates = m_ctx.targets().templates();
    QTreeWidgetItem* vRoot = make(rroot, core::uiText(QStringLiteral("Vorlagen")) + QStringLiteral(" (%1)").arg(templates.size()),
                                  QStringLiteral("reg.templates"), kKindRegTargets, false, QStyle::SP_DirIcon,
                                  core::uiText(QStringLiteral("Bilder von Zielmarken, nach denen gesucht wird. Rechtsklick: Vorlage einlesen")));
    for (const core::TargetTemplate& t : templates) {
        const QString text = QStringLiteral("%1 (%2 mm)").arg(t.name).arg(t.squareM * 1000.0, 0, 'f', 1);
        make(vRoot, text, t.id, kKindRegTemplate, false, QStyle::SP_FileDialogContentsView,
             core::uiText(QStringLiteral("Doppelklick öffnet die Vorlage zum Bearbeiten")));
    }

    // Berichte: PDF zu jeder Registrierung, die angewendet wurde
    const auto& reports = m_ctx.reports().reports();
    QTreeWidgetItem* bRoot = make(rroot, core::uiText(QStringLiteral("Berichte")) + QStringLiteral(" (%1)").arg(reports.size()),
                                  QStringLiteral("reg.reports"), kKindRegTargets, false, QStyle::SP_DirIcon,
                                  core::uiText(QStringLiteral("PDF-Berichte der Registrierungen. Doppelklick öffnet den Bericht.")));
    if (reports.empty()) {
        auto* none = new QTreeWidgetItem(bRoot);
        none->setText(0, core::uiText(QStringLiteral("Noch keine Berichte – entstehen beim Anwenden einer Registrierung")));
        none->setData(0, kIdRole, QStringLiteral("reg.reports.none"));
        none->setData(0, kKindRole, kKindRegTargets);
        none->setData(0, kRootRole, false);
        none->setFlags(Qt::ItemIsEnabled);
    }
    for (const core::Report& r : reports) {
        const QDateTime when = QDateTime::fromString(r.created, Qt::ISODate).toLocalTime();
        QTreeWidgetItem* it = make(bRoot, r.name, r.id, kKindRegReport, false, QStyle::SP_FileIcon,
                                   core::uiText(QStringLiteral("Doppelklick öffnet den PDF-Bericht. Rechtsklick: speichern unter, umbenennen, löschen"))
                                       + (when.isValid() ? QStringLiteral("\n") + QLocale().toString(when, QLocale::ShortFormat) : QString()));
        Q_UNUSED(it);
    }
}

// Eintrag "Registrierung" unter einem Scan; aufgeklappt stehen Standpunktkoordinaten, Gruppe und Parameter darin.
void ProjectBrowser::addRegistrationItems(QTreeWidgetItem* scanItem, const QString& scanId)
{
    const core::RegistrationManager& reg = m_ctx.registration();
    const core::ScanRegistration* r = reg.registration(scanId);
    const core::ITransformModel* model = r ? reg.model(r->own.modelId) : nullptr;
    const core::RegistrationGroup* grp = r ? reg.group(r->groupId) : nullptr;

    QString summary = QStringLiteral("nicht registriert");
    if (r) {
        const core::TransformSpec ident = reg.identitySpec(r->own.modelId);
        const bool neutral = r->own.params == ident.params;
        summary = neutral ? QStringLiteral("Importlage") : (model ? model->name() : r->own.modelId);
    }
    if (grp)
        summary += QStringLiteral(" · Gruppe %1").arg(grp->name);
    if (reg.isFixed(scanId))
        summary += core::uiText(QStringLiteral(" · fixiert"));
    if (!reg.keepsHorizontal(scanId))
        summary += core::uiText(QStringLiteral(" · Neigung erlaubt"));

    auto* regItem = new QTreeWidgetItem(scanItem);
    regItem->setText(0, QStringLiteral("Registrierung (%1)").arg(summary));
    regItem->setData(0, kIdRole, scanId);
    regItem->setData(0, kKindRole, kKindReg);
    regItem->setData(0, kRootRole, false);
    regItem->setIcon(0, style()->standardIcon(QStyle::SP_FileDialogDetailedView));
    regItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    regItem->setToolTip(0, QStringLiteral("Koordinaten und Transformationsparameter dieses Scans. Doppelklick öffnet das Transformationsfenster."));

    auto line = [&](const QString& text) {
        auto* it = new QTreeWidgetItem(regItem);
        it->setText(0, text);
        it->setData(0, kIdRole, scanId);
        it->setData(0, kKindRole, kKindRegInfo);
        it->setData(0, kRootRole, false);
        it->setFlags(Qt::ItemIsEnabled);
    };
    const QLocale loc;
    const base::Vec3d o = reg.origin(scanId);
    line(QStringLiteral("Standpunkt X: %1 m").arg(loc.toString(o[0], 'f', 3)));
    line(QStringLiteral("Standpunkt Y: %1 m").arg(loc.toString(o[1], 'f', 3)));
    line(QStringLiteral("Standpunkt Z: %1 m").arg(loc.toString(o[2], 'f', 3)));
    if (r && model) {
        const auto defs = model->params();
        const int unit = m_ctx.settings().intValue(QStringLiteral("registration/angleUnit"));
        for (size_t i = 0; i < defs.size() && i < r->own.params.size(); ++i)
            line(QStringLiteral("%1 = %2").arg(defs[i].name, formatParam(defs[i], r->own.params[i], unit)));
    }
}

void ProjectBrowser::rebuild()
{
    pc::core::PerfScope perf("ProjectBrowser::rebuild", windowTitle().toStdString());
    // Auf- und Zugeklapptes merken
    QSet<QString> expanded;
    std::function<void(QTreeWidgetItem*)> collect = [&](QTreeWidgetItem* it) {
        if (it->isExpanded())
            expanded.insert(it->data(0, kIdRole).toString());
        for (int i = 0; i < it->childCount(); ++i)
            collect(it->child(i));
    };
    for (int i = 0; i < m_view->topLevelItemCount(); ++i)
        collect(m_view->topLevelItem(i));
    const QString selected = m_view->currentItem() ? m_view->currentItem()->data(0, kIdRole).toString() : QString();
    // Auch die Blaetterstellung und gewaehlte Nicht-Scan-Eintraege (z. B. ein Ziel) merken: Der Baum wird bei jeder Aenderung
    // neu aufgebaut (etwa beim Eintragen einer Punktnummer) und darf dabei nicht zum Standpunkt springen.
    const int scrollPos = m_view->verticalScrollBar() ? m_view->verticalScrollBar()->value() : 0;
    QSet<QString> keepSelected;
    for (QTreeWidgetItem* it : m_view->selectedItems())
        if (it->data(0, kKindRole).toInt() != 1)
            keepSelected.insert(it->data(0, kIdRole).toString());

    m_rebuilding = true;
    m_view->clear();
    {
    pc::core::PerfScope perfTree("  Browser: Scans/Ordner", std::to_string(m_ctx.tree().nodes().size()) + " Knoten");
    for (const core::TreeNode& n : m_ctx.tree().nodes()) {
        if (!n.isRoot())
            continue;
        auto* root = new QTreeWidgetItem(m_view);
        root->setText(0, n.name);
        root->setData(0, kIdRole, n.id);
        root->setData(0, kKindRole, 0);
        root->setData(0, kRootRole, true);
        root->setIcon(0, style()->standardIcon(QStyle::SP_DirIcon));
        root->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDropEnabled | Qt::ItemIsUserCheckable);
        setCheckStates(root, n.id, false);
        QFont f = root->font(0);
        f.setBold(true);
        root->setFont(0, f);
        const qint64 pts = pointsOf(n.id);
        if (pts > 0) {
            root->setText(1, QLocale().toString(pts));
            root->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        }
        addChildren(root, n.id);
    }

    }
    // Sammelpunkt "Ausschnitte": "Gesamt" (keine Begrenzung) und die gespeicherten Ausschnitte
    {
        const core::ViewManager& vm = m_ctx.views();
        auto* vroot = new QTreeWidgetItem(m_view);
        vroot->setText(0, QStringLiteral("Ausschnitte"));
        vroot->setData(0, kIdRole, kViewRootId);
        vroot->setData(0, kKindRole, 0);
        vroot->setData(0, kRootRole, true);
        vroot->setIcon(0, style()->standardIcon(QStyle::SP_DirIcon));
        vroot->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDropEnabled);
        QFont rootFont = vroot->font(0);
        rootFont.setBold(true);
        vroot->setFont(0, rootFont);

        auto addEntry = [&](QTreeWidgetItem* parent, const QString& id, const QString& name, int kind, Qt::CheckState check,
                            const QString& tip) {
            auto* it = new QTreeWidgetItem(parent);
            it->setText(0, name);
            it->setData(0, kIdRole, id);
            it->setData(0, kKindRole, kind);
            it->setData(0, kRootRole, false);
            it->setIcon(0, style()->standardIcon(kind == kKindAll ? QStyle::SP_ComputerIcon
                                                 : kind == kKindGroup ? QStyle::SP_DirIcon : QStyle::SP_FileDialogContentsView));
            Qt::ItemFlags fl = Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDropEnabled;
            if (kind != kKindAll)
                fl |= Qt::ItemIsUserCheckable;
            if (kind == kKindView)
                fl |= Qt::ItemIsDragEnabled;            // per Piktogramm in eine Gruppe ziehen
            it->setFlags(fl);
            it->setCheckState(0, check);                // bei "Gesamt" nur Anzeige (nicht anklickbar)
            it->setToolTip(0, tip);
            if (check != Qt::Unchecked || (kind == kKindAll && !vm.clipActive())) {
                QFont f = it->font(0);
                f.setBold(true);
                it->setFont(0, f);
            }
            return it;
        };
        addEntry(vroot, QStringLiteral("view.all"), QStringLiteral("Gesamt"), kKindAll, vm.clipActive() ? Qt::Unchecked : Qt::Checked,
                 QStringLiteral("Zeigt die gesamte Punktwolke ohne Begrenzung und schaltet alle Ausschnitte aus."));
        auto addView = [&](QTreeWidgetItem* parent, const core::SavedView& v) {
            const QString tip = QStringLiteral("%1\nX %2 … %3\nY %4 … %5\nZ %6 … %7\nDrehung %8°\n"
                                               "Häkchen: zusätzlich anzeigen. Klick: nur diesen Ausschnitt.")
                                    .arg(v.name)
                                    .arg(v.box[0], 0, 'f', 2).arg(v.box[1], 0, 'f', 2)
                                    .arg(v.box[2], 0, 'f', 2).arg(v.box[3], 0, 'f', 2)
                                    .arg(v.box[4], 0, 'f', 2).arg(v.box[5], 0, 'f', 2)
                                    .arg(v.yaw * 180.0 / 3.14159265358979323846, 0, 'f', 1);
            addEntry(parent, v.id, v.name, kKindView, vm.isActive(v.id) ? Qt::Checked : Qt::Unchecked, tip);
        };
        for (const core::ViewGroup& g : vm.groups()) {
            const std::vector<QString> ids = vm.viewsOfGroup(g.id);
            size_t on = 0;
            for (const QString& id : ids)
                on += vm.isActive(id) ? 1 : 0;
            const Qt::CheckState gs = on == 0 ? Qt::Unchecked : (on == ids.size() ? Qt::Checked : Qt::PartiallyChecked);
            QTreeWidgetItem* gi = addEntry(vroot, g.id, g.name, kKindGroup, gs,
                                           QStringLiteral("Gruppe: Häkchen schaltet alle Ausschnitte darin ein oder aus. "
                                                          "Klick: nur diese Gruppe."));
            for (const core::SavedView& v : vm.views())
                if (v.groupId == g.id)
                    addView(gi, v);
        }
        for (const core::SavedView& v : vm.views())
            if (v.groupId.isEmpty())
                addView(vroot, v);
    }

    {
        pc::core::PerfScope p("  Browser: Registrierung/Koordinaten/Klassen/Papierkorb/Schnitte/CAD");
        addRegistrationRoot();
        addCoordinateRoot();
        addClassRoot();
        addTrashRoot();
        addSectionsRoot();
        addCadRoot();
    }

    // Zusaetzliches Projektfenster: nur die Teilbaeume ab den Basisknoten (jeder Knoten selbst ist eine Wurzel).
    if (!m_baseIds.isEmpty()) {
        QList<QTreeWidgetItem*> found;
        std::function<void(QTreeWidgetItem*, const QString&)> find = [&](QTreeWidgetItem* it, const QString& want) {
            if (it->data(0, kIdRole).toString() == want) {
                found.append(it);
                return;
            }
            for (int i = 0; i < it->childCount(); ++i)
                find(it->child(i), want);
        };
        for (const QString& want : m_baseIds)
            for (int i = 0; i < m_view->topLevelItemCount(); ++i)
                find(m_view->topLevelItem(i), want);
        // Liegt ein gewaehlter Knoten unter einem anderen gewaehlten, nur den oberen zeigen
        QList<QTreeWidgetItem*> top;
        for (QTreeWidgetItem* it : found) {
            bool covered = false;
            for (QTreeWidgetItem* p = it->parent(); p && !covered; p = p->parent())
                covered = found.contains(p);
            if (!covered && !top.contains(it))
                top.append(it);
        }
        for (QTreeWidgetItem* it : top) {
            if (QTreeWidgetItem* parent = it->parent())
                parent->takeChild(parent->indexOfChild(it));
            else
                m_view->takeTopLevelItem(m_view->indexOfTopLevelItem(it));
        }
        m_view->clear();
        for (QTreeWidgetItem* it : top) {
            m_view->addTopLevelItem(it);
            it->setData(0, kRootRole, true);                   // beim ersten Aufbau aufgeklappt
        }
    }

    std::function<void(QTreeWidgetItem*)> restore = [&](QTreeWidgetItem* it) {
        const QString id = it->data(0, kIdRole).toString();
        if (expanded.contains(id) || (!m_built && it->data(0, kRootRole).toBool()) || id == m_pendingExpand)
            it->setExpanded(true);
        if (id == selected)
            m_view->setCurrentItem(it);
        for (int i = 0; i < it->childCount(); ++i)
            restore(it->child(i));
    };
    for (int i = 0; i < m_view->topLevelItemCount(); ++i)
        restore(m_view->topLevelItem(i));
    m_built = true;
    m_pendingExpand.clear();
    m_rebuilding = false;
    if (m_ctx.selection().count() > 0)
        applySelectionImpl(false);                  // Auswahl der Scans wieder anzeigen, aber nicht dorthin blaettern
    if (!keepSelected.isEmpty()) {
        const bool wasSyncing = m_syncing;
        m_syncing = true;                           // nur die Anzeige, die Scan-Auswahl bleibt unberuehrt
        std::function<void(QTreeWidgetItem*)> reselect = [&](QTreeWidgetItem* it) {
            if (it->data(0, kKindRole).toInt() != 1 && keepSelected.contains(it->data(0, kIdRole).toString()))
                it->setSelected(true);
            for (int i = 0; i < it->childCount(); ++i)
                reselect(it->child(i));
        };
        for (int i = 0; i < m_view->topLevelItemCount(); ++i)
            reselect(m_view->topLevelItem(i));
        m_syncing = wasSyncing;
    }
    emitSelectedObjects();                          // Eigenschaftenfenster: die wiederhergestellte Auswahl melden (der Neuaufbau hat sie kurz geleert)
    // Blaetterstellung wiederherstellen (der Baum ist erst nach dem Layout voll hoch, daher auch noch einmal spaeter)
    if (QScrollBar* sb = m_view->verticalScrollBar()) {
        sb->setValue(scrollPos);
        QPointer<ProjectBrowser> self(this);
        QTimer::singleShot(0, this, [self, scrollPos] {
            if (self && self->m_view && self->m_view->verticalScrollBar())
                self->m_view->verticalScrollBar()->setValue(scrollPos);
        });
    }
}

void ProjectBrowser::applySelectionToTree()
{
    applySelectionImpl(true);
}

void ProjectBrowser::applySelectionImpl(bool scroll)
{
    if (m_syncing || m_rebuilding || !m_view)
        return;
    m_syncing = true;
    const auto& sel = m_ctx.selection();
    m_view->clearSelection();
    QTreeWidgetItem* first = nullptr;
    std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* it) {
        if (it->data(0, kKindRole).toInt() == 1) {
            const core::TreeNode* n = m_ctx.tree().node(it->data(0, kIdRole).toString());
            const core::ScanStation* st = n ? m_ctx.stations().stationOfScan(n->objectId) : nullptr;
            if (st && sel.isSelected(st->internalId)) {
                it->setSelected(true);
                for (QTreeWidgetItem* p = it->parent(); p; p = p->parent())
                    p->setExpanded(true);
                if (!first)
                    first = it;
            }
        }
        for (int i = 0; i < it->childCount(); ++i)
            walk(it->child(i));
    };
    for (int i = 0; i < m_view->topLevelItemCount(); ++i)
        walk(m_view->topLevelItem(i));
    if (first && scroll)
        m_view->scrollToItem(first);
    m_syncing = false;
}

void ProjectBrowser::applyTreeToSelection()
{
    if (m_syncing || m_rebuilding || !m_view)
        return;
    QSet<QString> ids;
    bool anyObject = false;
    for (QTreeWidgetItem* it : m_view->selectedItems()) {
        if (it->data(0, kKindRole).toInt() != 1)
            continue;
        anyObject = true;
        const core::TreeNode* n = m_ctx.tree().node(it->data(0, kIdRole).toString());
        if (const core::ScanStation* st = n ? m_ctx.stations().stationOfScan(n->objectId) : nullptr)
            ids.insert(st->internalId);
    }
    if (!anyObject)
        return;                      // Ordner/Ansichten markiert: Scan-Auswahl bleibt
    m_syncing = true;
    m_ctx.selection().set(ids);
    m_syncing = false;
}

void ProjectBrowser::onItemChanged(QTreeWidgetItem* item)
{
    if (m_rebuilding || !item)
        return;
    // Haken: Objekt (Spalte 2) bzw. Standpunkt (Spalte 3), bei Ordnern fuer alle Inhalte.
    if (m_checkColumn == 2 || m_checkColumn == 3) {
        const int col = m_checkColumn;
        m_checkColumn = -1;
        const Qt::CheckState cs = item->checkState(col);
        const bool on = cs != Qt::Unchecked;      // Mischzustand durch Klick wird zu "an" (Qt schaltet Unchecked -> Checked)
        for (const QString& id : datasetsUnder(item->data(0, kIdRole).toString())) {
            if (col == 2) {
                m_ctx.data().setVisible(id, on);
            } else if (const core::ScanStation* st = m_ctx.stations().stationOfScan(id)) {
                m_ctx.stations().setVisible(st->internalId, on);
            }
        }
        scheduleRebuild();
        return;
    }
    // Umbenennen per F2. Ein leerer Name wird vom Baum abgelehnt, der Neuaufbau stellt dann den alten wieder her.
    m_ctx.tree().rename(item->data(0, kIdRole).toString(), item->text(0));
    scheduleRebuild();
}

// Ordner, in dem ein neuer Ordner entstehen soll: der markierte Ordner, bei einem Objekt dessen Ordner,
// sonst die Wurzel der Punktwolken.
QString ProjectBrowser::currentFolderId() const
{
    QTreeWidgetItem* it = m_view->currentItem();
    if (!it || it->data(0, kKindRole).toInt() >= kKindView || it->data(0, kIdRole).toString() == kViewRootId)
        return core::ProjectTree::rootId(core::Category::PointCloud);      // unter "View" gibt es keine Ordner
    if (it->data(0, kKindRole).toInt() == 0)
        return it->data(0, kIdRole).toString();
    return it->parent() ? it->parent()->data(0, kIdRole).toString()
                        : core::ProjectTree::rootId(core::Category::PointCloud);
}

// Markierte Eintraege (ohne Wurzeln) in einen neuen Ordner legen. Der Ordner entsteht dort, wo der erste Eintrag liegt.
void ProjectBrowser::groupSelected()
{
    QStringList ids;
    for (QTreeWidgetItem* it : m_view->selectedItems()) {
        if (it->data(0, kRootRole).toBool() || it->data(0, kKindRole).toInt() >= kKindView
            || it->data(0, kKindRole).toInt() < 0)
            continue;
        bool ancestorSelected = false;
        for (QTreeWidgetItem* p = it->parent(); p; p = p->parent())
            if (p->isSelected()) { ancestorSelected = true; break; }
        if (!ancestorSelected)
            ids << it->data(0, kIdRole).toString();
    }
    if (ids.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("Gruppieren"),
                                 QStringLiteral("Bitte zuerst einen oder mehrere Einträge markieren (Strg/Umschalt für mehrere)."));
        return;
    }
    const core::TreeNode* first = m_ctx.tree().node(ids.first());
    if (!first)
        return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, QStringLiteral("In neuen Ordner gruppieren"),
                                               QStringLiteral("Name des Ordners:"), QLineEdit::Normal,
                                               QStringLiteral("Gruppe"), &ok);
    if (!ok || name.trimmed().isEmpty())
        return;
    const QString parentId = first->parentId;
    const QString folder = m_ctx.tree().addFolder(parentId, name);
    if (folder.isEmpty())
        return;
    for (const QString& id : ids) {
        const core::TreeNode* n = m_ctx.tree().node(id);
        if (n && n->category == first->category)       // Kategorien bleiben getrennt (Punktwolken, CAD, BIM)
            m_ctx.tree().move(id, folder);
    }
    m_pendingExpand = parentId;
    scheduleRebuild();
}

void ProjectBrowser::newFolder(const QString& parentId)
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, QStringLiteral("Neuer Ordner"), QStringLiteral("Name des Ordners:"),
                                               QLineEdit::Normal, QStringLiteral("Neuer Ordner"), &ok);
    if (!ok || name.trimmed().isEmpty())
        return;
    if (!m_ctx.tree().addFolder(parentId, name).isEmpty()) {
        // Den Elternordner aufklappen, damit der neue Ordner sichtbar ist.
        std::function<void(QTreeWidgetItem*)> expandParent = [&](QTreeWidgetItem* it) {
            if (it->data(0, kIdRole).toString() == parentId)
                it->setExpanded(true);
            for (int i = 0; i < it->childCount(); ++i)
                expandParent(it->child(i));
        };
        for (int i = 0; i < m_view->topLevelItemCount(); ++i)
            expandParent(m_view->topLevelItem(i));
    }
}

// Klick auf den Namen: nur diesen Ausschnitt bzw. diese Gruppe zeigen ("Gesamt": alles ausschalten). Ein Klick auf das Haekchen
// schaltet dagegen nur den Eintrag selbst (siehe onViewItemChanged).
void ProjectBrowser::activateViewItem(QTreeWidgetItem* item)
{
    if (!item || m_rebuilding)
        return;
    const int kind = item->data(0, kKindRole).toInt();
    if (kind < kKindView)
        return;
    if (kind != kKindAll) {
        const QPoint p = m_view->viewport()->mapFromGlobal(QCursor::pos());
        const QRect r = m_view->visualItemRect(item);
        if (p.x() - r.left() < m_view->style()->pixelMetric(QStyle::PM_IndicatorWidth) + 6)
            return;                                 // das war das Haekchen
    }
    core::ViewManager& vm = m_ctx.views();
    const QString id = item->data(0, kIdRole).toString();
    if (kind == kKindAll) {
        vm.showAll();
    } else if (kind == kKindView) {
        vm.activate(id);
    } else if (kind == kKindGroup) {
        const std::vector<QString> ids = vm.viewsOfGroup(id);
        vm.showAll();
        vm.setActive(ids, true);
    }
}

void ProjectBrowser::onViewItemChanged(QTreeWidgetItem* item)
{
    const int kind = item->data(0, kKindRole).toInt();
    const bool on = item->checkState(0) != Qt::Unchecked;      // Mischzustand wird durch Klick zu "an"
    const QString id = item->data(0, kIdRole).toString();
    // Haken eines markierten Eintrags bei mehreren markierten Ausschnitten/Gruppen: gilt fuer alle markierten gleichzeitig.
    // Ist "Gesamt" mit markiert, zeigt der Haken (an) nur Gesamt.
    if (item->isSelected() && m_view->selectedItems().size() > 1) {
        bool hasAll = false;
        std::vector<QString> ids;
        for (QTreeWidgetItem* it : m_view->selectedItems()) {
            const int k = it->data(0, kKindRole).toInt();
            const QString iid = it->data(0, kIdRole).toString();
            if (k == kKindAll) {
                hasAll = true;
            } else if (k == kKindView) {
                ids.push_back(iid);
            } else if (k == kKindGroup) {
                for (const QString& v : m_ctx.views().viewsOfGroup(iid))
                    ids.push_back(v);
            }
        }
        if (hasAll && on) {
            m_ctx.views().showAll();
            scheduleRebuild();
            return;
        }
        if (!ids.empty()) {
            std::sort(ids.begin(), ids.end());
            ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
            m_ctx.views().setActive(ids, on);
            scheduleRebuild();
            return;
        }
    }
    if (kind == kKindView)
        m_ctx.views().setActive(id, on);
    else if (kind == kKindGroup)
        m_ctx.views().setActive(m_ctx.views().viewsOfGroup(id), on);
    scheduleRebuild();
}

QString ProjectBrowser::askGroupName(const QString& title, const QString& initial)
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, title, QStringLiteral("Name der Gruppe:"), QLineEdit::Normal, initial, &ok);
    return ok ? name : QString();
}

// "Festhalten (Referenz)" bzw. "Festhaltung aufheben" fuer den Scan unter dem Zeiger und alle markierten Scans.
void ProjectBrowser::addFixActions(QMenu& menu, QTreeWidgetItem* item)
{
    auto scanOf = [this](QTreeWidgetItem* it) -> QString {
        const int k = it->data(0, kKindRole).toInt();
        if (k == kKindReg || k == kKindRegInfo)
            return it->data(0, kIdRole).toString();
        if (k == 1) {
            const core::TreeNode* n = m_ctx.tree().node(it->data(0, kIdRole).toString());
            return n ? n->objectId : QString();
        }
        return {};
    };
    QStringList scans;
    const QString own = scanOf(item);
    if (!own.isEmpty())
        scans << own;
    if (item->isSelected())
        for (QTreeWidgetItem* it : m_view->selectedItems()) {
            const QString id = scanOf(it);
            if (!id.isEmpty() && !scans.contains(id))
                scans << id;
        }
    if (scans.isEmpty())
        return;
    bool anyFree = false, anyFixed = false;
    for (const QString& id : scans) {
        (m_ctx.registration().isScanFixed(id) ? anyFixed : anyFree) = true;
    }
    menu.addAction(core::uiText(QStringLiteral("Festhalten (Referenz)")), this,
                   [this, scans] { m_ctx.registration().setFixed(scans, true); })->setEnabled(anyFree);
    menu.addAction(core::uiText(QStringLiteral("Festhaltung aufheben")), this,
                   [this, scans] { m_ctx.registration().setFixed(scans, false); })->setEnabled(anyFixed);

    // Neigung: Scans, deren Kompensator ausgefallen ist, duerfen sich bei der Registrierung auch um X und Y drehen.
    bool anyLevel = false, anyTilt = false;
    for (const QString& id : scans)
        (m_ctx.registration().keepsHorizontal(id) ? anyLevel : anyTilt) = true;
    menu.addSeparator();
    menu.addAction(core::uiText(QStringLiteral("Neigung zulassen (Kompensator ausgefallen)")), this,
                   [this, scans] { m_ctx.registration().setKeepHorizontal(scans, false); })
        ->setEnabled(anyLevel);
    menu.addAction(core::uiText(QStringLiteral("Horizontale beibehalten")), this,
                   [this, scans] { m_ctx.registration().setKeepHorizontal(scans, true); })
        ->setEnabled(anyTilt);

    // Punkte: Originaldaten neu laden, Klassifizieren, Papierkorb
    menu.addSeparator();
    auto runWithScans = [this, scans](const char* cmd) {
        const core::CommandDescriptor* c = m_ctx.commands().find(QString::fromLatin1(cmd));
        if (!c || !c->executeArgs)
            return;
        core::CommandArgs args;
        args.insert(QStringLiteral("scans"), scans.join(QLatin1Char(',')));
        const QString err = c->executeArgs(m_ctx, args);
        if (!err.isEmpty())
            QMessageBox::warning(this, core::uiText(QStringLiteral("Punkte")), err);
    };
    menu.addAction(core::uiText(QStringLiteral("Originaldaten neu laden …")), this, [this, runWithScans] {
        if (QMessageBox::question(this, core::uiText(QStringLiteral("Originaldaten neu laden")),
                                  core::uiText(QStringLiteral("Die Punkte der gewählten Scans aus der Quelldatei neu einlesen? Löschungen, Papierkorb und Klassen dieser Scans gehen verloren; Registrierung und Zielpunkte bleiben."))) == QMessageBox::Yes)
            runWithScans("points.reload");
    });
    menu.addAction(core::uiText(QStringLiteral("Gelöschte Punkte ergänzen …")), this, [this, runWithScans] {
        if (QMessageBox::question(this, core::uiText(QStringLiteral("Gelöschte Punkte ergänzen")),
                                  core::uiText(QStringLiteral("Die Quelldateien der gewählten Scans neu einlesen und nur die fehlenden Punkte ergänzen? Vorhandene Punkte behalten ihre Klassen; ergänzte Punkte sind nicht klassifiziert."))) == QMessageBox::Yes)
            runWithScans("points.reload.missing");
    });
    menu.addAction(core::uiText(QStringLiteral("Papierkorb wiederherstellen")), this, [runWithScans] { runWithScans("points.trash.restore"); });
    menu.addAction(core::uiText(QStringLiteral("Klassifizieren …")), this, [this] { m_ctx.commands().execute(QStringLiteral("points.classify"), m_ctx); });
}

void ProjectBrowser::showContextMenu(const QPoint& pos)
{
    QTreeWidgetItem* item = m_view->itemAt(pos);
    QMenu menu(this);
    const int kindAtItem = item ? item->data(0, kKindRole).toInt() : -1;
    const bool inViewArea = item && (kindAtItem >= kKindView || item->data(0, kIdRole).toString() == kViewRootId);
    if (inViewArea) {
        core::ViewManager& vm = m_ctx.views();
        const QString id = item->data(0, kIdRole).toString();
        auto run = [this](const char* cmd) { m_ctx.commands().execute(QString::fromLatin1(cmd), m_ctx); };
        // Markierte Teilansichten
        std::vector<QString> selViews;
        for (QTreeWidgetItem* it : m_view->selectedItems())
            if (it->data(0, kKindRole).toInt() == kKindView)
                selViews.push_back(it->data(0, kIdRole).toString());
        if (kindAtItem == kKindView && std::find(selViews.begin(), selViews.end(), id) == selViews.end())
            selViews = {id};
        if (kindAtItem == kKindView) {
            menu.addAction(QStringLiteral("Nur diesen Ausschnitt anzeigen"), this, [&vm, id] { vm.activate(id); });
            const bool isOn = vm.isActive(id);
            menu.addAction(isOn ? QStringLiteral("Ausschnitt ausblenden") : QStringLiteral("Ausschnitt zusätzlich anzeigen"), this,
                           [&vm, id, isOn] { vm.setActive(id, !isOn); });
            menu.addAction(QStringLiteral("Umbenennen …"), this, [this, id] {
                const core::SavedView* v = m_ctx.views().view(id);
                if (!v)
                    return;
                bool ok = false;
                const QString name = QInputDialog::getText(this, QStringLiteral("Ausschnitt umbenennen"),
                                                           QStringLiteral("Name des Ausschnitts:"), QLineEdit::Normal, v->name, &ok);
                if (ok)
                    m_ctx.views().rename(id, name);
            });
            QAction* upd = menu.addAction(QStringLiteral("Quader des Ausschnitts durch aktuellen Quader ersetzen"), this, [this, id] {
                if (m_ctx.views().clipActive() && !m_ctx.views().multi())
                    m_ctx.views().updateBox(id, m_ctx.views().clipBox(), m_ctx.views().clipYaw());
            });
            upd->setEnabled(vm.clipActive() && !vm.multi());
            menu.addAction(selViews.size() > 1 ? QStringLiteral("Markierte Ausschnitte kopieren") : QStringLiteral("Ausschnitt kopieren"),
                           this, [&vm, selViews] {
                for (const QString& v : selViews) {
                    const core::SavedView* src = vm.view(v);
                    if (!src)
                        continue;
                    const core::SavedView copy = *src;       // addView ersetzt die Liste, Kopie vorher anlegen
                    vm.addView(copy.name + QStringLiteral(" (Kopie)"), copy.box, copy.yaw, copy.groupId);
                }
            });
            menu.addAction(QStringLiteral("Ausschnitt löschen"), this, [&vm, selViews] {
                for (const QString& v : selViews)
                    vm.remove(v);
            });
            // Gruppen
            QMenu* gm = menu.addMenu(selViews.size() > 1 ? QStringLiteral("Markierte in Gruppe verschieben")
                                                         : QStringLiteral("In Gruppe verschieben"));
            for (const core::ViewGroup& g : vm.groups()) {
                const QString gid = g.id;
                gm->addAction(g.name, this, [&vm, selViews, gid] {
                    for (const QString& v : selViews)
                        vm.setViewGroup(v, gid);
                });
            }
            if (!vm.groups().empty())
                gm->addSeparator();
            gm->addAction(QStringLiteral("Neue Gruppe …"), this, [this, &vm, selViews] {
                const QString name = askGroupName(QStringLiteral("Neue Gruppe"), QString());
                if (name.isNull())
                    return;
                const QString gid = vm.addGroup(name);
                for (const QString& v : selViews)
                    vm.setViewGroup(v, gid);
            });
            gm->addAction(QStringLiteral("Ohne Gruppe"), this, [&vm, selViews] {
                for (const QString& v : selViews)
                    vm.setViewGroup(v, QString());
            });
            menu.addSeparator();
        } else if (kindAtItem == kKindGroup) {
            const std::vector<QString> ids = vm.viewsOfGroup(id);
            menu.addAction(QStringLiteral("Nur diese Gruppe anzeigen"), this, [&vm, id, ids] {
                vm.showAll();
                vm.setActive(ids, true);
            });
            menu.addAction(QStringLiteral("Gruppe zusätzlich anzeigen"), this, [&vm, ids] { vm.setActive(ids, true); });
            menu.addAction(QStringLiteral("Gruppe ausblenden"), this, [&vm, ids] { vm.setActive(ids, false); });
            menu.addAction(QStringLiteral("Gruppe umbenennen …"), this, [this, &vm, id] {
                const core::ViewGroup* g = vm.group(id);
                if (!g)
                    return;
                const QString name = askGroupName(QStringLiteral("Gruppe umbenennen"), g->name);
                if (!name.isNull())
                    vm.renameGroup(id, name);
            });
            menu.addAction(QStringLiteral("Gruppe kopieren (mit allen Ausschnitten)"), this, [&vm, id, ids] {
                const core::ViewGroup* g = vm.group(id);
                if (!g)
                    return;
                const QString name = g->name + QStringLiteral(" (Kopie)");
                const QString gid = vm.addGroup(name);
                for (const QString& v : ids) {
                    const core::SavedView* src = vm.view(v);
                    if (!src)
                        continue;
                    const core::SavedView copy = *src;
                    vm.addView(copy.name, copy.box, copy.yaw, gid);
                }
            });
            menu.addAction(QStringLiteral("Gruppe auflösen (Ausschnitte bleiben)"), this, [&vm, id] { vm.removeGroup(id); });
            menu.addSeparator();
        }
        menu.addAction(QStringLiteral("Neue Gruppe …"), this, [this, &vm] {
            const QString name = askGroupName(QStringLiteral("Neue Gruppe"), QString());
            if (!name.isNull())
                vm.addGroup(name);
        });
        menu.addAction(QStringLiteral("Gesamte Punktwolke anzeigen"), this, [&vm] { vm.showAll(); });
        menu.addAction(QStringLiteral("Begrenzungsquader anzeigen/bearbeiten"), this, [run] { run("view.clip.edit"); });
        QAction* save = menu.addAction(QStringLiteral("Ausschnitt aus Quader speichern"), this, [run] { run("view.clip.save"); });
        save->setEnabled(vm.clipActive() && !vm.multi());
        menu.addSeparator();
        menu.addAction(QStringLiteral("Alle aufklappen"), m_view, &QTreeWidget::expandAll);
        menu.addAction(QStringLiteral("Alle zuklappen"), m_view, &QTreeWidget::collapseAll);
        menu.exec(m_view->viewport()->mapToGlobal(pos));
        return;
    }
    if (kindAtItem == kKindRegRoot || kindAtItem == kKindRegRef || kindAtItem == kKindRegGroup || kindAtItem == kKindRegTargets
        || kindAtItem == kKindRegTemplate || kindAtItem == kKindRegTarget || kindAtItem == kKindRegPoint || kindAtItem == kKindRegReport
        || kindAtItem == kKindSection || kindAtItem == kKindSectionRoot || kindAtItem == kKindCs || kindAtItem == kKindCsRoot
        || kindAtItem == kKindClass || kindAtItem == kKindClassRoot || kindAtItem == kKindTrash || kindAtItem == kKindTrashRoot
        || kindAtItem == kKindTrashDeletion || kindAtItem == kKindTrashDelScan
        || kindAtItem == kKindCadRoot || kindAtItem == kKindCadLayer || kindAtItem == kKindCadLine) {
        const QString id = item->data(0, kIdRole).toString();
        {
            const QStringList many = selectedTargetIds();
            if ((kindAtItem == kKindRegPoint || kindAtItem == kKindRegTarget) && many.size() > 1) {
                menu.addAction(core::uiText(QStringLiteral("Alle markierten löschen (%1 Ziele)")).arg(many.size()), this,
                               [this] { deleteSelectedTargets(); });
                menu.addAction(core::uiText(QStringLiteral("Standpunkte aller markierten auswählen")), this, [this, many] {
                    QSet<QString> st;
                    for (const QString& tid : many)
                        if (const core::DetectedTarget* tg = m_ctx.targets().findTarget(tid))
                            st.insert(tg->stationId);
                    m_ctx.selection().set(st);
                });
                menu.addSeparator();
            }
        }
        if (kindAtItem == kKindRegPoint) {
            const QStringList tids = targetIdsOfPoint(item);
            QSet<QString> stationIds;
            for (const QString& tid : tids)
                if (const core::DetectedTarget* tg = m_ctx.targets().findTarget(tid))
                    stationIds.insert(tg->stationId);
            menu.addAction(core::uiText(QStringLiteral("Alle Standpunkte dieses Zielpunkts auswählen")), this,
                           [this, stationIds] { m_ctx.selection().set(stationIds); });
            menu.addAction(core::uiText(QStringLiteral("Punktnummer für alle ändern …")), this, [this, tids] {
                const core::DetectedTarget* first = tids.isEmpty() ? nullptr : m_ctx.targets().findTarget(tids.first());
                bool ok = false;
                const QString nr = QInputDialog::getText(this, core::uiText(QStringLiteral("Punktnummer")),
                                                         core::uiText(QStringLiteral("Neue Punktnummer für alle Ziele dieses Zielpunkts:")),
                                                         QLineEdit::Normal, first ? first->number : QString(), &ok);
                if (ok)
                    for (const QString& tid : tids)
                        m_ctx.targets().setTargetNumber(tid, nr);
            });
            menu.addAction(core::uiText(QStringLiteral("Zielpunkt löschen (alle Ansichten)")), this, [this, tids] {
                for (const QString& tid : tids)
                    m_ctx.targets().removeTarget(tid);
            });
        }
        if (kindAtItem == kKindRegTarget) {
            const core::DetectedTarget* tg = m_ctx.targets().findTarget(id);
            const QString stationId = tg ? tg->stationId : QString();
            menu.addAction(core::uiText(QStringLiteral("360°-Ansicht des Standpunkts öffnen")), this,
                           [this, id] { m_ctx.targets().requestPanorama(id); });
            QAction* selSt = menu.addAction(core::uiText(QStringLiteral("Standpunkt auswählen")), this,
                                            [this, stationId] { m_ctx.selection().set(QSet<QString>{stationId}); });
            selSt->setEnabled(!stationId.isEmpty());
            menu.addSeparator();
            menu.addAction(core::uiText(QStringLiteral("Punktnummer eintragen …")), this, [this, id] { editTargetNumber(id); });
            menu.addAction(core::uiText(QStringLiteral("Ziel löschen")), this, [this, id] { m_ctx.targets().removeTarget(id); });
        }
        if (kindAtItem == kKindRegTargets && id == QStringLiteral("reg.targets")) {
            menu.addAction(core::uiText(QStringLiteral("Ziele erkennen")), this,
                           [this] { m_ctx.commands().execute(QStringLiteral("target.detect"), m_ctx); });
        }
        if (kindAtItem == kKindRegTemplate) {
            menu.addAction(core::uiText(QStringLiteral("Vorlage bearbeiten …")), this, [this, id] {
                if (m_ctx.windowHost()) m_ctx.windowHost()->openTargetTemplateDialog(id);
            });
            menu.addAction(core::uiText(QStringLiteral("Vorlage löschen")), this, [this, id] { m_ctx.targets().remove(id); });
        }
        if (kindAtItem == kKindSection) {
            menu.addAction(core::uiText(QStringLiteral("Schnittfenster öffnen")), this, [this, id] { m_ctx.sections().requestOpen(id); });
            menu.addAction(core::uiText(QStringLiteral("Umbenennen …")), this, [this, id] { renameSection(id); });
            menu.addAction(core::uiText(QStringLiteral("Schnittbreite ändern …")), this, [this, id] {
                const core::Section* s = m_ctx.sections().find(id);
                if (!s)
                    return;
                bool ok = false;
                const double w = QInputDialog::getDouble(this, core::uiText(QStringLiteral("Schnittbreite ändern")),
                                                         core::uiText(QStringLiteral("Schnittbreite [m]:")), s->width, 0.001, 1000.0, 3, &ok, Qt::WindowFlags(), 0.05);
                if (ok)
                    m_ctx.sections().setWidth(id, w);
            });
            if (const core::Section* vs = m_ctx.sections().find(id); vs && vs->kind == 1) {
                menu.addAction(core::uiText(QStringLiteral("An X-Achse ausrichten (0°)")), this, [this, id] { m_ctx.sections().alignToAxis(id, 0, m_ctx.coordinateSystems().yawDeg()); });
                menu.addAction(core::uiText(QStringLiteral("An Y-Achse ausrichten (90°)")), this, [this, id] { m_ctx.sections().alignToAxis(id, 1, m_ctx.coordinateSystems().yawDeg()); });
                menu.addAction(core::uiText(QStringLiteral("Um 90° drehen")), this, [this, id] {
                    if (const core::Section* q = m_ctx.sections().find(id))
                        m_ctx.sections().setVertical(id, q->cx, q->cy, q->azimuth + 90.0, q->u0, q->u1, q->z0, q->z1, q->width);
                });
            }
            menu.addAction(core::uiText(QStringLiteral("Blickrichtung umkehren")), this, [this, id] {
                if (const core::Section* q = m_ctx.sections().find(id))
                    m_ctx.sections().setFlipped(id, !q->flipped);
            });
            menu.addAction(core::uiText(QStringLiteral("Ausdehnung an Ansicht anpassen")), this, [this, id] { m_ctx.sections().requestFitToView(id); });
            menu.addAction(core::uiText(QStringLiteral("Ausdehnung: ganze Szene")), this, [this, id] { m_ctx.sections().clearExtent(id); });
            menu.addSeparator();
            menu.addAction(core::uiText(QStringLiteral("Schnitt löschen")), this, [this, id] {
                if (QMessageBox::question(this, core::uiText(QStringLiteral("Schnitt löschen")),
                                          core::uiText(QStringLiteral("Den Schnitt löschen?"))) == QMessageBox::Yes)
                    m_ctx.sections().remove(id);
            });
        }
        if (kindAtItem == kKindCadLine) {
            const core::CadLine* cl = m_ctx.cad().find(id);
            const bool hasSection = cl && m_ctx.sections().find(cl->sectionId);
            const QString secId = cl ? cl->sectionId : QString();
            QAction* open = menu.addAction(core::uiText(QStringLiteral("Schnittfenster öffnen")), this, [this, secId] { m_ctx.sections().requestOpen(secId); });
            open->setEnabled(hasSection);
            menu.addAction(core::uiText(QStringLiteral("Umbenennen …")), this, [this, id] {
                const core::CadLine* l = m_ctx.cad().find(id);
                if (!l)
                    return;
                bool ok = false;
                const QString n = QInputDialog::getText(this, core::uiText(QStringLiteral("Linie umbenennen")), core::uiText(QStringLiteral("Name:")),
                                                        QLineEdit::Normal, l->name, &ok);
                if (ok)
                    m_ctx.cad().setName(id, n);
            });
            menu.addAction(core::uiText(QStringLiteral("Layer ändern …")), this, [this, id] {
                const core::CadLine* l = m_ctx.cad().find(id);
                if (!l)
                    return;
                bool ok = false;
                const QString n = QInputDialog::getText(this, core::uiText(QStringLiteral("Layer ändern")), core::uiText(QStringLiteral("CAD-Layer:")),
                                                        QLineEdit::Normal, l->layer, &ok);
                if (ok)
                    m_ctx.cad().setLayer(id, n);
            });
            if (cl && cl->pts.size() >= 3)
                menu.addAction(core::uiText(cl->closed ? QStringLiteral("Öffnen (Schlusslinie entfernen)") : QStringLiteral("Schließen")), this,
                               [this, id, closed = cl->closed] { m_ctx.cad().setClosed(id, !closed); });
            menu.addSeparator();
            menu.addAction(core::uiText(QStringLiteral("Linie löschen")), this, [this, id] { m_ctx.cad().remove(id); });
        }
        if (kindAtItem == kKindCadLayer) {
            const QString layer = id.mid(QStringLiteral("cad.layer:").size());
            menu.addAction(core::uiText(QStringLiteral("Alle Linien dieses Layers löschen …")), this,
                           [this, layer] {
                if (QMessageBox::question(this, core::uiText(QStringLiteral("Linien löschen")),
                                          core::uiText(QStringLiteral("Die Linien löschen? Das lässt sich nicht rückgängig machen."))) != QMessageBox::Yes)
                    return;
                QStringList ids;
                for (const core::CadLine& l : m_ctx.cad().lines())
                    if (layer.isEmpty() || l.layer == layer)
                        ids << l.id;
                for (const QString& lid : ids)
                    m_ctx.cad().remove(lid);
            });
        }
        if (kindAtItem == kKindClassRoot) {
            menu.addAction(core::uiText(QStringLiteral("Klassifizieren …")), this, [this] { m_ctx.commands().execute(QStringLiteral("points.classify"), m_ctx); });
            menu.addAction(core::uiText(QStringLiteral("Klassifizierung löschen")), this, [this] { m_ctx.commands().execute(QStringLiteral("points.classify.clear"), m_ctx); });
            menu.addSeparator();
            menu.addAction(core::uiText(QStringLiteral("Alle Klassenfarben zurücksetzen")), this, [this] {
                for (uint8_t cid : core::standardClasses())
                    m_ctx.settings().setValue(QStringLiteral("view/classColor") + QString::fromLatin1(core::classKeySuffix(cid)),
                                              QColor(core::classColor(cid)[0], core::classColor(cid)[1], core::classColor(cid)[2]).name());
            });
        }
        // Mehrfachauswahl im Papierkorb: alle markierten Loeschvorgaenge / Scans / nicht zugeordneten Punkte auf einmal wiederherstellen
        if (kindAtItem == kKindTrashDeletion || kindAtItem == kKindTrashDelScan || kindAtItem == kKindTrash || kindAtItem == kKindTrashRoot) {
            struct Job { QString del, scan, unassigned; };
            std::vector<Job> jobs;
            bool all = false;
            std::set<QString> wholeDel;
            const auto sel = m_view->selectedItems();
            for (QTreeWidgetItem* it : sel)
                if (it->data(0, kKindRole).toInt() == kKindTrashDeletion)
                    wholeDel.insert(it->data(0, kIdRole).toString());
            for (QTreeWidgetItem* it : sel) {
                const int k = it->data(0, kKindRole).toInt();
                const QString iid = it->data(0, kIdRole).toString();
                if (k == kKindTrashRoot)
                    all = true;
                else if (k == kKindTrashDeletion)
                    jobs.push_back({iid, {}, {}});
                else if (k == kKindTrashDelScan) {
                    if (!wholeDel.count(iid.section(QLatin1Char('|'), 0, 0)))
                        jobs.push_back({iid.section(QLatin1Char('|'), 0, 0), iid.section(QLatin1Char('|'), 1), {}});
                } else if (k == kKindTrash)
                    jobs.push_back({{}, {}, iid});
            }
            if (sel.size() > 1 && item->isSelected() && (all || jobs.size() > 1)) {
                menu.addAction(core::uiText(QStringLiteral("Alle markierten wiederherstellen (%1 Einträge)")).arg(all ? sel.size() : static_cast<int>(jobs.size())), this,
                               [this, jobs, all] {
                    const core::CommandDescriptor* c = m_ctx.commands().find(QStringLiteral("points.trash.restore"));
                    if (!c || !c->executeArgs)
                        return;
                    QString firstErr;
                    if (all) {
                        core::CommandArgs args;
                        args.insert(QStringLiteral("scans"), QStringLiteral("all"));
                        firstErr = c->executeArgs(m_ctx, args);
                    } else {
                        for (const Job& j : jobs) {
                            core::CommandArgs args;
                            if (!j.unassigned.isEmpty())
                                args.insert(QStringLiteral("unassigned"), j.unassigned);
                            else {
                                args.insert(QStringLiteral("deletion"), j.del);
                                if (!j.scan.isEmpty())
                                    args.insert(QStringLiteral("scan"), j.scan);
                            }
                            const QString err = c->executeArgs(m_ctx, args);
                            if (!err.isEmpty() && firstErr.isEmpty())
                                firstErr = err;
                        }
                    }
                    if (!firstErr.isEmpty())
                        QMessageBox::warning(this, core::uiText(QStringLiteral("Papierkorb")), firstErr);
                });
            }
        }
        if (kindAtItem == kKindTrashDeletion || kindAtItem == kKindTrashDelScan) {
            const QString delId = id.section(QLatin1Char('|'), 0, 0);
            const QString scanId = kindAtItem == kKindTrashDelScan ? id.section(QLatin1Char('|'), 1) : QString();
            menu.addAction(core::uiText(kindAtItem == kKindTrashDelScan ? QStringLiteral("Diese Punkte wiederherstellen")
                                                                        : QStringLiteral("Löschvorgang wiederherstellen")),
                           this, [this, delId, scanId] {
                const core::CommandDescriptor* c = m_ctx.commands().find(QStringLiteral("points.trash.restore"));
                if (!c || !c->executeArgs)
                    return;
                core::CommandArgs args;
                args.insert(QStringLiteral("deletion"), delId);
                if (!scanId.isEmpty())
                    args.insert(QStringLiteral("scan"), scanId);
                const QString err = c->executeArgs(m_ctx, args);
                if (!err.isEmpty())
                    QMessageBox::warning(this, core::uiText(QStringLiteral("Papierkorb")), err);
            });
        }
        if (kindAtItem == kKindTrashRoot || kindAtItem == kKindTrash) {
            const bool one = kindAtItem == kKindTrash;
            const QString scans = one ? id : QStringLiteral("all");
            auto runTrash = [this](const char* cmd, const QString& sc) {
                const core::CommandDescriptor* c = m_ctx.commands().find(QString::fromLatin1(cmd));
                if (!c || !c->executeArgs)
                    return;
                core::CommandArgs args;
                args.insert(QStringLiteral("scans"), sc);
                const QString err = c->executeArgs(m_ctx, args);
                if (!err.isEmpty())
                    QMessageBox::warning(this, core::uiText(QStringLiteral("Papierkorb")), err);
            };
            menu.addAction(core::uiText(one ? QStringLiteral("Wiederherstellen") : QStringLiteral("Alle wiederherstellen")), this,
                           [this, runTrash, scans, one] {
                if (!one) {
                    runTrash("points.trash.restore", scans);
                    return;
                }
                const core::CommandDescriptor* c = m_ctx.commands().find(QStringLiteral("points.trash.restore"));
                if (!c || !c->executeArgs)
                    return;
                core::CommandArgs args;
                args.insert(QStringLiteral("unassigned"), scans);      // dieser Eintrag zeigt nur die nicht zugeordneten Punkte
                const QString err = c->executeArgs(m_ctx, args);
                if (!err.isEmpty())
                    QMessageBox::warning(this, core::uiText(QStringLiteral("Papierkorb")), err);
            });
            menu.addAction(core::uiText(one ? QStringLiteral("Endgültig löschen …") : QStringLiteral("Papierkorb leeren …")), this, [this, runTrash, scans] {
                if (QMessageBox::warning(this, core::uiText(QStringLiteral("Papierkorb")),
                                         core::uiText(QStringLiteral("Die Punkte endgültig löschen? Der Octree wird dazu ohne diese Punkte neu aufgebaut (bei großen Scans einige Minuten). Zurück kommen sie danach nur über „Originaldaten neu laden“.")),
                                         QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes)
                    runTrash("points.trash.empty", scans);
            });
        }
        if (kindAtItem == kKindClass) {
            const int cid = id.toInt();
            menu.addAction(core::uiText(QStringLiteral("Farbe ändern …")), this, [this, cid] { editClassColor(cid); });
            menu.addAction(core::uiText(QStringLiteral("Farbe zurücksetzen")), this, [this, cid] {
                const auto c = core::classColor(static_cast<uint8_t>(cid));
                m_ctx.settings().setValue(QStringLiteral("view/classColor") + QString::fromLatin1(core::classKeySuffix(static_cast<uint8_t>(cid))), QColor(c[0], c[1], c[2]).name());
            });
        }
        if (kindAtItem == kKindCsRoot) {
            menu.addAction(core::uiText(QStringLiteral("Koordinatensystem automatisch aus den Wänden erzeugen …")), this,
                           [this] { m_ctx.commands().execute(QStringLiteral("register.coordsystem"), m_ctx); });
            menu.addAction(core::uiText(QStringLiteral("Koordinatensystem durch Picken erzeugen (2D) …")), this,
                           [this] { m_ctx.commands().execute(QStringLiteral("cs.pick2d"), m_ctx); });
            menu.addAction(core::uiText(QStringLiteral("Koordinatensystem durch Picken erzeugen (3D) …")), this,
                           [this] { m_ctx.commands().execute(QStringLiteral("cs.pick3d"), m_ctx); });
            menu.addAction(core::uiText(QStringLiteral("Neues Koordinatensystem …")), this, [this] { editCoordinateSystem({}); });
        }
        if (kindAtItem == kKindCs) {
            const bool isAct = m_ctx.coordinateSystems().activeId() == id;
            if (!isAct)
                menu.addAction(core::uiText(QStringLiteral("Aktivieren")), this, [this, id] { m_ctx.coordinateSystems().setActive(id); });
            if (!m_ctx.coordinateSystems().isStandard(id)) {
                menu.addAction(core::uiText(QStringLiteral("Ursprung und Winkel bearbeiten …")), this, [this, id] { editCoordinateSystem(id); });
                menu.addAction(core::uiText(QStringLiteral("Umbenennen …")), this, [this, id] {
                    const core::CoordinateSystem* c = m_ctx.coordinateSystems().find(id);
                    if (!c) return;
                    bool ok = false;
                    const QString n = QInputDialog::getText(this, core::uiText(QStringLiteral("Koordinatensystem umbenennen")), core::uiText(QStringLiteral("Name:")),
                                                            QLineEdit::Normal, c->name, &ok);
                    if (ok)
                        m_ctx.coordinateSystems().rename(id, n);
                });
                menu.addSeparator();
                menu.addAction(core::uiText(QStringLiteral("Koordinatensystem löschen")), this, [this, id] {
                    if (QMessageBox::question(this, core::uiText(QStringLiteral("Koordinatensystem löschen")),
                                              core::uiText(QStringLiteral("Das Koordinatensystem löschen? Die Punkte bleiben unverändert."))) == QMessageBox::Yes)
                        m_ctx.coordinateSystems().remove(id);
                });
            }
        }
        if (kindAtItem == kKindSectionRoot && id == QStringLiteral("root.sections"))
            menu.addAction(core::uiText(QStringLiteral("Horizontalen Schnitt anlegen …")), this,
                           [this] { m_ctx.commands().execute(QStringLiteral("section.add"), m_ctx); });
        if (kindAtItem == kKindSectionRoot && id == QStringLiteral("root.sections"))
            menu.addAction(core::uiText(QStringLiteral("Vertikalen Schnitt anlegen …")), this,
                           [this] { m_ctx.commands().execute(QStringLiteral("section.addvertical"), m_ctx); });
        if (kindAtItem == kKindRegReport) {
            menu.addAction(core::uiText(QStringLiteral("Bericht öffnen")), this, [this, id] { openReport(id); });
            menu.addAction(core::uiText(QStringLiteral("Speichern unter …")), this, [this, id] { saveReportAs(id); });
            menu.addAction(core::uiText(QStringLiteral("Umbenennen …")), this, [this, id] { renameReport(id); });
            menu.addSeparator();
            menu.addAction(core::uiText(QStringLiteral("Bericht löschen")), this, [this, id] {
                if (QMessageBox::question(this, core::uiText(QStringLiteral("Bericht löschen")),
                                          core::uiText(QStringLiteral("Den Bericht löschen? Das lässt sich nicht rückgängig machen."))) == QMessageBox::Yes)
                    m_ctx.reports().remove(id);
            });
        }
        if ((kindAtItem == kKindRegTargets && !id.startsWith(QStringLiteral("reg.reports"))) || kindAtItem == kKindRegTemplate)
            menu.addAction(core::uiText(QStringLiteral("Vorlage einlesen …")), this, [this] {
                if (m_ctx.windowHost()) m_ctx.windowHost()->openTargetTemplateDialog({});
            });
        if (kindAtItem == kKindRegRef && !id.isEmpty()) {
            menu.addAction(core::uiText(QStringLiteral("Transformation bearbeiten …")), this, [this, id] { editScanTransform(id); });
            menu.addAction(core::uiText(QStringLiteral("Festhaltung aufheben")), this,
                           [this, id] { m_ctx.registration().setFixed({id}, false); });
        } else if (kindAtItem == kKindRegGroup) {
            menu.addAction(core::uiText(QStringLiteral("Gruppentransformation bearbeiten …")), this,
                           [this, id] { editGroupTransform(id); });
            const bool gf = m_ctx.registration().isGroupFixed(id);
            menu.addAction(gf ? core::uiText(QStringLiteral("Festhaltung der Gruppe aufheben"))
                              : core::uiText(QStringLiteral("Gruppe festhalten")),
                           this, [this, id, gf] { m_ctx.registration().setGroupFixed(id, !gf); });
        }
        if (!menu.isEmpty())
            menu.addSeparator();
        menu.addAction(core::uiText(QStringLiteral("Alle aufklappen")), m_view, &QTreeWidget::expandAll);
        menu.addAction(core::uiText(QStringLiteral("Alle zuklappen")), m_view, &QTreeWidget::collapseAll);
        menu.exec(m_view->viewport()->mapToGlobal(pos));
        return;
    }
    if (item && (item->data(0, kKindRole).toInt() == kKindReg || item->data(0, kKindRole).toInt() == kKindRegInfo)) {
        const QString scanId = item->data(0, kIdRole).toString();
        menu.addAction(QStringLiteral("Transformation bearbeiten …"), this, [this, scanId] { editScanTransform(scanId); });
        addFixActions(menu, item);
        QAction* reset = menu.addAction(QStringLiteral("Auf Importlage zurücksetzen"), this,
                                        [this, scanId] { m_ctx.registration().resetScan(scanId); });
        reset->setEnabled(m_ctx.registration().registration(scanId) != nullptr && !m_ctx.registration().isFixed(scanId));
        menu.exec(m_view->viewport()->mapToGlobal(pos));
        return;
    }
    if (item && item->data(0, kKindRole).toInt() == kKindPano) {
        const QString sid = item->data(0, kIdRole).toString();
        menu.addAction(QStringLiteral("360°-Bild anzeigen"), this, [this, sid] { m_ctx.stations().requestPanorama(sid); });
        const core::ScanStation* pst = m_ctx.stations().station(sid);
        QAction* enh = menu.addAction(core::uiText(QStringLiteral("Kamerabild schärfen (mit Intensität) …")), this,
                                      [this, sid] { m_ctx.stations().requestEnhance(sid); });
        enh->setEnabled(pst && !pst->panorama.isEmpty());
        menu.exec(m_view->viewport()->mapToGlobal(pos));
        return;
    }
    if (item && item->data(0, kKindRole).toInt() == kKindPanoVariant) {
        const QStringList parts = item->data(0, kIdRole).toString().split(QLatin1Char('|'));
        if (parts.size() == 2) {
            const QString sid = parts[0];
            const int which = parts[1].toInt();
            menu.addAction(core::uiText(QStringLiteral("Dieses Bild anzeigen")), this, [this, sid, which] {
                m_ctx.stations().setPanoramaShown(sid, which);
                m_ctx.stations().requestPanorama(sid);
            });
            if (which == 1)
                menu.addAction(core::uiText(QStringLiteral("Verbessertes Bild löschen")), this,
                               [this, sid] { m_ctx.stations().clearEnhancedPanorama(sid); });
            else
                menu.addAction(core::uiText(QStringLiteral("Kamerabild schärfen (mit Intensität) …")), this,
                               [this, sid] { m_ctx.stations().requestEnhance(sid); });
            menu.exec(m_view->viewport()->mapToGlobal(pos));
        }
        return;
    }
    if (item) {
        const QString id = item->data(0, kIdRole).toString();
        const bool isFolder = item->data(0, kKindRole).toInt() == 0;
        const bool isRoot = item->data(0, kRootRole).toBool();
        if (isFolder) {
            menu.addAction(QStringLiteral("Neuer Unterordner …"), this, [this, id] { newFolder(id); });
        }
        if (isRoot && id == core::ProjectTree::rootId(core::Category::Cad) && !m_ctx.cad().lines().empty()) {
            menu.addAction(core::uiText(QStringLiteral("Alle CAD-Linien löschen …")), this, [this] {
                if (QMessageBox::question(this, core::uiText(QStringLiteral("Linien löschen")),
                                          core::uiText(QStringLiteral("Alle CAD-Linien löschen? Das lässt sich nicht rückgängig machen."))) != QMessageBox::Yes)
                    return;
                QStringList ids;
                for (const core::CadLine& l : m_ctx.cad().lines())
                    ids << l.id;
                for (const QString& lid : ids)
                    m_ctx.cad().remove(lid);
            });
            menu.addSeparator();
        }
        if (!isRoot) {
            menu.addAction(QStringLiteral("Umbenennen (F2)"), this, [this, item] { m_view->editItem(item, 0); });
            menu.addAction(QStringLiteral("In neuen Ordner gruppieren …"), this, [this] { groupSelected(); });
        }
        if (item->data(0, kKindRole).toInt() == 1) {
            addFixActions(menu, item);
            if (m_ctx.selection().count() == 0)
                m_view->setCurrentItem(item);          // Rechtsklick auf einen Scan waehlt ihn (und damit die Auswahl) mit
            QAction* del = menu.addAction(core::uiText(QStringLiteral("Ausgewählte Scans löschen")), this,
                                          [this] { m_ctx.commands().execute(QStringLiteral("edit.deleteScans"), m_ctx); });
            del->setEnabled(m_ctx.selection().count() > 0);
        }
        if (isFolder && !isRoot) {
            menu.addAction(QStringLiteral("Ordner auflösen (Inhalt eine Ebene nach oben)"), this, [this, id] {
                m_ctx.tree().removeFolder(id);
            });
        }
        if (!menu.isEmpty())
            menu.addSeparator();
    }
    menu.addAction(QStringLiteral("Alle aufklappen"), m_view, &QTreeWidget::expandAll);
    menu.addAction(QStringLiteral("Alle zuklappen"), m_view, &QTreeWidget::collapseAll);
    menu.exec(m_view->viewport()->mapToGlobal(pos));
}

}  // namespace pc::gui

#include "ProjectBrowser.moc"
