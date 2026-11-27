#include <pc/gui/MainWindow.h>
#include <pc/gui/CommandLine.h>
#include <pc/gui/HelpWindow.h>
#include <pc/gui/OptionsDialog.h>
#include <pc/gui/DockSideBars.h>
#include <pc/gui/UiCustomizeDialog.h>
#include <pc/gui/ProjectBrowser.h>
#include <pc/gui/PropertiesPanel.h>
#include <pc/gui/RegistrationDialogs.h>
#include <pc/gui/TargetTemplateDialog.h>
#include <pc/gui/RibbonBar.h>
#include <pc/core/ApplicationContext.h>
#include <pc/core/Translation.h>
#include <QAction>
#include <QCloseEvent>
#include <QFileDialog>
#include <QInputDialog>
#include <QLineEdit>
#include <QToolButton>
#include <QDockWidget>
#include <QPair>
#include <QJsonDocument>
#include <QJsonArray>
#include <QPointer>
#include <QEventLoop>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QFileInfo>
#include <QKeySequence>
#include <QFile>
#include <QKeyEvent>
#include <QMessageBox>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>
#include <QMap>
#include <QMenu>
#include <QMenuBar>
#include <QProgressDialog>
#include <QSettings>
#include <QSizePolicy>
#include <QStatusBar>
#include <QStringList>
#include <QThread>
#include <QTimer>
#include <QToolBar>
#include <QComboBox>
#include <QSignalBlocker>
#include <QActionGroup>
#include <algorithm>
#include <atomic>

namespace pc::gui {

namespace {

std::string stdString(const QByteArray& b) { return std::string(b.constData(), static_cast<size_t>(b.size())); }

class AtomicProgress : public core::ProgressSink {
public:
    void report(int percent) override { m_percent = percent; }
    bool isCancelled() const override { return m_cancelled; }
    int  percent() const { return m_percent; }
    void cancel() { m_cancelled = true; }
private:
    std::atomic<int>  m_percent{0};
    std::atomic<bool> m_cancelled{false};
};


// Dialog mit zwei Balken, der ueber alle Dateien eines Imports offen bleibt.
class ProgressSession : public core::IProgressSession {
public:
    ProgressSession(QWidget* parent, const QString& title, int count)
        : m_dlg(parent), m_count(count > 0 ? count : 1)
    {
        m_dlg.setWindowTitle(title);
        m_dlg.setWindowModality(Qt::WindowModal);
        m_dlg.setWindowFlag(Qt::WindowCloseButtonHint, false);
        m_dlg.setMinimumWidth(520);
        auto* lay = new QVBoxLayout(&m_dlg);
        m_itemLabel = new QLabel(&m_dlg);
        m_itemLabel->setTextFormat(Qt::PlainText);
        m_itemBar = new QProgressBar(&m_dlg);
        m_itemBar->setRange(0, 1000);
        m_totalLabel = new QLabel(&m_dlg);
        m_totalBar = new QProgressBar(&m_dlg);
        m_totalBar->setRange(0, 1000);
        m_cancel = new QPushButton(QStringLiteral("Abbrechen"), &m_dlg);
        lay->addWidget(m_itemLabel);
        lay->addWidget(m_itemBar);
        lay->addSpacing(8);
        lay->addWidget(m_totalLabel);
        lay->addWidget(m_totalBar);
        lay->addWidget(m_cancel, 0, Qt::AlignRight);
        QObject::connect(m_cancel, &QPushButton::clicked, &m_dlg, [this] { requestCancel(); });
        // Esc schliesst den Dialog nicht, sondern bricht ab.
        QObject::connect(&m_dlg, &QDialog::rejected, &m_dlg, [this] {
            requestCancel();
            m_dlg.show();
        });
        updateBars(0);
        m_dlg.show();
        QCoreApplication::processEvents();
    }

    void beginItem(int index, const QString& label) override
    {
        m_index = index;
        m_progress.report(0);
        m_itemLabel->setText(label);
        m_totalLabel->setText(QStringLiteral("Gesamt: Datei %1 von %2").arg(index + 1).arg(m_count));
        updateBars(0);
        QCoreApplication::processEvents();
    }

    void setItemStatus(const QString& text) override
    {
        m_itemLabel->setText(text);
        m_itemBar->setValue(1000);
        QCoreApplication::processEvents();
    }

    bool run(const std::function<void(core::ProgressSink&)>& job) override
    {
        QThread* worker = QThread::create([&] { job(m_progress); });
        QEventLoop loop;
        QObject::connect(worker, &QThread::finished, &loop, &QEventLoop::quit);
        QTimer timer;
        QObject::connect(&timer, &QTimer::timeout, &loop, [&] { updateBars(m_progress.percent()); });
        timer.start(100);
        worker->start();
        loop.exec();
        worker->wait();
        delete worker;
        timer.stop();
        updateBars(m_progress.isCancelled() ? m_progress.percent() : 100);
        return !m_progress.isCancelled();
    }

    bool isCancelled() const override { return m_progress.isCancelled(); }

private:
    void requestCancel()
    {
        m_progress.cancel();
        m_cancel->setEnabled(false);
        m_cancel->setText(QStringLiteral("Wird abgebrochen …"));
    }

    void updateBars(int itemPercent)
    {
        const int p = std::clamp(itemPercent, 0, 100);
        m_itemBar->setValue(p * 10);
        m_itemBar->setFormat(QStringLiteral("%1 %").arg(p));
        const double total = (m_index + p / 100.0) / m_count;
        m_totalBar->setValue(static_cast<int>(total * 1000.0));
        m_totalBar->setFormat(QStringLiteral("%1 %").arg(static_cast<int>(total * 100.0)));
    }

    QDialog        m_dlg;
    QLabel*        m_itemLabel = nullptr;
    QLabel*        m_totalLabel = nullptr;
    QProgressBar*  m_itemBar = nullptr;
    QProgressBar*  m_totalBar = nullptr;
    QPushButton*   m_cancel = nullptr;
    AtomicProgress m_progress;
    int            m_count;
    int            m_index = 0;
};

QMenu* findOrCreateSubmenu(QMenu* parent, const QString& title)
{
    for (QAction* a : parent->actions())
        if (a->menu() && a->text() == title)
            return a->menu();
    return parent->addMenu(title);
}

}  // namespace

MainWindow::MainWindow(core::ApplicationContext& ctx, QWidget* parent)
    : QMainWindow(parent), m_ctx(ctx)
{
    setWindowTitle(QStringLiteral("PointForge"));
    setProperty("helpTopic", QStringLiteral("oberflaeche"));
    {   // Arbeitsbereich laden: zuletzt benutzter, sonst Standard. Die alte Einzeldatei ui-layout.pfu wird einmalig übernommen.
        const QString migrated = m_ctx.commands().migrateOldUi();
        QString name = migrated.isEmpty() ? QSettings("PointForge", "PointForge").value("ui/workspace", m_activeWs).toString() : migrated;
        QString err;
        if (name.compare(m_activeWs, Qt::CaseInsensitive) != 0 && !m_ctx.commands().loadWorkspace(name, &err)) {
            m_uiLoadError = err;
            m_ctx.commands().ui().clear();
            name = m_activeWs;
        }
        m_activeWs = name.compare(m_activeWs, Qt::CaseInsensitive) == 0 ? QStringLiteral("Standard") : name;
        QSettings("PointForge", "PointForge").setValue("ui/workspace", m_activeWs);
    }
    qApp->installEventFilter(this);                             // F1 in allen Fenstern und Dialogen
    statusBar()->showMessage(
        QStringLiteral("Bereit. Über Datei > Punktwolke importieren Daten laden oder ein Projekt öffnen."));

    // Optionen-Fenster: der Befehl gehoert dem Hauptfenster, die Seiten liefern die Module ueber die SettingsRegistry.
    {
        core::CommandDescriptor opt;
        opt.id = QStringLiteral("app.options");
        opt.title = QStringLiteral("Optionen …");
        opt.tooltip = QStringLiteral("Einstellungen von PointForge und seinen Modulen");
        opt.ribbonTab = QStringLiteral("home");
        opt.ribbonGroup = QStringLiteral("Programm");
        opt.menuPath = QStringLiteral("Werkzeuge/Optionen …");
        opt.order = 900;
        opt.execute = [this](core::ApplicationContext&) {
            OptionsDialog dlg(m_ctx.settings(), this, &m_ctx);
            dlg.exec();
        };
        ctx.commands().registerCommand(std::move(opt));
    }

    // Befehlszeile unten (andockbar). Meldungen der Befehle laufen ueber ApplicationContext::log dorthin.
    m_commandLine = new CommandLine(ctx, this);
    addDockWidget(Qt::BottomDockWidgetArea, m_commandLine);
    {
        QPointer<CommandLine> cl(m_commandLine);
        ctx.setLogSink([cl](const QString& text) { if (cl) cl->appendLog(text); });
    }
    registerShellCommands();

    // Leisten mit Symbolen fuer die Andockfenster links und rechts (Klick = ein-/ausblenden, gestapelt)
    m_sideBars = new DockSideBars(this);

    // Projektbrowser links, andockbar und frei schwebend; er zeigt immer den ganzen Baum
    m_browser = new ProjectBrowser(ctx, this);
    addDockWidget(Qt::LeftDockWidgetArea, m_browser);
    resizeDocks({m_browser}, {300}, Qt::Horizontal);
    m_sideBars->add(m_browser);

    // Eigenschaften des gewaehlten Objekts rechts, andockbar und frei schwebend
    m_props = new PropertiesPanel(ctx, this);
    addDockWidget(Qt::RightDockWidgetArea, m_props);
    resizeDocks({m_props}, {320}, Qt::Horizontal);
    connect(m_browser, &ProjectBrowser::selectedObjectsChanged, m_props, &PropertiesPanel::setObjects);
    m_sideBars->add(m_props);

    // Weitere Projektfenster aus den Optionen (Name + Basisknoten); bei Aenderung der Einstellung anpassen
    rebuildProjectWindows();
    connect(&ctx.settings(), &core::SettingsRegistry::changed, this, [this](const QString& key) {
        if (key == QLatin1String("ui/projectWindows"))
            rebuildProjectWindows();
    });

    // Ribbon und Menues zeigen nur, was gerade moeglich ist. Daten aendern sich selten, deshalb reichen diese Signale.
    // Auch die Menueeintraege muessen aktuell sein: ein deaktivierter Eintrag ignoriert sein Tastenkuerzel (Strg+Z).
    auto refreshStates = [this] {
        if (m_ribbon) m_ribbon->updateStates();
        updateCommandStates();
    };
    connect(&ctx.data(), &core::DataManager::datasetAdded, this, refreshStates);
    connect(&ctx.data(), &core::DataManager::datasetRemoved, this, refreshStates);
    connect(&ctx.data(), &core::DataManager::datasetsReset, this, refreshStates);
    connect(&ctx.undo(), &core::UndoStack::changed, this, refreshStates);
    connect(m_commandLine, &CommandLine::commandExecuted, this, refreshStates);
    connect(&ctx.registration(), &core::RegistrationManager::changed, this, refreshStates);
    connect(&ctx.selection(), &core::SelectionManager::changed, this, refreshStates);
    connect(&ctx.selection(), &core::SelectionManager::modeChanged, this, refreshStates);
    connect(&ctx.settings(), &core::SettingsRegistry::changed, this, refreshStates);   // Haken der Schalter
}

void MainWindow::setCentralWidget(QWidget* w)
{
    QMainWindow::setCentralWidget(w);
}

QWidget* MainWindow::createDock(const QString& objectName, const QString& title, QWidget* content, bool floating)
{
    if (!content)
        return nullptr;
    auto* dock = new QDockWidget(title, this);
    dock->setObjectName(objectName);
    dock->setAllowedAreas(Qt::AllDockWidgetAreas);
    dock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);
    dock->setWidget(content);
    QMainWindow::addDockWidget(Qt::RightDockWidgetArea, dock);
    dock->setFloating(floating);
    if (m_sideBars)
        m_sideBars->add(dock);
    if (floating)
        dock->resize(1000, 640);
    return dock;
}

