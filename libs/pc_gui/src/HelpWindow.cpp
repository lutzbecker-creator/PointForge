#include <pc/gui/HelpWindow.h>
#include <pc/core/ApplicationContext.h>
#include <pc/core/CommandRegistry.h>
#include <pc/core/Translation.h>
#include <QAction>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSignalBlocker>
#include <QTextCursor>
#include <QTreeWidgetItemIterator>
#include <QLineEdit>
#include <QListWidget>
#include <QSplitter>
#include <QStackedWidget>
#include <QTextBrowser>
#include <QToolBar>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>
#include <algorithm>

namespace pc::gui {

namespace {

constexpr int kIdRole = Qt::UserRole;

QString mdEscape(QString s)
{
    for (const QChar c : {QLatin1Char('\\'), QLatin1Char('`'), QLatin1Char('*'), QLatin1Char('_'), QLatin1Char('<'), QLatin1Char('>')})
        s.replace(c, QStringLiteral("\\") + c);
    return s;
}

}  // namespace

QString HelpWindow::helpDir()
{
    if (!QCoreApplication::instance())
        return {};
    return QCoreApplication::applicationDirPath() + QStringLiteral("/help");
}

HelpWindow::HelpWindow(core::ApplicationContext& ctx, QWidget* parent) : QMainWindow(parent), m_ctx(ctx)
{
    setWindowTitle(core::uiText(QStringLiteral("PointForge Hilfe")));
    resize(1000, 680);

    auto* split = new QSplitter(Qt::Horizontal);
    auto* leftBox = new QWidget;
    auto* ll = new QVBoxLayout(leftBox);
    ll->setContentsMargins(4, 4, 4, 4);
    m_search = new QLineEdit;
    m_search->setPlaceholderText(core::uiText(QStringLiteral("In der Hilfe suchen …")));
    m_search->setClearButtonEnabled(true);
    ll->addWidget(m_search);
    m_left = new QStackedWidget;
    m_toc = new QTreeWidget;
    m_toc->setHeaderHidden(true);
    m_results = new QListWidget;
    m_results->setWordWrap(true);
    m_left->addWidget(m_toc);
    m_left->addWidget(m_results);
    ll->addWidget(m_left, 1);
    split->addWidget(leftBox);

    m_view = new QTextBrowser;
    m_view->setOpenLinks(false);
    m_view->setOpenExternalLinks(false);
    m_view->document()->setDefaultStyleSheet(QStringLiteral(
        "h1 { font-size: 20pt; } h2 { font-size: 14pt; } code { background-color: #eeeeee; } a { color: #1a5fb4; }"));
    split->addWidget(m_view);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setSizes({280, 720});
    setCentralWidget(split);

    QToolBar* tb = addToolBar(core::uiText(QStringLiteral("Hilfe")));
    tb->setMovable(false);
    m_back = tb->addAction(core::uiText(QStringLiteral("◀ Zurück")));
    m_forward = tb->addAction(core::uiText(QStringLiteral("Vor ▶")));
    QAction* home = tb->addAction(core::uiText(QStringLiteral("Startseite")));
    connect(m_back, &QAction::triggered, this, [this] {
        if (m_pos > 0)
            navigate(m_history.at(--m_pos), false);
        updateNavActions();
    });
    connect(m_forward, &QAction::triggered, this, [this] {
        if (m_pos + 1 < m_history.size())
            navigate(m_history.at(++m_pos), false);
        updateNavActions();
    });
    connect(home, &QAction::triggered, this, [this] { navigate(QStringLiteral("start"), true); });

    connect(m_toc, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* it) {
        if (it && m_search->text().trimmed().isEmpty())
            navigate(it->data(0, kIdRole).toString(), true);
    });
    connect(m_results, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* it) {
        if (it)
            navigate(it->data(kIdRole).toString(), true);
    });
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString& t) { runSearch(t); });
    connect(m_view, &QTextBrowser::anchorClicked, this, [this](const QUrl& url) {
        if (url.scheme() == QLatin1String("topic"))
            navigate(url.path().isEmpty() ? url.host() : url.path(), true);      // "topic:id": der Name steht je nach Auswertung im Pfad oder Host
        else if (url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https"))
            QDesktopServices::openUrl(url);
    });

    load();
    fillToc();
    updateNavActions();
}

