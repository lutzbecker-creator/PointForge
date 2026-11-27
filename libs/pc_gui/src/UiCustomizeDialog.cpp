#include <pc/gui/UiCustomizeDialog.h>
#include <pc/core/ApplicationContext.h>
#include <pc/core/CommandRegistry.h>
#include <pc/core/UiCustomization.h>
#include <pc/gui/DockSideBars.h>
#include <pc/gui/MainWindow.h>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QTableWidget>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

namespace pc::gui {

namespace {

constexpr int kColTitle = 0, kColId = 1, kColTab = 2, kColGroup = 3, kColMenu = 4, kColKey = 5;

int positionIndex(MainWindow* w, QDockWidget* d)
{
    if (d->isFloating())
        return 4;
    switch (w->dockWidgetArea(d)) {
    case Qt::LeftDockWidgetArea: return 0;
    case Qt::RightDockWidgetArea: return 1;
    case Qt::TopDockWidgetArea: return 2;
    case Qt::BottomDockWidgetArea: return 3;
    default: return 4;
    }
}

}  // namespace

UiCustomizeDialog::UiCustomizeDialog(MainWindow* window, core::ApplicationContext& ctx)
    : QDialog(window), m_win(window), m_ctx(ctx)
{
    setWindowTitle(QStringLiteral("Oberfläche anpassen"));
    resize(900, 620);
    auto* lay = new QVBoxLayout(this);

    // Arbeitsbereich
    auto* wsRow = new QHBoxLayout;
    wsRow->addWidget(new QLabel(QStringLiteral("Arbeitsbereich:")));
    m_wsBox = new QComboBox;
    m_wsBox->setMinimumContentsLength(18);
    wsRow->addWidget(m_wsBox);
    auto* saveAs = new QPushButton(QStringLiteral("Speichern unter …"));
    auto* take = new QPushButton(QStringLiteral("Fensteranordnung übernehmen"));
    auto* del = new QPushButton(QStringLiteral("Löschen …"));
    for (auto* b : {saveAs, take, del}) {
        b->setAutoDefault(false);
        wsRow->addWidget(b);
    }
    wsRow->addStretch(1);
    lay->addLayout(wsRow);
    connect(m_wsBox, &QComboBox::activated, this, [this](int i) {
        const QString name = m_wsBox->itemData(i).toString();
        if (name.isEmpty() || name == m_win->activeWorkspace())
            return;
        const QString e = m_win->switchWorkspace(name);
        if (!e.isEmpty())
            QMessageBox::warning(this, windowTitle(), e);
        fillWorkspaces();
        fillWindows();
        fillCommands();
    });
    connect(saveAs, &QPushButton::clicked, this, [this] {
        m_ctx.commands().execute(QStringLiteral("ui.workspace.save"), m_ctx);
        fillWorkspaces();
    });
    connect(take, &QPushButton::clicked, this, [this] {
        if (m_win->activeWorkspace() == core::CommandRegistry::standardWorkspace()) {
            QMessageBox::information(this, windowTitle(), QStringLiteral("Der Standard bleibt unverändert. Speichere zuerst unter einem Namen."));
            return;
        }
        const QString e = m_win->saveWorkspaceAs(m_win->activeWorkspace(), true);
        if (!e.isEmpty())
            QMessageBox::warning(this, windowTitle(), e);
    });
    connect(del, &QPushButton::clicked, this, [this] {
        m_ctx.commands().execute(QStringLiteral("ui.workspace.delete"), m_ctx);
        fillWorkspaces();
        fillWindows();
        fillCommands();
    });

    auto* tabs = new QTabWidget;
    lay->addWidget(tabs, 1);

    // Fenster
    {
        auto* page = new QWidget;
        auto* pl = new QVBoxLayout(page);
        pl->addWidget(new QLabel(QStringLiteral("Fenster ein- und ausblenden, anordnen und in die Seitenleisten heften. Änderungen wirken sofort.")));
        m_windows = new QTableWidget(0, 4);
        m_windows->setHorizontalHeaderLabels({QStringLiteral("Fenster"), QStringLiteral("Sichtbar"), QStringLiteral("Position"), QStringLiteral("In Leiste")});
        m_windows->horizontalHeader()->setStretchLastSection(true);
        m_windows->setColumnWidth(0, 300);
        m_windows->setColumnWidth(1, 80);
        m_windows->setColumnWidth(2, 140);
        m_windows->setSelectionMode(QAbstractItemView::NoSelection);
        m_windows->verticalHeader()->hide();
        pl->addWidget(m_windows, 1);
        tabs->addTab(page, QStringLiteral("Fenster"));
    }
    // Befehle
    {
        auto* page = new QWidget;
        auto* pl = new QVBoxLayout(page);
        auto* top = new QHBoxLayout;
        top->addWidget(new QLabel(QStringLiteral("Filter:")));
        m_filter = new QLineEdit;
        m_filter->setClearButtonEnabled(true);
        top->addWidget(m_filter, 1);
        auto* reset = new QPushButton(QStringLiteral("Gewählten Befehl zurücksetzen"));
        reset->setAutoDefault(false);
        top->addWidget(reset);
        pl->addLayout(top);
        pl->addWidget(new QLabel(QStringLiteral("Zellen bearbeiten: Name, Ribbon-Reiter (Kennung, - = nicht im Ribbon), Gruppe, Menüordner (- = nicht im Menü) und Kürzel (- = keines).")));
        m_cmds = new QTableWidget(0, 6);
        m_cmds->setHorizontalHeaderLabels({QStringLiteral("Name"), QStringLiteral("Befehl"), QStringLiteral("Ribbon-Reiter"), QStringLiteral("Gruppe"),
                                           QStringLiteral("Menü"), QStringLiteral("Kürzel")});
        m_cmds->horizontalHeader()->setStretchLastSection(true);
        m_cmds->setColumnWidth(kColTitle, 220);
        m_cmds->setColumnWidth(kColId, 160);
        m_cmds->setColumnWidth(kColTab, 110);
        m_cmds->setColumnWidth(kColGroup, 130);
        m_cmds->setColumnWidth(kColMenu, 180);
        m_cmds->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_cmds->setSelectionMode(QAbstractItemView::SingleSelection);
        m_cmds->verticalHeader()->hide();
        pl->addWidget(m_cmds, 1);
        tabs->addTab(page, QStringLiteral("Ribbon, Menü und Kürzel"));
        connect(m_filter, &QLineEdit::textChanged, this, [this](const QString& t) { applyFilter(t); });
        connect(m_cmds, &QTableWidget::cellChanged, this, [this](int r, int c) { commandEdited(r, c); });
        connect(reset, &QPushButton::clicked, this, [this] {
            const int r = m_cmds->currentRow();
            if (r < 0)
                return;
            m_ctx.commands().ui().resetCommand(m_cmds->item(r, kColId)->text().toStdString());
            m_win->commitUiEdit();
            fillWorkspaces();
            fillCommands();
        });
    }

    auto* box = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    lay->addWidget(box);

    fillWorkspaces();
    fillWindows();
    fillCommands();
}

void UiCustomizeDialog::fillWorkspaces()
{
    const QSignalBlocker b(m_wsBox);
    m_wsBox->clear();
    m_wsBox->addItem(QStringLiteral("Standard"), core::CommandRegistry::standardWorkspace());
    for (const QString& n : m_ctx.commands().workspaceNames())
        m_wsBox->addItem(n, n);
    const int i = m_wsBox->findData(m_win->activeWorkspace());
    m_wsBox->setCurrentIndex(i >= 0 ? i : 0);
}

void UiCustomizeDialog::fillWindows()
{
    DockSideBars* bars = m_win->sideBars();
    if (!bars)
        return;
    m_filling = true;
    m_windows->setRowCount(0);
    const QList<QDockWidget*> docks = bars->docks();
    for (QDockWidget* d : docks) {
        const int r = m_windows->rowCount();
        m_windows->insertRow(r);
        auto* name = new QTableWidgetItem(d->windowTitle());
        name->setFlags(Qt::ItemIsEnabled);
        m_windows->setItem(r, 0, name);
        auto* vis = new QCheckBox;
        vis->setChecked(d->isVisible());
        auto* cell = new QWidget;
        auto* cl = new QHBoxLayout(cell);
        cl->setContentsMargins(0, 0, 0, 0);
        cl->setAlignment(Qt::AlignCenter);
        cl->addWidget(vis);
        m_windows->setCellWidget(r, 1, cell);
        auto* pos = new QComboBox;
        pos->addItems({QStringLiteral("Links"), QStringLiteral("Rechts"), QStringLiteral("Oben"), QStringLiteral("Unten"), QStringLiteral("Schwebend")});
        pos->setCurrentIndex(positionIndex(m_win, d));
        m_windows->setCellWidget(r, 2, pos);
        auto* pin = new QComboBox;
        pin->addItems({QStringLiteral("Nein"), QStringLiteral("Linke Leiste"), QStringLiteral("Rechte Leiste")});
        pin->setCurrentIndex(bars->pinnedSide(d));
        m_windows->setCellWidget(r, 3, pin);

        QPointer<QDockWidget> dock(d);
        auto later = [this] { QTimer::singleShot(0, this, [this] { fillWindows(); }); };
        connect(vis, &QCheckBox::clicked, this, [this, dock, bars, later](bool on) {
            if (dock)
                bars->setDockVisible(dock, on);
            later();
        });
        connect(pos, &QComboBox::activated, this, [this, dock, bars, later](int i) {
            if (!dock)
                return;
            bars->setPinned(dock, 0);                       // wer anders positioniert wird, verlaesst die Leiste
            static const Qt::DockWidgetArea areas[4] = {Qt::LeftDockWidgetArea, Qt::RightDockWidgetArea, Qt::TopDockWidgetArea, Qt::BottomDockWidgetArea};
            if (i >= 0 && i < 4) {
                m_win->QMainWindow::addDockWidget(areas[i], dock);
                dock->setFloating(false);
            } else {
                dock->setFloating(true);
            }
            dock->show();
            later();
        });
        connect(pin, &QComboBox::activated, this, [this, dock, bars, later](int i) {
            if (dock)
                bars->setPinned(dock, i);
            later();
        });
    }
    m_filling = false;
}

void UiCustomizeDialog::fillCommands()
{
    m_filling = true;
    m_cmds->setRowCount(0);
    auto cmds = m_ctx.commands().all();
    std::stable_sort(cmds.begin(), cmds.end(), [](const core::CommandDescriptor& a, const core::CommandDescriptor& b) {
        if (a.ribbonTab != b.ribbonTab)
            return a.ribbonTab < b.ribbonTab;
        if (a.ribbonGroup != b.ribbonGroup)
            return a.ribbonGroup < b.ribbonGroup;
        return a.order < b.order;
    });
    for (const core::CommandDescriptor& d : cmds) {
        if (d.id.startsWith(QLatin1String("ui.")))
            continue;                                       // die Anpassungsbefehle selbst nicht
        const int r = m_cmds->rowCount();
        m_cmds->insertRow(r);
        const QString folder = QString::fromStdString(core::UiCustomizationData::menuFolder(d.menuPath.toStdString(), d.title.toStdString()));
        const QStringList vals = {d.title, d.id, d.ribbonTab, d.ribbonGroup, folder, d.shortcut};
        for (int c = 0; c < vals.size(); ++c) {
            auto* it = new QTableWidgetItem(vals[c]);
            if (c == kColId)
                it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            if (c == kColMenu && d.menuPath.isEmpty())
                it->setText(QStringLiteral("-"));
            if (c == kColTab && d.ribbonTab.isEmpty())
                it->setText(QStringLiteral("-"));
            if (c == kColKey && d.shortcut.isEmpty())
                it->setText(QStringLiteral("-"));
            it->setData(Qt::UserRole, it->text());          // Ausgangswert
            m_cmds->setItem(r, c, it);
        }
    }
    m_filling = false;
    applyFilter(m_filter ? m_filter->text() : QString());
}

void UiCustomizeDialog::applyFilter(const QString& text)
{
    for (int r = 0; r < m_cmds->rowCount(); ++r) {
        bool match = text.trimmed().isEmpty();
        for (int c = 0; c < m_cmds->columnCount() && !match; ++c)
            match = m_cmds->item(r, c) && m_cmds->item(r, c)->text().contains(text, Qt::CaseInsensitive);
        m_cmds->setRowHidden(r, !match);
    }
}

// Aendert ein Feld ueber den Befehl ui.set (dort stehen Pruefung der Kuerzel und das Speichern im Arbeitsbereich).
QString UiCustomizeDialog::runUiSet(const QString& id, const QString& field, const QString& value)
{
    QString err;
    const core::CommandDescriptor* d = m_ctx.commands().resolve(QStringLiteral("ui.set"), &err);
    if (!d || !d->executeArgs)
        return QStringLiteral("Der Befehl ui.set fehlt.");
    core::CommandArgs a;
    a.insert(QStringLiteral("command"), id);
    a.insert(QStringLiteral("field"), field);
    a.insert(QStringLiteral("value"), value);
    return d->executeArgs(m_ctx, a);
}

void UiCustomizeDialog::commandEdited(int row, int col)
{
    if (m_filling)
        return;
    QTableWidgetItem* it = m_cmds->item(row, col);
    QTableWidgetItem* idItem = m_cmds->item(row, kColId);
    if (!it || !idItem || col == kColId)
        return;
    const QString value = it->text().trimmed();
    if (value == it->data(Qt::UserRole).toString() || value.isEmpty()) {
        if (value.isEmpty())
            it->setText(it->data(Qt::UserRole).toString());
        return;
    }
    static const char* fields[] = {"title", "", "tab", "group", "menu", "shortcut"};
    const QString e = runUiSet(idItem->text(), QString::fromLatin1(fields[col]), value);
    if (!e.isEmpty()) {
        QMessageBox::warning(this, windowTitle(), e);
        m_filling = true;
        it->setText(it->data(Qt::UserRole).toString());
        m_filling = false;
        return;
    }
    // Menue und Ribbon wurden neu aufgebaut; Tabelle und Arbeitsbereichsliste neu lesen (ein neuer Arbeitsbereich kann entstanden sein)
    QTimer::singleShot(0, this, [this] {
        fillWorkspaces();
        fillCommands();
    });
}

}  // namespace pc::gui