// Legt die zusaetzlichen Projektfenster an, passt sie an oder entfernt sie. Der Name und der Basisknoten kommen aus der
// Einstellung ui/projectWindows (JSON-Liste [[Name, Basisknoten], ...]). Neue Fenster stehen als eigene Fenster unter dem Projektbrowser.
void MainWindow::rebuildProjectWindows()
{
    QList<QPair<QString, QStringList>> want;
    const QJsonArray arr = QJsonDocument::fromJson(m_ctx.settings().stringValue(QStringLiteral("ui/projectWindows")).toUtf8()).array();
    for (const QJsonValue& v : arr) {
        const QJsonArray e = v.toArray();
        if (e.size() < 2 || e[0].toString().trimmed().isEmpty())
            continue;
        QStringList ids;                                    // Basisknoten: Liste oder (aeltere Form) ein Text
        if (e[1].isArray()) {
            for (const QJsonValue& x : e[1].toArray())
                if (!x.toString().isEmpty())
                    ids << x.toString();
        } else if (!e[1].toString().isEmpty()) {
            ids << e[1].toString();
        }
        want.append({e[0].toString().trimmed(), ids});
    }
    // Ueberzaehlige entfernen
    while (m_extraBrowsers.size() > want.size()) {
        QPointer<ProjectBrowser> b = m_extraBrowsers.takeLast();
        if (b) {
            if (m_sideBars)
                m_sideBars->remove(b);
            removeDockWidget(b);
            b->deleteLater();
        }
    }
    for (int i = 0; i < want.size(); ++i) {
        if (i < m_extraBrowsers.size() && m_extraBrowsers[i]) {
            m_extraBrowsers[i]->setWindowConfig(want[i].first, want[i].second);
            continue;
        }
        auto* b = new ProjectBrowser(m_ctx, this, want[i].first, want[i].second, QStringLiteral("ProjectBrowserDock_%1").arg(i + 1));
        addDockWidget(Qt::LeftDockWidgetArea, b);
        splitDockWidget(m_browser, b, Qt::Vertical);        // eigenes Fenster unter dem Projektbrowser (kein Reiter)
        connect(b, &ProjectBrowser::selectedObjectsChanged, m_props, &PropertiesPanel::setObjects);
        if (m_sideBars)
            m_sideBars->add(b);
        if (i < m_extraBrowsers.size())
            m_extraBrowsers[i] = b;
        else
            m_extraBrowsers.append(b);
    }
}

void MainWindow::showStatusMessage(const QString& text)
{
    statusBar()->showMessage(text);
}

void MainWindow::addStatusWidget(QWidget* w)
{
    statusBar()->addPermanentWidget(w);
    w->show();
}

void MainWindow::setProjectTitle(const QString& name)
{
    setWindowTitle(name.isEmpty() ? QStringLiteral("PointForge")
                                  : QStringLiteral("PointForge – %1").arg(name));
}

bool MainWindow::runWithProgress(const QString& title, const std::function<void(core::ProgressSink&)>& job)
{
    AtomicProgress progress;
    QThread* worker = QThread::create([&] { job(progress); });

    QProgressDialog dlg(title, QStringLiteral("Abbrechen"), 0, 100, this);
    dlg.setWindowTitle(QStringLiteral("PointForge"));
    dlg.setWindowModality(Qt::WindowModal);
    dlg.setMinimumDuration(0);
    dlg.setAutoClose(false);
    dlg.setAutoReset(false);

    QEventLoop loop;
    QObject::connect(worker, &QThread::finished, &loop, &QEventLoop::quit);
    QObject::connect(&dlg, &QProgressDialog::canceled, [&] { progress.cancel(); });
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, [&] { dlg.setValue(progress.percent()); });
    timer.start(100);
    worker->start();
    loop.exec();
    worker->wait();
    delete worker;
    timer.stop();

    // Zuerst auswerten und die Verbindung loesen: close() loest canceled() aus und wuerde sonst
    // einen erfolgreichen Lauf als abgebrochen melden.
    const bool cancelled = progress.isCancelled();
    QObject::disconnect(&dlg, &QProgressDialog::canceled, nullptr, nullptr);
    dlg.close();
    return !cancelled;
}

std::unique_ptr<core::IProgressSession> MainWindow::beginProgress(const QString& title, int itemCount)
{
    return std::make_unique<ProgressSession>(this, title, itemCount);
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (m_closeGuard && !m_closeGuard()) {
        event->ignore();
        return;
    }
    QSettings("PointForge", "PointForge").setValue("window/state", saveState());   // Anordnung der Fenster merken
    QMainWindow::closeEvent(event);
}

