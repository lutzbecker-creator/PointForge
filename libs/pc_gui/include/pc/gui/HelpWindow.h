#pragma once
#include <pc_gui_export.h>
#include <pc/core/HelpIndex.h>
#include <QMainWindow>
#include <QString>
#include <QStringList>

class QLineEdit;
class QListWidget;
class QStackedWidget;
class QTextBrowser;
class QTreeWidget;
class QTreeWidgetItem;
class QAction;

namespace pc::core { class ApplicationContext; }

namespace pc::gui {

// Hilfefenster: Inhaltsverzeichnis und Suche links, Thema rechts (Markdown). Die Themen liegen als .md-Dateien im Ordner
// help/<sprache>/ neben der EXE (Gliederung: toc.txt), das Thema "befehle" wird aus der CommandRegistry erzeugt.
class PC_GUI_EXPORT HelpWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit HelpWindow(core::ApplicationContext& ctx, QWidget* parent = nullptr);

    void showTopic(const QString& id);            // unbekannte ID: Startseite mit Hinweis
    static QString helpDir();                     // <EXE-Ordner>/help

private:
    void load();
    QString commandsMarkdown() const;
    void fillToc();
    void fillTocChildren(const std::string& parent, QTreeWidgetItem* parentItem);
    void navigate(const QString& id, bool addToHistory);
    void runSearch(const QString& text);
    void updateNavActions();
    void selectInToc(const QString& id);

    core::ApplicationContext& m_ctx;
    core::HelpIndex m_index;
    QLineEdit*      m_search = nullptr;
    QStackedWidget* m_left = nullptr;
    QTreeWidget*    m_toc = nullptr;
    QListWidget*    m_results = nullptr;
    QTextBrowser*   m_view = nullptr;
    QAction*        m_back = nullptr;
    QAction*        m_forward = nullptr;
    QStringList     m_history;
    int             m_pos = -1;
    QString         m_current;
    bool            m_loadFailed = false;
};

}  // namespace pc::gui