void HelpWindow::load()
{
    m_index = core::HelpIndex();
    m_loadFailed = false;
    const QString lang = core::savedLanguageCode();
    QDir dir(helpDir() + QLatin1Char('/') + lang);
    if (!dir.exists())
        dir = QDir(helpDir() + QStringLiteral("/de"));          // Fallback: Deutsch
    int n = 0;
    for (const QString& f : dir.entryList({QStringLiteral("*.md")}, QDir::Files, QDir::Name)) {
        QFile file(dir.filePath(f));
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QByteArray bytes = file.readAll();
        m_index.addTopic(QFileInfo(f).completeBaseName().toStdString(), std::string(bytes.constData(), static_cast<size_t>(bytes.size())));
        ++n;
    }
    QFile toc(dir.filePath(QStringLiteral("toc.txt")));
    if (toc.open(QIODevice::ReadOnly)) {
        const QByteArray b = toc.readAll();
        m_index.setToc(std::string(b.constData(), static_cast<size_t>(b.size())));
    }
    if (n == 0) {
        m_loadFailed = true;
        m_index.addTopic("start", "# PointForge Hilfe\n\nDie Hilfetexte wurden nicht gefunden. Sie liegen als Markdown-Dateien im Ordner "
                                  "`help` neben PointForge.exe (Unterordner `de`). Kopiere den Ordner `help` aus den Quellen dorthin.\n");
    }
    // Befehlsübersicht aus der Befehlsliste (immer aktuell)
    m_index.addTopic("befehle", commandsMarkdown().toStdString());
    if (m_index.find("start") == nullptr)
        m_index.addTopic("start", "# PointForge Hilfe\n\nWillkommen. Die Startseite fehlt in den Hilfetexten.\n");
}

QString HelpWindow::commandsMarkdown() const
{
    QString md;
    md += QStringLiteral("# Befehlsübersicht\n\n");
    md += core::uiText(QStringLiteral("Diese Übersicht wird beim Öffnen der Hilfe aus den vorhandenen Befehlen erzeugt. "
                                      "Jeder Befehl lässt sich auch in der Befehlszeile (Strg+K) eingeben; "
                                      "„help <Befehl>“ zeigt dort die Einzelheiten.\n\n"));
    auto cmds = m_ctx.commands().all();
    std::stable_sort(cmds.begin(), cmds.end(), [](const core::CommandDescriptor& a, const core::CommandDescriptor& b) {
        const QString ta = a.menuPath.section('/', 0, 0), tb = b.menuPath.section('/', 0, 0);
        if (ta != tb)
            return ta < tb;
        return a.order != b.order ? a.order < b.order : a.id < b.id;
    });
    QString group = QStringLiteral("\x01");
    for (const auto& c : cmds) {
        QString g = c.menuPath.contains('/') ? c.menuPath.section('/', 0, 0) : QStringLiteral("Ohne Menüeintrag");
        if (g != group) {
            group = g;
            md += QStringLiteral("\n## %1\n\n").arg(mdEscape(core::uiText(g)));
        }
        const QString title = core::uiText(c.title.isEmpty() ? c.id : c.title);
        md += QStringLiteral("- **%1**").arg(mdEscape(title));
        const QString tip = core::uiText(c.tooltip);
        if (!tip.isEmpty())
            md += QStringLiteral(" – ") + mdEscape(tip);
        md += QStringLiteral("  \n  Befehl: `%1`").arg(core::CommandRegistry::usage(c));
        if (!c.aliases.isEmpty())
            md += QStringLiteral(" · Kurzname: `%1`").arg(c.aliases.join(QStringLiteral("`, `")));
        if (!c.menuPath.isEmpty() && c.menuPath.contains('/'))
            md += QStringLiteral(" · Menü: %1").arg(mdEscape(c.menuPath));
        if (!c.shortcut.isEmpty())
            md += QStringLiteral(" · Kürzel: %1").arg(mdEscape(c.shortcut));
        md += QLatin1Char('\n');
    }
    return md;
}