void MainWindow::showHelp(const QString& topic)
{
    if (!m_help)
        m_help = new HelpWindow(m_ctx, this);
    // Ein modaler Dialog sperrt alle anderen Fenster; dann wird das Hilfefenster selbst modal, sonst bleibt es unabhaengig.
    QWidget* modal = QApplication::activeModalWidget();
    const Qt::WindowModality want = (modal && modal != m_help) ? Qt::ApplicationModal : Qt::NonModal;
    if (m_help->windowModality() != want) {
        m_help->hide();
        m_help->setWindowModality(want);
    }
    m_help->showTopic(topic.isEmpty() ? QStringLiteral("start") : topic);
    m_help->show();
    m_help->raise();
    m_help->activateWindow();
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(event);
        if (ke->key() == Qt::Key_F1 && ke->modifiers() == Qt::NoModifier && !ke->isAutoRepeat()) {
            QWidget* w = QApplication::focusWidget();
            if (!w)
                w = QApplication::activeWindow();
            if (m_help && w && (w == m_help || m_help->isAncestorOf(w)))
                return false;                                   // im Hilfefenster selbst nichts tun
            QString topic;
            for (; w && topic.isEmpty(); w = w->parentWidget())
                topic = w->property("helpTopic").toString();
            showHelp(topic);
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

// Befehle, die zum Hauptfenster gehoeren: Hilfe, Befehlszeile, Makros.
void MainWindow::registerShellCommands()
{
    using core::CommandArgs;
    using core::CommandDescriptor;
    using core::CommandParam;
    auto& reg = m_ctx.commands();

    {
        CommandDescriptor c;
        c.id = QStringLiteral("app.help");
        c.title = QStringLiteral("Hilfe zu Befehlen");
        c.tooltip = QStringLiteral("Zeigt alle Befehle oder die Einzelheiten eines Befehls");
        c.aliases = {QStringLiteral("help"), QStringLiteral("hilfe"), QStringLiteral("?")};
        c.params = {{QStringLiteral("command"), CommandParam::Type::Text, QStringLiteral("Befehl, zu dem Einzelheiten angezeigt werden"), false}};
        c.aiCallable = true;
        c.execute = [](core::ApplicationContext& ctx) { ctx.log(ctx.commands().help()); };
        c.executeArgs = [](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
            ctx.log(ctx.commands().help(a.value(QStringLiteral("command")).toString()));
            return {};
        };
        reg.registerCommand(std::move(c));
    }
    {
        CommandDescriptor c;
        c.id = QStringLiteral("app.catalog");
        c.title = QStringLiteral("Befehlskatalog für die KI");
        c.tooltip = QStringLiteral("Listet die von der KI aufrufbaren Befehle mit Parametern");
        c.aliases = {QStringLiteral("catalog")};
        c.aiCallable = true;
        c.execute = [](core::ApplicationContext& ctx) { ctx.log(ctx.commands().catalog()); };
        reg.registerCommand(std::move(c));
    }
    {
        CommandDescriptor c;
        c.id = QStringLiteral("app.commandline");
        c.title = QStringLiteral("Befehlszeile");
        c.tooltip = QStringLiteral("Befehlszeile anzeigen und in das Eingabefeld springen");
        c.shortcut = QStringLiteral("Ctrl+K");
        c.menuPath = QStringLiteral("Werkzeuge/Befehlszeile");
        c.order = 901;
        c.execute = [this](core::ApplicationContext&) { m_commandLine->focusInput(); };
        reg.registerCommand(std::move(c));
    }

    // ---- Feste Teile der Oberflaeche als Befehle (damit Menue, Ribbon und Kuerzel sie wie alles andere umstellen koennen)
    {
        CommandDescriptor c;
        c.id = QStringLiteral("app.quit");
        c.title = QStringLiteral("Beenden");
        c.tooltip = QStringLiteral("Beendet PointForge");
        c.aliases = {QStringLiteral("beenden"), QStringLiteral("exit")};
        c.menuPath = QStringLiteral("Datei/Beenden");
        c.shortcut = QStringLiteral("Ctrl+Q");
        c.order = 990;
        c.quickAccessAllowed = false;
        c.execute = [this](core::ApplicationContext&) { close(); };
        reg.registerCommand(std::move(c));
    }
    {
        CommandDescriptor c;
        c.id = QStringLiteral("view.projectbrowser");
        c.title = QStringLiteral("Projektbrowser");
        c.tooltip = QStringLiteral("Blendet den Projektbrowser ein oder aus");
        c.aliases = {QStringLiteral("projektbrowser")};
        c.menuPath = QStringLiteral("Ansicht/Projektbrowser");
        c.order = 990;
        c.params = {{QStringLiteral("visible"), CommandParam::Type::Bool, QStringLiteral("ein/aus, leer = umschalten"), false}};
        c.isChecked = [this](const core::ApplicationContext&) { return m_browser->isVisible(); };
        c.execute = [this](core::ApplicationContext&) { m_browser->setVisible(!m_browser->isVisible()); };
        c.executeArgs = [this](core::ApplicationContext&, const CommandArgs& a) -> QString {
            m_browser->setVisible(a.contains(QStringLiteral("visible")) ? a.value(QStringLiteral("visible")).toBool() : !m_browser->isVisible());
            return {};
        };
        reg.registerCommand(std::move(c));
    }
    {
        CommandDescriptor c;
        c.id = QStringLiteral("view.properties");
        c.title = QStringLiteral("Eigenschaften");
        c.tooltip = QStringLiteral("Blendet das Eigenschaftenfenster für das gewählte Objekt ein oder aus");
        c.aliases = {QStringLiteral("eigenschaften"), QStringLiteral("properties")};
        c.menuPath = QStringLiteral("Ansicht/Eigenschaften");
        c.shortcut = QStringLiteral("Ctrl+1");
        c.order = 991;
        c.params = {{QStringLiteral("visible"), CommandParam::Type::Bool, QStringLiteral("ein/aus, leer = umschalten"), false}};
        c.isChecked = [this](const core::ApplicationContext&) { return m_props && m_props->isVisible(); };
        c.execute = [this](core::ApplicationContext&) { if (m_props) m_props->setVisible(!m_props->isVisible()); };
        c.executeArgs = [this](core::ApplicationContext&, const CommandArgs& a) -> QString {
            if (m_props)
                m_props->setVisible(a.contains(QStringLiteral("visible")) ? a.value(QStringLiteral("visible")).toBool() : !m_props->isVisible());
            return {};
        };
        reg.registerCommand(std::move(c));
    }
    {
        CommandDescriptor c;
        c.id = QStringLiteral("view.selectionbar");
        c.title = QStringLiteral("Auswahlleiste");
        c.tooltip = QStringLiteral("Blendet die Auswahlleiste über dem Ribbon ein oder aus");
        c.aliases = {QStringLiteral("auswahlleiste")};
        c.menuPath = QStringLiteral("Ansicht/Auswahlleiste");
        c.order = 991;
        c.params = {{QStringLiteral("visible"), CommandParam::Type::Bool, QStringLiteral("ein/aus, leer = umschalten"), false}};
        c.isChecked = [this](const core::ApplicationContext&) {
            auto* bar = findChild<QToolBar*>(QStringLiteral("SelectionToolBar"));
            return bar && bar->isVisible();
        };
        auto toggle = [this](const CommandArgs& a) {
            if (auto* bar = findChild<QToolBar*>(QStringLiteral("SelectionToolBar")))
                bar->setVisible(a.contains(QStringLiteral("visible")) ? a.value(QStringLiteral("visible")).toBool() : !bar->isVisible());
        };
        c.execute = [toggle](core::ApplicationContext&) { toggle({}); };
        c.executeArgs = [toggle](core::ApplicationContext&, const CommandArgs& a) -> QString { toggle(a); return {}; };
        reg.registerCommand(std::move(c));
    }
    {
        CommandDescriptor c;
        c.id = QStringLiteral("select.pick");
        c.title = QStringLiteral("Scan picken");
        c.tooltip = QStringLiteral("Scans durch Anklicken auswählen (ein/aus)");
        c.aliases = {QStringLiteral("picken")};
        c.menuPath = QStringLiteral("Bearbeiten/Auswahl/Scan picken");
        c.order = 810;
        c.isChecked = [](const core::ApplicationContext& ctx) { return ctx.selection().mode() == core::SelectionManager::Mode::Pick; };
        c.execute = [this](core::ApplicationContext&) {
            auto& s = m_ctx.selection();
            s.setMode(s.mode() == core::SelectionManager::Mode::Pick ? core::SelectionManager::Mode::None : core::SelectionManager::Mode::Pick);
        };
        reg.registerCommand(std::move(c));
    }
    {
        CommandDescriptor c;
        c.id = QStringLiteral("select.window");
        c.title = QStringLiteral("Scans per Fenster");
        c.tooltip = QStringLiteral("Scans mit einem aufgezogenen Fenster auswählen (ein/aus)");
        c.aliases = {QStringLiteral("auswahlfenster")};
        c.menuPath = QStringLiteral("Bearbeiten/Auswahl/Scans per Fenster");
        c.order = 811;
        c.isChecked = [](const core::ApplicationContext& ctx) { return ctx.selection().mode() == core::SelectionManager::Mode::Window; };
        c.execute = [this](core::ApplicationContext&) {
            auto& s = m_ctx.selection();
            s.setMode(s.mode() == core::SelectionManager::Mode::Window ? core::SelectionManager::Mode::None : core::SelectionManager::Mode::Window);
        };
        reg.registerCommand(std::move(c));
    }
    {
        CommandDescriptor c;
        c.id = QStringLiteral("select.target");
        c.title = QStringLiteral("Auswahlziel");
        c.tooltip = QStringLiteral("Was gewählt wird: Standpunkt, gesamter Scan oder Teilscan");
        c.aliases = {QStringLiteral("auswahlziel")};
        c.menuPath = QStringLiteral("Bearbeiten/Auswahl/Auswahlziel");
        c.order = 812;
        c.params = {{QStringLiteral("ziel"), CommandParam::Type::Text, QStringLiteral("standpunkt, scan oder teilscan (auch 0, 1, 2)"), true}};
        c.executeArgs = [this](core::ApplicationContext&, const CommandArgs& a) -> QString {
            const QString v = a.value(QStringLiteral("ziel")).toString().trimmed().toLower();
            int t = -1;
            if (v == QLatin1String("0") || v.startsWith(QLatin1String("stand"))) t = 0;
            else if (v == QLatin1String("1") || v == QLatin1String("scan") || v.startsWith(QLatin1String("gesamt"))) t = 1;
            else if (v == QLatin1String("2") || v.startsWith(QLatin1String("teil"))) t = 2;
            if (t < 0)
                return core::uiText(QStringLiteral("Unbekanntes Ziel \"%1\". Erlaubt: standpunkt, scan, teilscan.")).arg(v);
            m_ctx.selection().setTarget(static_cast<core::SelectionManager::Target>(t));
            return {};
        };
        c.execute = [this](core::ApplicationContext&) {      // ohne Parameter: der Reihe nach weiterschalten
            auto& s = m_ctx.selection();
            s.setTarget(static_cast<core::SelectionManager::Target>((static_cast<int>(s.target()) + 1) % 3));
        };
        reg.registerCommand(std::move(c));
    }
    {
        CommandDescriptor c;
        c.id = QStringLiteral("select.clear");
        c.title = QStringLiteral("Auswahl aufheben");
        c.tooltip = QStringLiteral("Alle gewählten Scans abwählen");
        c.aliases = {QStringLiteral("abwaehlen")};
        c.menuPath = QStringLiteral("Bearbeiten/Auswahl/Auswahl aufheben");
        c.order = 820;
        c.execute = [this](core::ApplicationContext&) { m_ctx.selection().clear(); };
        reg.registerCommand(std::move(c));
    }

    {
        CommandDescriptor c;
        c.id = QStringLiteral("help.show");
        c.title = QStringLiteral("Hilfe anzeigen");
        c.tooltip = QStringLiteral("Öffnet die Hilfe (F1: Thema zum aktuellen Fenster)");
        c.aliases = {QStringLiteral("handbuch"), QStringLiteral("hilfefenster")};
        c.menuPath = QStringLiteral("Hilfe/Hilfe anzeigen");
        c.order = 10;
        c.params = {{QStringLiteral("topic"), CommandParam::Type::Text, QStringLiteral("Thema (z. B. zielmarken), leer = Startseite"), false}};
        c.execute = [this](core::ApplicationContext&) { showHelp(); };
        c.executeArgs = [this](core::ApplicationContext&, const CommandArgs& a) -> QString {
            showHelp(a.value(QStringLiteral("topic")).toString());
            return {};
        };
        reg.registerCommand(std::move(c));
    }
    {
        CommandDescriptor c;
        c.id = QStringLiteral("help.commands");
        c.title = QStringLiteral("Befehlsübersicht");
        c.tooltip = QStringLiteral("Zeigt alle Befehle mit Menüpfad, Kurzname und Parametern in der Hilfe");
        c.aliases = {QStringLiteral("befehle")};
        c.menuPath = QStringLiteral("Hilfe/Befehlsübersicht");
        c.order = 20;
        c.execute = [this](core::ApplicationContext&) { showHelp(QStringLiteral("befehle")); };
        reg.registerCommand(std::move(c));
    }
    {
        CommandDescriptor c;
        c.id = QStringLiteral("help.about");
        c.title = QStringLiteral("Über PointForge");
        c.tooltip = QStringLiteral("Zeigt Version und Hinweise zum Programm");
        c.aliases = {QStringLiteral("about"), QStringLiteral("info")};
        c.menuPath = QStringLiteral("Hilfe/Über PointForge");
        c.order = 90;
        c.execute = [this](core::ApplicationContext&) {
            QString v = QCoreApplication::applicationVersion();
            if (v.isEmpty())
                v = QStringLiteral("0.1");
            QMessageBox::about(this, core::uiText(QStringLiteral("Über PointForge")),
                               core::uiText(QStringLiteral("<b>PointForge</b> Version %1<br><br>"
                                                           "Viewer und Registrierung für Punktwolken (C++20, Qt 6, VTK).<br>"
                                                           "Hilfe: F1 oder Menü Hilfe."))
                                   .arg(v));
        };
        reg.registerCommand(std::move(c));
    }

    // ---- Anpassung der Oberfläche (wie die CUI in AutoCAD): Menü, Ribbon, Kürzel, Reihenfolge
    {
        auto finishUi = [this](core::ApplicationContext&) -> QString { return commitUiEdit(); };
        auto resolveId = [](core::ApplicationContext& ctx, const QString& word, QString& id) -> QString {
            QString err;
            const core::CommandDescriptor* d = ctx.commands().resolve(word, &err);
            if (!d)
                return err.isEmpty() ? QStringLiteral("Unbekannter Befehl: %1").arg(word) : err;
            id = d->id;
            return {};
        };
        auto isDefaultWord = [](const QString& v) { return v == QLatin1String("default") || v == QLatin1String("standard"); };

        {
            CommandDescriptor c;
            c.id = QStringLiteral("ui.list");
            c.title = QStringLiteral("Oberfläche: Befehle auflisten");
            c.tooltip = QStringLiteral("Listet Befehle mit Menüort, Reiter, Gruppe und Kürzel (Stern: angepasst)");
            c.aliases = {QStringLiteral("uilist")};
            c.params = {{QStringLiteral("filter"), CommandParam::Type::Text, QStringLiteral("Teil der ID oder des Namens"), false}};
            c.execute = [](core::ApplicationContext& ctx) {
                const auto cmds = ctx.commands().all();
                QStringList tabs;
                for (const auto& d : cmds)
                    if (!d.ribbonTab.isEmpty() && !tabs.contains(d.ribbonTab))
                        tabs << d.ribbonTab;
                ctx.log(QStringLiteral("Reiter: %1\nBefehle mit Filter: ui.list <Teil>").arg(tabs.join(QStringLiteral(", "))));
            };
            c.executeArgs = [](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
                const QString f = a.value(QStringLiteral("filter")).toString().trimmed();
                auto cmds = ctx.commands().all();
                std::stable_sort(cmds.begin(), cmds.end(), [](const core::CommandDescriptor& x, const core::CommandDescriptor& y) { return x.id < y.id; });
                QStringList lines;
                for (const auto& d : cmds) {
                    if (!f.isEmpty() && !d.id.contains(f, Qt::CaseInsensitive) && !d.title.contains(f, Qt::CaseInsensitive))
                        continue;
                    const bool custom = ctx.commands().ui().commands.count(d.id.toStdString()) > 0;
                    lines << QStringLiteral("%1%2  „%3“  Menü: %4  Ribbon: %5  Kürzel: %6  Reihenfolge: %7")
                                 .arg(custom ? QStringLiteral("* ") : QStringLiteral("  "), d.id, d.title,
                                      d.menuPath.isEmpty() ? QStringLiteral("-") : d.menuPath,
                                      d.ribbonTab.isEmpty() ? QStringLiteral("-") : d.ribbonTab + QLatin1Char('/') + d.ribbonGroup,
                                      d.shortcut.isEmpty() ? QStringLiteral("-") : d.shortcut)
                                 .arg(d.order);
                }
                ctx.log(lines.isEmpty() ? QStringLiteral("Kein Befehl gefunden.") : lines.join(QLatin1Char('\n')));
                return {};
            };
            reg.registerCommand(std::move(c));
        }
        {
            CommandDescriptor c;
            c.id = QStringLiteral("ui.set");
            c.title = QStringLiteral("Oberfläche: Befehl anpassen");
            c.tooltip = QStringLiteral("Ändert Name, Kürzel, Menüordner, Reiter, Gruppe oder Reihenfolge eines Befehls (Wert - = ausblenden, default = Standard)");
            c.aliases = {QStringLiteral("uiset")};
            c.params = {{QStringLiteral("command"), CommandParam::Type::Text, QStringLiteral("Befehl"), true},
                        {QStringLiteral("field"), CommandParam::Type::Text, QStringLiteral("title, shortcut, menu, tab, group oder order"), true},
                        {QStringLiteral("value"), CommandParam::Type::Text, QStringLiteral("neuer Wert; - = nicht vorhanden; default = Standard"), true}};
            c.executeArgs = [finishUi, resolveId, isDefaultWord](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
                QString id;
                if (const QString e = resolveId(ctx, a.value(QStringLiteral("command")).toString(), id); !e.isEmpty())
                    return e;
                const QString field = a.value(QStringLiteral("field")).toString().trimmed().toLower();
                const QString value = a.value(QStringLiteral("value")).toString().trimmed();
                if (field == QLatin1String("shortcut") && value != QLatin1String("-") && !isDefaultWord(value)) {
                    const QKeySequence ks(value, QKeySequence::PortableText);
                    if (ks.isEmpty())
                        return QStringLiteral("„%1“ ist kein gültiges Kürzel (z. B. Ctrl+Shift+K).").arg(value);
                    for (const auto& d : ctx.commands().all())
                        if (d.id != id && !d.shortcut.isEmpty() && QKeySequence(d.shortcut, QKeySequence::PortableText) == ks)
                            return QStringLiteral("Das Kürzel %1 gehört schon zu „%2“ (%3).").arg(value, d.title, d.id);
                }
                if (field == QLatin1String("menu") && (value.startsWith(QLatin1Char('/')) || value.endsWith(QLatin1Char('/'))))
                    return QStringLiteral("Der Menüordner darf nicht mit / beginnen oder enden (z. B. Ansicht/Farbmodus).");
                const std::string err = ctx.commands().ui().set(id.toStdString(), field.toStdString(), value.toStdString());
                if (!err.empty())
                    return QString::fromStdString(err);
                const QString e = finishUi(ctx);
                ctx.log(QStringLiteral("Angepasst: %1 · %2 = %3").arg(id, field, value));
                return e;
            };
            reg.registerCommand(std::move(c));
        }
        {
            CommandDescriptor c;
            c.id = QStringLiteral("ui.hide");
            c.title = QStringLiteral("Oberfläche: Befehl ausblenden");
            c.tooltip = QStringLiteral("Blendet einen Befehl im Menü, im Ribbon oder in beiden aus (ui.show holt ihn zurück)");
            c.aliases = {QStringLiteral("uihide")};
            c.params = {{QStringLiteral("command"), CommandParam::Type::Text, QStringLiteral("Befehl"), true},
                        {QStringLiteral("where"), CommandParam::Type::Text, QStringLiteral("menu, ribbon oder all (Standard)"), false}};
            c.executeArgs = [finishUi, resolveId](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
                QString id;
                if (const QString e = resolveId(ctx, a.value(QStringLiteral("command")).toString(), id); !e.isEmpty())
                    return e;
                const QString where = a.value(QStringLiteral("where")).toString().trimmed().toLower();
                const bool menu = where.isEmpty() || where == QLatin1String("all") || where == QLatin1String("menu");
                const bool ribbon = where.isEmpty() || where == QLatin1String("all") || where == QLatin1String("ribbon");
                if (!menu && !ribbon)
                    return QStringLiteral("Ort unbekannt: %1 (menu, ribbon oder all).").arg(where);
                if (menu && ctx.commands().uiProtected(id) && !ribbon)
                    return QStringLiteral("Dieser Menüeintrag bleibt immer erhalten.");
                if (menu)
                    ctx.commands().ui().set(id.toStdString(), "menu", core::kUiNone);
                if (ribbon)
                    ctx.commands().ui().set(id.toStdString(), "tab", core::kUiNone);
                const QString e = finishUi(ctx);
                ctx.log(QStringLiteral("Ausgeblendet: %1 (%2). Zurückholen: ui.show %1").arg(id, menu && ribbon ? QStringLiteral("Menü und Ribbon") : menu ? QStringLiteral("Menü") : QStringLiteral("Ribbon")));
                return e;
            };
            reg.registerCommand(std::move(c));
        }
        {
            CommandDescriptor c;
            c.id = QStringLiteral("ui.show");
            c.title = QStringLiteral("Oberfläche: Befehl wieder einblenden");
            c.tooltip = QStringLiteral("Nimmt das Ausblenden eines Befehls zurück (Standardplatz in Menü und Ribbon)");
            c.aliases = {QStringLiteral("uishow")};
            c.params = {{QStringLiteral("command"), CommandParam::Type::Text, QStringLiteral("Befehl"), true}};
            c.executeArgs = [finishUi, resolveId](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
                QString id;
                if (const QString e = resolveId(ctx, a.value(QStringLiteral("command")).toString(), id); !e.isEmpty())
                    return e;
                auto& ui = ctx.commands().ui();
                const std::string sid = id.toStdString();
                bool hiddenInMenu = false, hiddenInRibbon = false;
                if (const auto it = ui.commands.find(sid); it != ui.commands.end()) {
                    hiddenInMenu = it->second.menu && *it->second.menu == core::kUiNone;
                    hiddenInRibbon = it->second.tab && *it->second.tab == core::kUiNone;
                }
                if (hiddenInMenu)
                    ui.set(sid, "menu", "default");
                if (hiddenInRibbon)
                    ui.set(sid, "tab", "default");
                const QString e = finishUi(ctx);
                ctx.log(QStringLiteral("Eingeblendet: %1").arg(id));
                return e;
            };
            reg.registerCommand(std::move(c));
        }
        {
            CommandDescriptor c;
            c.id = QStringLiteral("ui.reset");
            c.title = QStringLiteral("Oberfläche zurücksetzen");
            c.tooltip = QStringLiteral("Setzt Menü, Ribbon, Kürzel und Reihenfolge auf den Standard zurück");
            c.aliases = {QStringLiteral("uireset")};
            c.menuPath = QStringLiteral("Werkzeuge/Oberfläche zurücksetzen");
            c.order = 905;
            c.params = {{QStringLiteral("what"), CommandParam::Type::Text, QStringLiteral("all (Standard) oder ein Befehl"), false}};
            c.execute = [this, finishUi](core::ApplicationContext& ctx) {
                if (ctx.commands().ui().empty()) {
                    QMessageBox::information(this, core::uiText(QStringLiteral("Oberfläche zurücksetzen")),
                                             core::uiText(QStringLiteral("Die Oberfläche ist nicht angepasst.")));
                    return;
                }
                if (QMessageBox::question(this, core::uiText(QStringLiteral("Oberfläche zurücksetzen")),
                                          core::uiText(QStringLiteral("Alle Anpassungen von Menü, Ribbon und Kürzeln verwerfen?"))) != QMessageBox::Yes)
                    return;
                ctx.commands().ui().clear();
                finishUi(ctx);
                ctx.log(QStringLiteral("Oberfläche auf den Standard zurückgesetzt."));
            };
            c.executeArgs = [finishUi, resolveId](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
                const QString what = a.value(QStringLiteral("what")).toString().trimmed();
                if (what.isEmpty() || what.toLower() == QLatin1String("all")) {
                    ctx.commands().ui().clear();
                } else {
                    QString id;
                    if (const QString e = resolveId(ctx, what, id); !e.isEmpty())
                        return e;
                    ctx.commands().ui().resetCommand(id.toStdString());
                }
                const QString e = finishUi(ctx);
                ctx.log(QStringLiteral("Zurückgesetzt: %1").arg(what.isEmpty() ? QStringLiteral("alles") : what));
                return e;
            };
            reg.registerCommand(std::move(c));
        }
        {
            CommandDescriptor c;
            c.id = QStringLiteral("ui.tabtitle");
            c.title = QStringLiteral("Oberfläche: Reiter umbenennen");
            c.tooltip = QStringLiteral("Gibt einem Ribbon-Reiter einen anderen Namen (default = Standardname)");
            c.aliases = {QStringLiteral("uitabtitle")};
            c.params = {{QStringLiteral("tab"), CommandParam::Type::Text, QStringLiteral("Reiter-ID (siehe ui.list), z. B. view"), true},
                        {QStringLiteral("title"), CommandParam::Type::Text, QStringLiteral("neuer Name oder default"), true}};
            c.executeArgs = [finishUi, isDefaultWord](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
                const QString tab = a.value(QStringLiteral("tab")).toString().trimmed();
                const QString title = a.value(QStringLiteral("title")).toString().trimmed();
                if (tab.isEmpty() || title.isEmpty())
                    return QStringLiteral("Reiter und Name angeben.");
                if (isDefaultWord(title))
                    ctx.commands().ui().tabTitles.erase(tab.toStdString());
                else
                    ctx.commands().ui().tabTitles[tab.toStdString()] = title.toStdString();
                return finishUi(ctx);
            };
            reg.registerCommand(std::move(c));
        }
        {
            CommandDescriptor c;
            c.id = QStringLiteral("ui.taborder");
            c.title = QStringLiteral("Oberfläche: Reihenfolge der Reiter");
            c.tooltip = QStringLiteral("Legt die Reihenfolge der Ribbon-Reiter fest, z. B. register,home,view (default = Standard)");
            c.aliases = {QStringLiteral("uitaborder")};
            c.params = {{QStringLiteral("list"), CommandParam::Type::Text, QStringLiteral("Reiter-IDs, durch Komma getrennt, oder default"), true}};
            c.executeArgs = [finishUi, isDefaultWord](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
                const QString v = a.value(QStringLiteral("list")).toString().trimmed();
                ctx.commands().ui().tabOrder = isDefaultWord(v) ? std::vector<std::string>() : core::UiCustomizationData::splitList(v.toStdString());
                return finishUi(ctx);
            };
            reg.registerCommand(std::move(c));
        }
        {
            CommandDescriptor c;
            c.id = QStringLiteral("ui.menuorder");
            c.title = QStringLiteral("Oberfläche: Reihenfolge der Menüs");
            c.tooltip = QStringLiteral("Legt die Reihenfolge der obersten Menüs fest, z. B. Datei,Ansicht,Registrieren (default = Standard)");
            c.aliases = {QStringLiteral("uimenuorder")};
            c.params = {{QStringLiteral("list"), CommandParam::Type::Text, QStringLiteral("Menünamen, durch Komma getrennt, oder default"), true}};
            c.executeArgs = [finishUi, isDefaultWord](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
                const QString v = a.value(QStringLiteral("list")).toString().trimmed();
                ctx.commands().ui().menuOrder = isDefaultWord(v) ? std::vector<std::string>() : core::UiCustomizationData::splitList(v.toStdString());
                return finishUi(ctx);
            };
            reg.registerCommand(std::move(c));
        }
        {
            CommandDescriptor c;
            c.id = QStringLiteral("ui.export");
            c.title = QStringLiteral("Oberfläche: Anpassung exportieren");
            c.tooltip = QStringLiteral("Speichert die Anpassung von Menü, Ribbon und Kürzeln in eine Datei (zum Weitergeben oder Sichern)");
            c.aliases = {QStringLiteral("uiexport")};
            c.params = {{QStringLiteral("file"), CommandParam::Type::Text, QStringLiteral("Zieldatei (.pfu)"), true}};
            c.executeArgs = [](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
                const QString path = a.value(QStringLiteral("file")).toString().trimmed();
                if (path.isEmpty())
                    return QStringLiteral("Dateiname fehlt.");
                if (ctx.commands().ui().empty())
                    return QStringLiteral("Es gibt keine Anpassung zu exportieren.");
                QString err;
                if (!ctx.commands().saveUi(path, &err, true))
                    return err;
                ctx.log(QStringLiteral("Exportiert nach %1").arg(path));
                return {};
            };
            reg.registerCommand(std::move(c));
        }
        {
            CommandDescriptor c;
            c.id = QStringLiteral("ui.import");
            c.title = QStringLiteral("Oberfläche: Anpassung importieren");
            c.tooltip = QStringLiteral("Liest eine Anpassung aus einer Datei und ersetzt damit die bisherige");
            c.aliases = {QStringLiteral("uiimport")};
            c.params = {{QStringLiteral("file"), CommandParam::Type::Text, QStringLiteral("Quelldatei (.pfu)"), true}};
            c.executeArgs = [finishUi](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
                const QString path = a.value(QStringLiteral("file")).toString().trimmed();
                if (path.isEmpty() || !QFile::exists(path))
                    return QStringLiteral("Die Datei „%1“ gibt es nicht.").arg(path);
                core::UiCustomizationData backup = ctx.commands().ui();
                QString err;
                if (!ctx.commands().loadUi(path, &err) && !err.isEmpty()) {
                    ctx.commands().ui() = backup;                 // fehlerhafte Datei: nichts ändern
                    return err;
                }
                const QString e = finishUi(ctx);
                ctx.log(QStringLiteral("Importiert aus %1").arg(path));
                return e;
            };
            reg.registerCommand(std::move(c));
        }

        // ---- Arbeitsbereiche
        {
            CommandDescriptor c;
            c.id = QStringLiteral("ui.workspace");
            c.title = QStringLiteral("Arbeitsbereich wechseln");
            c.tooltip = QStringLiteral("Wechselt die Oberfläche (Menü, Ribbon, Kürzel); ohne Namen: Liste der Arbeitsbereiche");
            c.aliases = {QStringLiteral("workspace"), QStringLiteral("arbeitsbereich")};
            c.params = {{QStringLiteral("name"), CommandParam::Type::Text, QStringLiteral("Name des Arbeitsbereichs (Standard = eingebaut)"), false}};
            auto listWs = [this](core::ApplicationContext& ctx) {
                QStringList lines;
                lines << QStringLiteral("%1 Standard").arg(m_activeWs == core::CommandRegistry::standardWorkspace() ? QStringLiteral("*") : QStringLiteral(" "));
                for (const QString& n : ctx.commands().workspaceNames())
                    lines << QStringLiteral("%1 %2").arg(n == m_activeWs ? QStringLiteral("*") : QStringLiteral(" "), n);
                ctx.log(QStringLiteral("Arbeitsbereiche (* = aktiv):\n") + lines.join(QLatin1Char('\n')));
            };
            c.execute = listWs;
            c.executeArgs = [this, listWs](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
                const QString name = a.value(QStringLiteral("name")).toString().trimmed();
                if (name.isEmpty()) {
                    listWs(ctx);
                    return {};
                }
                return switchWorkspace(name);
            };
            reg.registerCommand(std::move(c));
        }
        {
            CommandDescriptor c;
            c.id = QStringLiteral("ui.workspace.list");
            c.title = QStringLiteral("Arbeitsbereiche auflisten");
            c.tooltip = QStringLiteral("Listet die gespeicherten Arbeitsbereiche (Stern: aktiv)");
            c.aliases = {QStringLiteral("workspaces")};
            c.execute = [](core::ApplicationContext& ctx) { ctx.commands().execute(QStringLiteral("ui.workspace"), ctx); };
            reg.registerCommand(std::move(c));
        }
        {
            CommandDescriptor c;
            c.id = QStringLiteral("ui.customize");
            c.title = QStringLiteral("Oberfläche anpassen …");
            c.tooltip = QStringLiteral("Fenster, Ribbon, Menü, Kürzel und Arbeitsbereiche einstellen (wie die CUI in AutoCAD)");
            c.aliases = {QStringLiteral("cui"), QStringLiteral("anpassen"), QStringLiteral("customize")};
            c.menuPath = QStringLiteral("Werkzeuge/Oberfläche anpassen …");
            c.execute = [this](core::ApplicationContext&) {
                UiCustomizeDialog dlg(this, m_ctx);
                dlg.exec();
            };
            reg.registerCommand(std::move(c));
        }
        {
            CommandDescriptor c;
            c.id = QStringLiteral("ui.workspace.save");
            c.title = QStringLiteral("Arbeitsbereich speichern unter …");
            c.tooltip = QStringLiteral("Speichert die aktuelle Oberfläche samt Fensteranordnung unter einem Namen und macht sie aktiv");
            c.aliases = {QStringLiteral("workspace.save")};
            c.menuPath = QStringLiteral("Werkzeuge/Arbeitsbereich speichern unter …");
            c.order = 903;
            c.params = {{QStringLiteral("name"), CommandParam::Type::Text, QStringLiteral("Name des Arbeitsbereichs"), true},
                        {QStringLiteral("overwrite"), CommandParam::Type::Bool, QStringLiteral("ja: einen vorhandenen überschreiben"), false}};
            c.execute = [this](core::ApplicationContext&) {
                bool ok = false;
                const QString name = QInputDialog::getText(this, core::uiText(QStringLiteral("Arbeitsbereich speichern unter")),
                                                           core::uiText(QStringLiteral("Name des Arbeitsbereichs:")), QLineEdit::Normal,
                                                           m_activeWs == core::CommandRegistry::standardWorkspace() ? QString() : m_activeWs, &ok)
                                         .trimmed();
                if (!ok || name.isEmpty())
                    return;
                bool overwrite = false;
                if (m_ctx.commands().workspaceNames().contains(name, Qt::CaseInsensitive)) {
                    if (QMessageBox::question(this, core::uiText(QStringLiteral("Arbeitsbereich speichern unter")),
                                              core::uiText(QStringLiteral("Den Arbeitsbereich „%1“ gibt es schon. Überschreiben?")).arg(name)) != QMessageBox::Yes)
                        return;
                    overwrite = true;
                }
                const QString e = saveWorkspaceAs(name, overwrite);
                if (!e.isEmpty())
                    QMessageBox::warning(this, core::uiText(QStringLiteral("Arbeitsbereich speichern unter")), e);
                else
                    m_ctx.log(core::uiText(QStringLiteral("Arbeitsbereich „%1“ gespeichert und aktiv.")).arg(name));
            };
            c.executeArgs = [this](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
                const QString name = a.value(QStringLiteral("name")).toString().trimmed();
                const bool overwrite = a.value(QStringLiteral("overwrite")).toBool();
                const QString e = saveWorkspaceAs(name, overwrite || name == m_activeWs);
                if (e.isEmpty())
                    ctx.log(core::uiText(QStringLiteral("Arbeitsbereich „%1“ gespeichert und aktiv.")).arg(name));
                return e;
            };
            reg.registerCommand(std::move(c));
        }
        {
            CommandDescriptor c;
            c.id = QStringLiteral("ui.workspace.delete");
            c.title = QStringLiteral("Arbeitsbereich löschen …");
            c.tooltip = QStringLiteral("Löscht einen gespeicherten Arbeitsbereich (der Standard bleibt)");
            c.aliases = {QStringLiteral("workspace.delete")};
            c.menuPath = QStringLiteral("Werkzeuge/Arbeitsbereich löschen …");
            c.order = 904;
            c.params = {{QStringLiteral("name"), CommandParam::Type::Text, QStringLiteral("Name des Arbeitsbereichs"), true}};
            c.execute = [this](core::ApplicationContext& ctx) {
                const QStringList names = ctx.commands().workspaceNames();
                if (names.isEmpty()) {
                    QMessageBox::information(this, core::uiText(QStringLiteral("Arbeitsbereich löschen")),
                                             core::uiText(QStringLiteral("Es gibt keine gespeicherten Arbeitsbereiche.")));
                    return;
                }
                bool ok = false;
                const QString name = QInputDialog::getItem(this, core::uiText(QStringLiteral("Arbeitsbereich löschen")),
                                                           core::uiText(QStringLiteral("Welcher Arbeitsbereich soll gelöscht werden?")), names,
                                                           std::max(0, static_cast<int>(names.indexOf(m_activeWs))), false, &ok);
                if (!ok || name.isEmpty())
                    return;
                if (QMessageBox::question(this, core::uiText(QStringLiteral("Arbeitsbereich löschen")),
                                          core::uiText(QStringLiteral("Den Arbeitsbereich „%1“ endgültig löschen?")).arg(name)) != QMessageBox::Yes)
                    return;
                const QString e = deleteWorkspace(name);
                if (!e.isEmpty())
                    QMessageBox::warning(this, core::uiText(QStringLiteral("Arbeitsbereich löschen")), e);
            };
            c.executeArgs = [this](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
                const QString name = a.value(QStringLiteral("name")).toString().trimmed();
                const QString e = deleteWorkspace(name);
                if (e.isEmpty())
                    ctx.log(core::uiText(QStringLiteral("Arbeitsbereich „%1“ gelöscht.")).arg(name));
                return e;
            };
            reg.registerCommand(std::move(c));
        }
    }

    // ---- Makros
    auto startRec = [](core::ApplicationContext& ctx, const QString& name) -> QString {
        if (name.trimmed().isEmpty())
            return QStringLiteral("Name fehlt.");
        if (!ctx.commands().startRecording(name.trimmed()))
            return QStringLiteral("Es wird bereits ein Makro aufgezeichnet (macro.stop beendet es).");
        ctx.log(QStringLiteral("Aufzeichnung „%1“ gestartet. Mit „macro.stop“ beenden.").arg(name.trimmed()));
        return {};
    };
    auto runMacro = [](core::ApplicationContext& ctx, const QString& path) -> QString {
        QString err;
        const QStringList lines = core::CommandRegistry::readMacro(path, &err);
        if (!err.isEmpty())
            return err;
        const core::CommandResult r = ctx.commands().runMacro(lines, ctx);
        if (r.ok)
            ctx.log(QStringLiteral("Makro beendet."));
        return r.ok ? QString() : r.message;
    };
    {
        CommandDescriptor c;
        c.id = QStringLiteral("macro.record");
        c.title = QStringLiteral("Makro aufzeichnen …");
        c.tooltip = QStringLiteral("Beginnt, die eingegebenen Befehle und die Eingaben in Transformationsfenstern als Makro aufzuzeichnen");
        c.ribbonTab = QStringLiteral("tools");
        c.ribbonGroup = QStringLiteral("Makro");
        c.menuPath = QStringLiteral("Werkzeuge/Makro aufzeichnen …");
        c.order = 700;
        c.aliases = {QStringLiteral("record")};
        c.params = {{QStringLiteral("name"), CommandParam::Type::Text, QStringLiteral("Name des Makros"), true}};
        c.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.commands().isRecording(); };
        c.execute = [this, startRec](core::ApplicationContext& ctx) {
            bool ok = false;
            const QString name = QInputDialog::getText(this, QStringLiteral("Makro aufzeichnen"), QStringLiteral("Name des Makros:"),
                                                       QLineEdit::Normal, QString(), &ok);
            if (!ok)
                return;
            const QString err = startRec(ctx, name);
            if (!err.isEmpty())
                ctx.log(err);
        };
        c.executeArgs = [startRec](core::ApplicationContext& ctx, const CommandArgs& a) { return startRec(ctx, a.value(QStringLiteral("name")).toString()); };
        reg.registerCommand(std::move(c));
    }
    {
        CommandDescriptor c;
        c.id = QStringLiteral("macro.stop");
        c.title = QStringLiteral("Aufzeichnung beenden");
        c.tooltip = QStringLiteral("Beendet die Aufzeichnung und speichert das Makro");
        c.ribbonTab = QStringLiteral("tools");
        c.ribbonGroup = QStringLiteral("Makro");
        c.menuPath = QStringLiteral("Werkzeuge/Aufzeichnung beenden");
        c.order = 701;
        c.aliases = {QStringLiteral("stop")};
        c.isEnabled = [](const core::ApplicationContext& ctx) { return ctx.commands().isRecording(); };
        c.execute = [](core::ApplicationContext& ctx) {
            const QString name = ctx.commands().recordingName();
            const QStringList lines = ctx.commands().stopRecording();
            const QString path = core::CommandRegistry::macroPath(name);
            QString err;
            if (core::CommandRegistry::writeMacro(path, name, lines, &err))
                ctx.log(QStringLiteral("Makro „%1“ mit %2 Zeilen gespeichert: %3").arg(name).arg(lines.size()).arg(QDir::toNativeSeparators(path)));
            else
                ctx.log(QStringLiteral("Makro konnte nicht gespeichert werden: ") + err);
        };
        reg.registerCommand(std::move(c));
    }
    {
        CommandDescriptor c;
        c.id = QStringLiteral("macro.run");
        c.title = QStringLiteral("Makro ausführen …");
        c.tooltip = QStringLiteral("Führt die Befehle einer Makrodatei (.pfm) nacheinander aus");
        c.ribbonTab = QStringLiteral("tools");
        c.ribbonGroup = QStringLiteral("Makro");
        c.menuPath = QStringLiteral("Werkzeuge/Makro ausführen …");
        c.order = 702;
        c.aliases = {QStringLiteral("run")};
        c.params = {{QStringLiteral("name"), CommandParam::Type::Text, QStringLiteral("Name des Makros oder Dateipfad (.pfm)"), true}};
        c.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.commands().isRecording(); };
        c.execute = [this, runMacro](core::ApplicationContext& ctx) {
            const QString file = QFileDialog::getOpenFileName(this, QStringLiteral("Makro ausführen"),
                                                              core::CommandRegistry::macroDir(),
                                                              QStringLiteral("Makros (*.pfm);;Alle Dateien (*)"));
            if (file.isEmpty())
                return;
            const QString err = runMacro(ctx, file);
            if (!err.isEmpty())
                ctx.log(err);
        };
        c.executeArgs = [runMacro](core::ApplicationContext& ctx, const CommandArgs& a) {
            return runMacro(ctx, core::CommandRegistry::macroPath(a.value(QStringLiteral("name")).toString()));
        };
        reg.registerCommand(std::move(c));
    }
    {
        CommandDescriptor c;
        c.id = QStringLiteral("macro.list");
        c.title = QStringLiteral("Makros auflisten");
        c.tooltip = QStringLiteral("Zeigt die gespeicherten Makros");
        c.aliases = {QStringLiteral("macros")};
        c.execute = [](core::ApplicationContext& ctx) {
            const QStringList names = core::CommandRegistry::macroNames();
            ctx.log(names.isEmpty() ? QStringLiteral("Keine Makros in %1").arg(QDir::toNativeSeparators(core::CommandRegistry::macroDir()))
                                    : QStringLiteral("Makros (%1):\n  %2").arg(QDir::toNativeSeparators(core::CommandRegistry::macroDir()), names.join(QStringLiteral("\n  "))));
        };
        reg.registerCommand(std::move(c));
    }
}

