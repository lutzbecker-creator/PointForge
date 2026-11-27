#pragma once
#include <pc_gui_export.h>
#include <QDockWidget>
#include <QStringList>

class QCompleter;
class QLineEdit;
class QPlainTextEdit;
class QStringListModel;

namespace pc::core { class ApplicationContext; }

namespace pc::gui {

// Befehlszeile (wie in AutoCAD): Befehl mit Parametern eintippen, Enter fuehrt aus. Vervollstaendigung fuer das erste Wort,
// Verlauf mit Pfeil hoch/runter, leere Eingabe wiederholt den letzten Befehl. Meldungen der Befehle (ApplicationContext::log)
// erscheinen im Protokoll darueber. Eingaben koennen als Makro aufgezeichnet werden (Befehl macro.record).
class PC_GUI_EXPORT CommandLine : public QDockWidget {
    Q_OBJECT
public:
    explicit CommandLine(core::ApplicationContext& ctx, QWidget* parent = nullptr);

    void updateCompletions();          // nach dem Laden der Plugins aufrufen
    void focusInput();
    void appendLog(const QString& text, bool error = false);

signals:
    void commandExecuted();            // nach jeder Eingabe (Ribbon: Zustand der Schaltflaechen auffrischen)

private:
    void submit();
    void historyStep(int delta);

    core::ApplicationContext& m_ctx;
    QPlainTextEdit* m_log = nullptr;
    QLineEdit* m_edit = nullptr;
    QCompleter* m_completer = nullptr;
    QStringListModel* m_model = nullptr;
    QStringList m_history;
    int m_historyPos = 0;              // == m_history.size(): neue Eingabe
    QString m_pending;                 // angefangene Eingabe, waehrend im Verlauf geblaettert wird
};

}  // namespace pc::gui