void HelpWindow::fillTocChildren(const std::string& parent, QTreeWidgetItem* parentItem)
{
    for (const std::string& id : m_index.children(parent)) {
        const core::HelpTopic* t = m_index.find(id);
        if (!t)
            continue;
        auto* it = parentItem ? new QTreeWidgetItem(parentItem) : new QTreeWidgetItem(m_toc);
        it->setText(0, QString::fromStdString(t->title));
        it->setData(0, kIdRole, QString::fromStdString(id));
        fillTocChildren(id, it);
    }
}

void HelpWindow::fillToc()
{
    m_toc->clear();
    fillTocChildren({}, nullptr);
    m_toc->expandToDepth(0);
}

void HelpWindow::selectInToc(const QString& id)
{
    QTreeWidgetItemIterator it(m_toc);
    while (*it) {
        if ((*it)->data(0, kIdRole).toString() == id) {
            const QSignalBlocker block(m_toc);
            for (QTreeWidgetItem* p = (*it)->parent(); p; p = p->parent())
                p->setExpanded(true);
            m_toc->setCurrentItem(*it);
            return;
        }
        ++it;
    }
}

void HelpWindow::showTopic(const QString& id)
{
    if (!m_search->text().isEmpty()) {
        const QSignalBlocker block(m_search);
        m_search->clear();
        m_left->setCurrentWidget(m_toc);
    }
    navigate(id, true);
}

void HelpWindow::navigate(const QString& id, bool addToHistory)
{
    QString topic = id;
    QString note;
    if (!m_index.find(topic.toStdString())) {
        note = core::uiText(QStringLiteral("Das Hilfethema „%1“ gibt es nicht. Hier ist die Startseite.\n\n")).arg(id);
        topic = QStringLiteral("start");
    }
    const core::HelpTopic* t = m_index.find(topic.toStdString());
    if (!t)
        return;
    if (addToHistory && topic != m_current) {
        m_history = m_history.mid(0, m_pos + 1);
        m_history << topic;
        m_pos = static_cast<int>(m_history.size()) - 1;
    }
    m_current = topic;
    const QString text = QString::fromUtf8(t->text.data(), static_cast<int>(t->text.size()));
    m_view->setMarkdown(note.isEmpty() ? text : QStringLiteral("> ") + note.trimmed() + QStringLiteral("\n\n") + text);
    m_view->moveCursor(QTextCursor::Start);
    setWindowTitle(QStringLiteral("PointForge Hilfe – ") + QString::fromStdString(t->title));
    if (m_search->text().trimmed().isEmpty())
        selectInToc(topic);
    updateNavActions();
}

void HelpWindow::runSearch(const QString& text)
{
    if (text.trimmed().isEmpty()) {
        m_left->setCurrentWidget(m_toc);
        return;
    }
    m_left->setCurrentWidget(m_results);
    const QSignalBlocker block(m_results);
    m_results->clear();
    const auto hits = m_index.search(text.toStdString());
    for (const auto& h : hits) {
        const core::HelpTopic* t = m_index.find(h.id);
        auto* item = new QListWidgetItem(QString::fromStdString(t ? t->title : h.id) + QLatin1Char('\n')
                                         + QString::fromStdString(h.snippet));
        item->setData(kIdRole, QString::fromStdString(h.id));
        m_results->addItem(item);
    }
    if (hits.empty()) {
        auto* item = new QListWidgetItem(core::uiText(QStringLiteral("Nichts gefunden.")));
        item->setFlags(Qt::NoItemFlags);
        m_results->addItem(item);
    }
}

void HelpWindow::updateNavActions()
{
    if (m_back)
        m_back->setEnabled(m_pos > 0);
    if (m_forward)
        m_forward->setEnabled(m_pos + 1 < m_history.size());
}

}  // namespace pc::gui