void MainWindow::openTransformDialog(const QString& id, bool isGroup)
{
    TransformDialog dlg(m_ctx, isGroup ? TransformDialog::Target::Group : TransformDialog::Target::Scan, id, this);
    dlg.exec();
}

void MainWindow::openTargetTemplateDialog(const QString& id)
{
    TargetTemplateDialog dlg(m_ctx, id, this);
    dlg.exec();
}

void MainWindow::openRegistrationGroups()
{
    RegistrationGroupsDialog dlg(m_ctx, this);
    dlg.exec();
}

void MainWindow::buildCommandUi()
{
    if (m_commandLine)
        m_commandLine->updateCompletions();
    // Alte Menüs wirklich entfernen (clear() lässt sie als Kinder der Menüleiste leben, ihre Kürzel blieben aktiv). deleteLater,
    // weil dieser Aufbau aus einem Befehl heraus laufen kann, der selbst über eine dieser Aktionen ausgelöst wurde.
    for (QMenu* old : menuBar()->findChildren<QMenu*>(QString(), Qt::FindDirectChildrenOnly)) {
        menuBar()->removeAction(old->menuAction());
        old->deleteLater();
    }
    menuBar()->clear();
    m_commandActions.clear();

    auto commands = m_ctx.commands().all();
    std::stable_sort(commands.begin(), commands.end(),
                     [](const core::CommandDescriptor& a, const core::CommandDescriptor& b) {
                         return a.order != b.order ? a.order < b.order : a.id < b.id;
                     });

    // Oberste Menues: feste Reihenfolge fuer die bekannten, danach die uebrigen alphabetisch.
    QStringList present = {QStringLiteral("Datei"), QStringLiteral("Ansicht")};
    for (const auto& c : commands) {
        const QString top = c.menuPath.section('/', 0, 0);
        if (c.menuPath.contains('/') && !top.isEmpty() && !present.contains(top))
            present << top;
    }
    const QStringList preferred = {QStringLiteral("Datei"), QStringLiteral("Bearbeiten"),
                                   QStringLiteral("Ansicht"), QStringLiteral("Werkzeuge"),
                                   QStringLiteral("Hilfe")};
    QStringList ordered;
    for (const QString& p : preferred)
        if (present.contains(p))
            ordered << p;
    QStringList others;
    for (const QString& p : present)
        if (!preferred.contains(p))
            others << p;
    others.sort();
    ordered << others;
    {   // Reihenfolge der obersten Menues nach Wunsch des Benutzers (die übrigen folgen)
        QStringList custom;
        for (const auto& s : m_ctx.commands().ui().menuOrder) {
            const QString q = QString::fromStdString(s);
            if (ordered.contains(q) && !custom.contains(q))
                custom << q;
        }
        if (!custom.isEmpty()) {
            for (const QString& o : ordered)
                if (!custom.contains(o))
                    custom << o;
            ordered = custom;
        }
    }

    QMap<QString, QMenu*> tops;
    for (const QString& name : ordered) {
        QMenu* m = menuBar()->addMenu(core::uiText(name));
        tops.insert(name, m);
        connect(m, &QMenu::aboutToShow, this, [this] { updateCommandStates(); });
        if (name == QLatin1String("Datei"))
            connect(m, &QMenu::aboutToShow, this, [this, m] { fillRecentProjects(m); });
    }

    QMap<QMenu*, int> lastBlock;      // Zehnerblock von order; Wechsel = Trennlinie
    for (const auto& c : commands) {
        // Der letzte Teil des Pfads ist der Titel des Befehls; er darf selbst einen Schraegstrich enthalten ("Gizmo ein/aus").
        QString leaf;
        QStringList parts;
        if (!c.title.isEmpty() && c.menuPath.endsWith(QLatin1Char('/') + c.title)) {
            leaf = c.title;
            parts = c.menuPath.left(c.menuPath.size() - c.title.size() - 1).split('/', Qt::SkipEmptyParts);
            parts << leaf;
        } else {
            parts = c.menuPath.split('/', Qt::SkipEmptyParts);
            if (!parts.isEmpty())
                leaf = parts.last();
        }
        if (parts.size() < 2)
            continue;                                   // Befehl ohne Menueeintrag
        QMenu* menu = tops.value(parts.first());
        for (int i = 1; i < parts.size() - 1; ++i)
            menu = findOrCreateSubmenu(menu, core::uiText(parts.at(i)));
        const int block = c.order / 10;
        if (lastBlock.contains(menu) && lastBlock.value(menu) != block)
            menu->addSeparator();
        lastBlock[menu] = block;
        QAction* action = menu->addAction(core::uiText(leaf) + (c.id == QLatin1String("help.show") ? QStringLiteral("\tF1") : QString()));
        action->setToolTip(core::uiText(c.tooltip));
        if (c.isChecked)
            action->setCheckable(true);                 // Schalter: Haken zeigt, ob aktiv (siehe updateCommandStates)
        if (!c.shortcut.isEmpty())
            action->setShortcut(QKeySequence(c.shortcut));
        const QString id = c.id;
        connect(action, &QAction::triggered, this, [this, id] {
            m_ctx.commands().execute(id, m_ctx);
            if (m_ribbon) m_ribbon->updateStates();
            updateCommandStates();                      // Haken nachziehen (ein Klick schaltet den Haken von selbst um)
        });
        m_commandActions.append({action, id});
    }

    // Ribbon unter der Menueleiste
    if (!m_ribbon) {
        // Schaltflaechen oberhalb des Ribbons: Auswahl von Scans im Viewer (funktionsuebergreifend, z. B. Registrierung)
        QToolBar* sel = addToolBar(core::uiText(QStringLiteral("Auswahl")));
        sel->setObjectName(QStringLiteral("SelectionToolBar"));
        sel->setMovable(false);
        sel->setFloatable(false);
        auto* group = new QActionGroup(sel);
        group->setExclusionPolicy(QActionGroup::ExclusionPolicy::ExclusiveOptional);
        QAction* pick = sel->addAction(core::uiText(QStringLiteral("Scan picken")));
        pick->setCheckable(true);
        pick->setToolTip(core::uiText(QStringLiteral("Scans durch Anklicken auswählen (Umschalt: hinzufügen, Strg: umschalten)")));
        group->addAction(pick);
        QAction* win = sel->addAction(core::uiText(QStringLiteral("Scans per Fenster")));
        win->setCheckable(true);
        win->setToolTip(core::uiText(QStringLiteral("Mit gedrückter Taste ein Fenster aufziehen; Auswahl je nach Feld "
                                       "rechts: Standpunkt, gesamter Scan oder Teilscan (Umschalt: hinzufügen, Strg: umschalten)")));
        group->addAction(win);
        auto* targetBox = new QComboBox;
        targetBox->addItems({core::uiText(QStringLiteral("Standpunkt (Bubble)")), core::uiText(QStringLiteral("Gesamter Scan")),
                             core::uiText(QStringLiteral("Teilscan"))});
        targetBox->setCurrentIndex(static_cast<int>(m_ctx.selection().target()));
        targetBox->setToolTip(core::uiText(QStringLiteral("Was gewählt wird:\n"
                                             "Standpunkt: über die Kugel (Bubble) des Standpunkts\n"
                                             "Gesamter Scan: beim Fenster muss der ganze Scan im Fenster liegen\n"
                                             "Teilscan: beim Fenster genügt ein Teil des Scans\n"
                                             "Beim Picken unterscheidet die Auswahl nur zwischen Kugel und Scan-Punkt.")));
        sel->addWidget(targetBox);
        connect(targetBox, &QComboBox::currentIndexChanged, this, [this](int i) {
            m_ctx.selection().setTarget(static_cast<core::SelectionManager::Target>(i));
        });
        connect(&m_ctx.selection(), &core::SelectionManager::targetChanged, this, [this, targetBox] {
            QSignalBlocker b(targetBox);
            targetBox->setCurrentIndex(static_cast<int>(m_ctx.selection().target()));
        });
        sel->addSeparator();
        QAction* clr = sel->addAction(core::uiText(QStringLiteral("Auswahl aufheben")));
        clr->setToolTip(core::uiText(QStringLiteral("Alle gewählten Scans abwählen")));
        auto* countLabel = new QLabel(core::uiText(QStringLiteral("  Keine Scans gewählt")));
        sel->addWidget(countLabel);
        auto& selection = m_ctx.selection();
        connect(pick, &QAction::toggled, this, [&selection](bool on) {
            if (on) selection.setMode(core::SelectionManager::Mode::Pick);
            else if (selection.mode() == core::SelectionManager::Mode::Pick) selection.setMode(core::SelectionManager::Mode::None);
        });
        connect(win, &QAction::toggled, this, [&selection](bool on) {
            if (on) selection.setMode(core::SelectionManager::Mode::Window);
            else if (selection.mode() == core::SelectionManager::Mode::Window) selection.setMode(core::SelectionManager::Mode::None);
        });
        connect(clr, &QAction::triggered, this, [&selection] { selection.clear(); });
        connect(&selection, &core::SelectionManager::modeChanged, this, [&selection, pick, win] {
            const auto md = selection.mode();
            QSignalBlocker b1(pick), b2(win);
            pick->setChecked(md == core::SelectionManager::Mode::Pick);
            win->setChecked(md == core::SelectionManager::Mode::Window);
        });
        connect(&selection, &core::SelectionManager::changed, this, [&selection, countLabel, clr] {
            const int n = selection.count();
            countLabel->setText(n == 0 ? core::uiText(QStringLiteral("  Keine Scans gewählt"))
                                       : core::uiText(n == 1 ? QStringLiteral("  %1 Scan gewählt") : QStringLiteral("  %1 Scans gewählt"))
                                             .arg(n));
            clr->setEnabled(n > 0);
        });
        clr->setEnabled(false);
        addToolBarBreak(Qt::TopToolBarArea);   // Ribbon in die Zeile darunter
        m_ribbon = new RibbonBar(m_ctx);
        m_ribbon->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);   // volle Fensterbreite
        QToolBar* bar = addToolBar(QStringLiteral("Ribbon"));
        bar->setObjectName(QStringLiteral("RibbonToolBar"));
        bar->setMovable(false);
        bar->setFloatable(false);
        bar->addWidget(m_ribbon);
    }
    m_ribbon->rebuild();

    if (m_uiBuilt) {                        // erneuter Aufbau nach einer Anpassung: Fensteranordnung nicht anfassen
        updateCommandStates();
        return;
    }
    m_uiBuilt = true;
    if (!m_uiLoadError.isEmpty())
        statusBar()->showMessage(core::uiText(QStringLiteral("Anpassung der Oberfläche: ")) + m_uiLoadError, 10000);
    // Gespeicherte Fensteranordnung (Andocken, Schweben, Groesse des Browsers) wiederherstellen
    applyWindowState(QSettings("PointForge", "PointForge").value("window/state").toByteArray());
    updateWorkspaceUi();
}

