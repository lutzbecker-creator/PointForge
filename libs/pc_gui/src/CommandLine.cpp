#include <pc/gui/CommandLine.h>
#include <pc/core/ApplicationContext.h>
#include <QAbstractItemView>
#include <QCompleter>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSettings>
#include <QStringListModel>
#include <QVBoxLayout>
#include <functional>

namespace pc::gui {

namespace {

// Eingabefeld mit Pfeiltasten fuer den Verlauf und Esc zum Leeren.
class InputEdit : public QLineEdit {
public:
    std::function<void(int)> onHistory;
    using QLineEdit::QLineEdit;
protected:
    void keyPressEvent(QKeyEvent* e) override
    {
        if (e->key() == Qt::Key_Up && onHistory) { onHistory(-1); return; }
        if (e->key() == Qt::Key_Down && onHistory) { onHistory(+1); return; }
        if (e->key() == Qt::Key_Escape) { clear(); return; }
        QLineEdit::keyPressEvent(e);
    }
};

}  // namespace

CommandLine::CommandLine(core::ApplicationContext& ctx, QWidget* parent)
    : QDockWidget(QStringLiteral("Befehlszeile"), parent), m_ctx(ctx)
{
    setObjectName(QStringLiteral("CommandLineDock"));
    setProperty("helpTopic", QStringLiteral("befehlszeile"));      // F1
    setAllowedAreas(Qt::BottomDockWidgetArea | Qt::TopDockWidgetArea);
    setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);

    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(1000);
    m_log->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_log->setMinimumHeight(48);
    m_log->setMaximumHeight(130);
    m_log->setPlaceholderText(QStringLiteral("Befehle eintippen, z. B. „help“. Meldungen erscheinen hier."));

    auto* edit = new InputEdit;
    m_edit = edit;
    m_edit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_edit->setPlaceholderText(QStringLiteral("Befehl und Parameter, z. B. transform scan=D0001 tx=1.5 kappa=0.2  (Strg+K)"));
    edit->onHistory = [this](int d) { historyStep(d); };

    m_model = new QStringListModel(this);
    m_completer = new QCompleter(m_model, this);
    m_completer->setCaseSensitivity(Qt::CaseInsensitive);
    m_completer->setFilterMode(Qt::MatchContains);
    m_completer->setCompletionMode(QCompleter::PopupCompletion);
    m_completer->setWidget(m_edit);
    connect(m_completer, QOverload<const QString&>::of(&QCompleter::activated), this, [this](const QString& s) {
        m_edit->setText(s + QLatin1Char(' '));
    });
    // Nur das erste Wort wird vervollstaendigt.
    connect(m_edit, &QLineEdit::textEdited, this, [this](const QString& t) {
        if (t.isEmpty() || t.contains(QLatin1Char(' '))) {
            m_completer->popup()->hide();
            return;
        }
        m_completer->setCompletionPrefix(t);
        if (m_completer->completionCount() > 0)
            m_completer->complete();
        else
            m_completer->popup()->hide();
    });
    connect(m_edit, &QLineEdit::returnPressed, this, &CommandLine::submit);

    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel(QStringLiteral("Befehl:")));
    row->addWidget(m_edit, 1);

    auto* box = new QWidget;
    auto* lay = new QVBoxLayout(box);
    lay->setContentsMargins(4, 2, 4, 4);
    lay->setSpacing(3);
    lay->addWidget(m_log);
    lay->addLayout(row);
    setWidget(box);

    QSettings s("PointForge", "PointForge");
    m_history = s.value("commandline/history").toStringList();
    m_historyPos = static_cast<int>(m_history.size());
}

void CommandLine::updateCompletions()
{
    m_model->setStringList(m_ctx.commands().completions());
}

void CommandLine::focusInput()
{
    show();
    raise();
    m_edit->setFocus();
    m_edit->selectAll();
}

void CommandLine::appendLog(const QString& text, bool error)
{
    if (!error) {
        m_log->appendPlainText(text);
        return;
    }
    m_log->appendHtml(QStringLiteral("<span style=\"color:#c0392b\">%1</span>").arg(text.toHtmlEscaped()));
}

void CommandLine::historyStep(int delta)
{
    if (m_history.isEmpty())
        return;
    if (m_historyPos == static_cast<int>(m_history.size()))
        m_pending = m_edit->text();
    m_historyPos = qBound(0, m_historyPos + delta, static_cast<int>(m_history.size()));
    m_edit->setText(m_historyPos == static_cast<int>(m_history.size()) ? m_pending : m_history[m_historyPos]);
}

void CommandLine::submit()
{
    QString line = m_edit->text().trimmed();
    if (line.isEmpty()) {
        if (m_history.isEmpty())
            return;
        line = m_history.last();                  // Enter wiederholt den letzten Befehl
    }
    m_edit->clear();
    m_completer->popup()->hide();
    appendLog(QStringLiteral("> ") + line);
    if (m_history.isEmpty() || m_history.last() != line) {
        m_history << line;
        while (m_history.size() > 200)
            m_history.removeFirst();
        QSettings s("PointForge", "PointForge");
        s.setValue("commandline/history", m_history);
    }
    m_historyPos = static_cast<int>(m_history.size());
    m_pending.clear();

    const core::CommandResult r = m_ctx.commands().run(line, m_ctx);
    if (!r.ok)
        appendLog(r.message, /*error=*/true);
    emit commandExecuted();
}

}  // namespace pc::gui
