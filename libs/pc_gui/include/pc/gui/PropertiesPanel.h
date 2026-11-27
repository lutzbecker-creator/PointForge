#pragma once
#include <pc_gui_export.h>
#include <QDockWidget>
#include <QString>
#include <QStringList>
#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <vector>

class QLabel;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;

namespace pc::core { class ApplicationContext; }

namespace pc::gui {

// Eigenschaften des gewaehlten Objekts als andockbares Fenster (wie die Eigenschaftenpalette in AutoCAD): Kategorien mit
// Zeilen "Eigenschaft | Wert"; Werte sind je nach Objekt nur zu lesen oder direkt aenderbar. Die Auswahl kommt vom Projektbrowser
// (setObjects). Je Objektart baut eine eigene Seite die Zeilen auf (Scan, Ausschnitt, Schnitt, Koordinatensystem, CAD-Linie, ...);
// neue Arten brauchen nur eine weitere Seitenfunktion.
class PC_GUI_EXPORT PropertiesPanel : public QDockWidget {
    Q_OBJECT
public:
    explicit PropertiesPanel(core::ApplicationContext& ctx, QWidget* parent = nullptr);
    ~PropertiesPanel() override;

public slots:
    // types/ids: gleich lange Listen (Objektart und Kennung je gewaehltem Objekt), leer = keine Auswahl.
    // Arten: scan, folder, view, viewgroup, viewall, section, cs, cadline, reggroup, other.
    void setObjects(const QStringList& types, const QStringList& ids);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    struct Prop {
        enum Kind { Info, Text, Number, Check, Choice } kind = Info;
        QString category;
        QString label;
        QString tip;
        QString text;                       // Info, Text
        double value = 0, min = -1e12, max = 1e12;
        int decimals = 3;
        QString suffix;
        bool checked = false;
        QStringList choices;
        int index = 0;
        bool isCount = false;               // Zeile "Punkte im Ausschnitt" (wird im Hintergrund gezaehlt)
        std::function<bool(const QString&)> setText;
        std::function<bool(double)> setNumber;
        std::function<bool(bool)> setCheck;
        std::function<bool(int)> setChoice;
    };
    struct CountRequest {
        QString key;
        std::array<double, 6> box{};
        double yaw = 0.0;
    };
    struct Page {
        QString typeName;                   // z. B. "Scan"
        QString name;                       // Name des Objekts
        std::vector<Prop> props;
        bool hasCount = false;
        CountRequest count;
        qint64 totalPoints = 0;             // fuer den Anteil in der Zeile "Punkte im Ausschnitt"
    };

    void scheduleRefresh();
    void refresh();
    Page pageFor(const QString& type, const QString& id) const;
    Page scanPage(const QString& datasetId) const;
    Page folderPage(const QString& nodeId) const;
    Page viewPage(const QString& id) const;
    Page viewGroupPage(const QString& id) const;
    Page viewAllPage() const;
    Page sectionPage(const QString& id) const;
    Page coordinateSystemPage(const QString& id) const;
    Page cadLinePage(const QString& id) const;
    Page registrationGroupPage(const QString& id) const;
    Page multiPage(const QStringList& types, const QStringList& ids) const;
    void build(const Page& page);
    QWidget* editorFor(const Prop& p);
    void startCount(const CountRequest& req);
    // Eine Aenderung ausfuehren: danach wird die Seite neu gelesen (auch bei Ablehnung, dann steht wieder der alte Wert da).
    void commit(const std::function<bool()>& fn);
    void say(const QString& text) const;

    core::ApplicationContext& m_ctx;
    QLabel* m_title = nullptr;
    QTreeWidget* m_tree = nullptr;
    QTimer* m_timer = nullptr;
    QStringList m_types, m_ids;
    QTreeWidgetItem* m_countItem = nullptr;
    QString m_countKey;
    CountRequest m_pendingCount;            // wartet auf Doppelklick (Zaehlen nur auf Wunsch, sonst bremst es die Ansicht)
    bool m_hasPending = false;
    QString m_countRunning;                 // Schluessel der gerade laufenden Zaehlung
    qint64 m_countTotal = 0;
    std::map<QString, qint64> m_countCache;
    std::shared_ptr<std::atomic<bool>> m_countCancel;
    quint64 m_countToken = 0;
    bool m_committing = false;
    bool m_dirty = false;                   // waehrend das Fenster verborgen ist, wird nichts berechnet
};

}  // namespace pc::gui