void MainWindow::applyWindowState(const QByteArray& state)
{
    if (m_sideBars)
        m_sideBars->beginRestore();
    restoreState(state);
    if (m_sideBars) {
        m_sideBars->endRestore();
        m_sideBars->restorePins();
    }
    // Die Auswahlleiste steht immer in einer eigenen Zeile ueber dem Ribbon (auch wenn ein gespeicherter Zustand
    // aus einer aelteren Version sie neben das Ribbon legt).
    if (auto* selBar = findChild<QToolBar*>(QStringLiteral("SelectionToolBar"))) {
        if (auto* ribbonBar = findChild<QToolBar*>(QStringLiteral("RibbonToolBar"))) {
            removeToolBarBreak(ribbonBar);
            removeToolBar(selBar);
            insertToolBar(ribbonBar, selBar);
            insertToolBarBreak(ribbonBar);
            selBar->show();
        }
    }
}

// Rechtsklick auf Ribbon, Seitenleisten und Titelleisten: Liste der Fenster zum Ein-/Ausblenden, die Arbeitsbereiche und der Dialog
// zum Anpassen der Oberflaeche. (QMainWindow loescht das Menue nach dem Schliessen.)
QMenu* MainWindow::createPopupMenu()
{
    auto* menu = new QMenu(this);
    menu->addSection(core::uiText(QStringLiteral("Fenster")));
    if (m_sideBars)
        for (QDockWidget* d : m_sideBars->docks()) {
            QAction* a = menu->addAction(d->windowTitle());
            a->setCheckable(true);
            a->setChecked(d->isVisible());
            QPointer<QDockWidget> dock(d);
            connect(a, &QAction::triggered, this, [this, dock](bool on) {
                if (dock && m_sideBars)
                    m_sideBars->setDockVisible(dock, on);
            });
        }
    menu->addSeparator();
    QMenu* ws = menu->addMenu(core::uiText(QStringLiteral("Arbeitsbereich")));
    QStringList names{core::CommandRegistry::standardWorkspace()};
    names << m_ctx.commands().workspaceNames();
    for (const QString& n : names) {
        QAction* a = ws->addAction(n == core::CommandRegistry::standardWorkspace() ? core::uiText(QStringLiteral("Standard")) : n);
        a->setCheckable(true);
        a->setChecked(n == m_activeWs);
        connect(a, &QAction::triggered, this, [this, n] {
            const QString e = switchWorkspace(n);
            if (!e.isEmpty())
                statusBar()->showMessage(e, 8000);
        });
    }
    menu->addAction(core::uiText(QStringLiteral("Oberfläche anpassen …")), this, [this] { m_ctx.commands().execute(QStringLiteral("ui.customize"), m_ctx); });
    return menu;
}

// ---- Arbeitsbereiche ------------------------------------------------------------------------------------------

// Fensteranordnung fuer den Arbeitsbereich: Base64 von saveState(), "~", Eintraege der Seitenleisten (";" getrennt).
std::string MainWindow::windowStateBlob() const
{
    QByteArray b = saveState().toBase64();
    if (m_sideBars)
        b += '~' + m_sideBars->pinList().join(QLatin1Char(';')).toUtf8();
    return std::string(b.constData(), static_cast<size_t>(b.size()));
}

void MainWindow::updateWorkspaceUi()
{
    if (!m_wsBox) {
        // Auswahl unten rechts in der Statusleiste, daneben ein Knopf mit den weiteren Befehlen
        auto* label = new QLabel(core::uiText(QStringLiteral("Arbeitsbereich:")));
        m_wsBox = new QComboBox;
        m_wsBox->setToolTip(core::uiText(QStringLiteral("Oberfläche wechseln (Menü, Ribbon, Kürzel). Speichern unter und Löschen: Knopf rechts daneben.")));
        m_wsBox->setMinimumContentsLength(14);
        auto* btn = new QToolButton;
        btn->setText(QStringLiteral("…"));
        btn->setToolTip(core::uiText(QStringLiteral("Arbeitsbereich speichern, löschen, Fensteranordnung übernehmen")));
        btn->setPopupMode(QToolButton::InstantPopup);
        auto* menu = new QMenu(btn);
        menu->addAction(core::uiText(QStringLiteral("Oberfläche anpassen …")), this, [this] { m_ctx.commands().execute(QStringLiteral("ui.customize"), m_ctx); });
        menu->addSeparator();
        menu->addAction(core::uiText(QStringLiteral("Speichern unter …")), this, [this] { m_ctx.commands().execute(QStringLiteral("ui.workspace.save"), m_ctx); });
        menu->addAction(core::uiText(QStringLiteral("Fensteranordnung in diesen Arbeitsbereich übernehmen")), this, [this] {
            if (m_activeWs == core::CommandRegistry::standardWorkspace()) {
                statusBar()->showMessage(core::uiText(QStringLiteral("Der Standard bleibt unverändert. Speichere zuerst unter einem Namen.")), 6000);
                return;
            }
            const QString e = saveWorkspaceAs(m_activeWs, true);
            statusBar()->showMessage(e.isEmpty() ? core::uiText(QStringLiteral("Fensteranordnung übernommen.")) : e, 6000);
        });
        menu->addAction(core::uiText(QStringLiteral("Arbeitsbereich löschen …")), this, [this] { m_ctx.commands().execute(QStringLiteral("ui.workspace.delete"), m_ctx); });
        btn->setMenu(menu);
        statusBar()->addPermanentWidget(label);
        statusBar()->addPermanentWidget(m_wsBox);
        statusBar()->addPermanentWidget(btn);
        connect(m_wsBox, &QComboBox::activated, this, [this](int i) {
            const QString name = m_wsBox->itemData(i).toString();
            if (name.isEmpty() || name == m_activeWs)
                return;
            const QString e = switchWorkspace(name);
            if (!e.isEmpty())
                statusBar()->showMessage(e, 8000);
        });
    }
    const QSignalBlocker block(m_wsBox);
    m_wsBox->clear();
    m_wsBox->addItem(core::uiText(QStringLiteral("Standard")), core::CommandRegistry::standardWorkspace());
    for (const QString& n : m_ctx.commands().workspaceNames())
        m_wsBox->addItem(n, n);
    const int idx = m_wsBox->findData(m_activeWs);
    m_wsBox->setCurrentIndex(idx >= 0 ? idx : 0);
}

QString MainWindow::switchWorkspace(const QString& nameIn)
{
    const QString name = nameIn.trimmed();
    QString err;
    const bool std_ = name.compare(core::CommandRegistry::standardWorkspace(), Qt::CaseInsensitive) == 0;
    if (!m_ctx.commands().loadWorkspace(name, &err))
        return err;
    m_activeWs = std_ ? core::CommandRegistry::standardWorkspace() : name;
    QSettings("PointForge", "PointForge").setValue("ui/workspace", m_activeWs);
    const std::string ws = m_ctx.commands().ui().windowState;
    refreshCommandUi();
    if (!ws.empty()) {
        // Format: Base64 des Fensterzustands, danach (nach "~") die Eintraege der Seitenleisten, getrennt durch ";"
        const QByteArray all(ws.data(), static_cast<qsizetype>(ws.size()));
        const int nl = all.indexOf('~');
        if (nl >= 0 && m_sideBars)
            m_sideBars->applyPinList(QString::fromUtf8(all.mid(nl + 1)).split(QLatin1Char(';'), Qt::SkipEmptyParts));
        applyWindowState(QByteArray::fromBase64(nl >= 0 ? all.left(nl) : all));
    }
    updateWorkspaceUi();
    m_ctx.log(core::uiText(QStringLiteral("Arbeitsbereich „%1“ aktiv.")).arg(m_activeWs));
    return {};
}

QString MainWindow::saveWorkspaceAs(const QString& nameIn, bool overwrite)
{
    const QString name = nameIn.trimmed();
    if (const std::string e = core::UiCustomizationData::checkWorkspaceName(name.toStdString()); !e.empty())
        return QString::fromStdString(e);
    if (!overwrite && m_ctx.commands().workspaceNames().contains(name, Qt::CaseInsensitive))
        return core::uiText(QStringLiteral("Den Arbeitsbereich „%1“ gibt es schon (overwrite=ja überschreibt ihn).")).arg(name);
    m_ctx.commands().ui().windowState = windowStateBlob();
    QString err;
    if (!m_ctx.commands().saveWorkspace(name, &err))
        return err;
    m_activeWs = name;
    QSettings("PointForge", "PointForge").setValue("ui/workspace", m_activeWs);
    updateWorkspaceUi();
    return {};
}

QString MainWindow::deleteWorkspace(const QString& nameIn)
{
    const QString name = nameIn.trimmed();
    QString err;
    if (!m_ctx.commands().deleteWorkspace(name, &err))
        return err;
    if (name.compare(m_activeWs, Qt::CaseInsensitive) == 0)
        return switchWorkspace(core::CommandRegistry::standardWorkspace());
    updateWorkspaceUi();
    return {};
}

// Nach jeder Änderung der Anpassung: im aktiven Arbeitsbereich speichern und Menü und Ribbon neu aufbauen. Wurde am
// Standard etwas geändert, entsteht dafür automatisch ein neuer Arbeitsbereich "Eigenes Layout" (der Standard bleibt unverändert).
QString MainWindow::commitUiEdit()
{
    QString err;
    auto& reg = m_ctx.commands();
    if (m_activeWs == core::CommandRegistry::standardWorkspace() && !reg.ui().empty()) {
        const QStringList have = reg.workspaceNames();
        QString name = core::uiText(QStringLiteral("Eigenes Layout"));
        for (int i = 2; have.contains(name, Qt::CaseInsensitive); ++i)
            name = core::uiText(QStringLiteral("Eigenes Layout")) + QStringLiteral(" %1").arg(i);
        reg.ui().windowState = windowStateBlob();
        if (reg.saveWorkspace(name, &err)) {
            m_activeWs = name;
            QSettings("PointForge", "PointForge").setValue("ui/workspace", m_activeWs);
            m_ctx.log(core::uiText(QStringLiteral("Neuer Arbeitsbereich „%1“ angelegt (der Standard bleibt unverändert). "
                                                  "Umbenennen: ui.workspace.save <Name>.")).arg(name));
        }
    } else if (m_activeWs != core::CommandRegistry::standardWorkspace()) {
        reg.saveWorkspace(m_activeWs, &err);
    }
    refreshCommandUi();
    updateWorkspaceUi();
    return err;
}

// Die bis zu fuenf zuletzt benutzten Projekte stehen unten im Datei-Menue (vor "Beenden"). Gemerkt werden sie vom Projekt-Plugin
// (QSettings "project/recent").
void MainWindow::fillRecentProjects(QMenu* fileMenu)
{
    for (QAction* a : m_recentActions) {
        fileMenu->removeAction(a);
        a->deleteLater();
    }
    m_recentActions.clear();
    const QStringList list = QSettings("PointForge", "PointForge").value("project/recent").toStringList();
    if (list.isEmpty())
        return;
    QAction* quit = nullptr;
    for (const auto& entry : m_commandActions)
        if (entry.second == QLatin1String("app.quit"))
            quit = entry.first;
    auto add = [&](QAction* a) {
        fileMenu->insertAction(quit, a);                  // quit == nullptr: ans Ende
        m_recentActions.append(a);
    };
    int n = 0;
    for (const QString& f : list) {
        if (n >= 5)
            break;
        const QFileInfo fi(f);
        auto* a = new QAction(QStringLiteral("&%1  %2").arg(++n).arg(QDir::toNativeSeparators(f)), fileMenu);
        a->setToolTip(f);
        a->setEnabled(fi.exists());
        connect(a, &QAction::triggered, this, [this, f] {
            if (const core::CommandDescriptor* c = m_ctx.commands().find(QStringLiteral("project.open.recent")))
                if (c->executeArgs) {
                    const QString err = c->executeArgs(m_ctx, {{QStringLiteral("file"), f}});
                    if (!err.isEmpty())
                        statusBar()->showMessage(err, 8000);
                }
            if (m_ribbon) m_ribbon->updateStates();
            updateCommandStates();
        });
        add(a);
    }
    auto* sep2 = new QAction(fileMenu);
    sep2->setSeparator(true);
    add(sep2);
}

void MainWindow::updateCommandStates()
{
    for (const auto& entry : m_commandActions) {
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
