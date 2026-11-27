#pragma once
#include <pc_gui_export.h>
#include <QDockWidget>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <pc/core/SectionManager.h>
#include <vector>

class QMenu;
class QPoint;
class QTreeWidget;
class QTreeWidgetItem;

namespace pc::core { class ApplicationContext; struct DetectedTarget; }

namespace pc::gui {

// Projektbrowser als andockbares und frei schwebendes Fenster. Zeigt den Projektbaum
// (Punktwolken, CAD, BIM) mit Ordnern und Objekten. Ordner lassen sich per Kontextmenue anlegen,
// umbenennen und loeschen, Ordner und Objekte per Drag & Drop oder F2 verschieben bzw. umbenennen.
class PC_GUI_EXPORT ProjectBrowser : public QDockWidget {
    Q_OBJECT
public:
    // baseIds leer = ganzer Baum (das Hauptfenster "Projektbrowser"), sonst nur die Teilbaeume ab diesen Knoten (Ordner, Wurzeln oder Sammelpunkte, mehrere moeglich).
    explicit ProjectBrowser(core::ApplicationContext& ctx, QWidget* parent = nullptr, const QString& title = QStringLiteral("Projektbrowser"),
                            const QStringList& baseIds = QStringList(), const QString& objectName = QStringLiteral("ProjectBrowserDock"));

    // (Anzeigename, Kennung) der moeglichen Basisknoten; erster Eintrag "(alles)" mit leerer Kennung.
    static QList<QPair<QString, QString>> baseNodeChoices(const core::ApplicationContext& ctx);
    const QStringList& baseIds() const { return m_baseIds; }
    void setWindowConfig(const QString& title, const QStringList& baseIds);       // Name und Basisknoten aendern, Baum neu aufbauen

signals:
    // Gewaehlte Objekte fuer das Eigenschaftenfenster: gleich lange Listen mit Objektart (scan, folder, view, viewgroup, viewall,
    // section, cs, cadline, reggroup, other) und Kennung.
    void selectedObjectsChanged(const QStringList& types, const QStringList& ids);

protected:
    void showEvent(QShowEvent* e) override;

private:
    void emitSelectedObjects();                         // Auswahl im Baum als Objektliste melden
    void scheduleRebuild();
    void rebuild();
    void addRegistrationItems(QTreeWidgetItem* scanItem, const QString& scanId);
    void editScanTransform(const QString& scanId);
    void editGroupTransform(const QString& groupId);
    void editTargetNumber(const QString& targetId);
    void openReport(const QString& reportId);
    void saveReportAs(const QString& reportId);
    void renameReport(const QString& reportId);
    void addSectionsRoot();
    void addCoordinateRoot();
    void addCadRoot();                                  // Sammelpunkt "CAD": Polylinien aus den Schnittfenstern, je Layer (LINIE)
    void addTrashRoot();                                // Sammelpunkt "Papierkorb": gelöschte Punkte je Scan, wiederherstellen oder endgültig löschen
    void addClassRoot();                                // Sammelpunkt "Klassen" mit Farbfeld und Haken je Klasse
    void editClassColor(int classId);
    void editScanColor(const QString& datasetId);
    void editCoordinateSystem(const QString& id);       // id leer = neues System
    void renameSection(const QString& sectionId);
    QTreeWidgetItem* addTargetItem(QTreeWidgetItem* parent, const core::DetectedTarget& t, bool asView = false);
    QStringList targetIdsOfPoint(QTreeWidgetItem* point) const;
    QStringList selectedTargetIds() const;
    void onPanoVariantChanged(QTreeWidgetItem* item);
    void deleteSelectedTargets();
    void addScanTargetItems(QTreeWidgetItem* scanItem, const QString& scanId);
    void onTargetItemChanged(QTreeWidgetItem* item);
    void addRegistrationRoot();            // Sammelpunkt "Registrierung": Referenzscan, Gruppen, Ziele
    void addChildren(QTreeWidgetItem* parentItem, const QString& parentId);
    qint64 pointsOf(const QString& nodeId) const;
    // Datensaetze unter einem Knoten (bei Objekten der eigene).
    QStringList datasetsUnder(const QString& nodeId) const;
    // Haken einer Zeile: Objekt (Spalte 2) und Standpunkt (Spalte 3); Ordner zeigen den Mischzustand ihrer Inhalte.
    void setCheckStates(QTreeWidgetItem* item, const QString& nodeId, bool isObject);
    void showContextMenu(const QPoint& pos);
    void addFixActions(QMenu& menu, QTreeWidgetItem* item);
    void newFolder(const QString& parentId);
    void groupSelected();
    QString currentFolderId() const;
    void onItemChanged(QTreeWidgetItem* item);
    // Klick auf "Gesamt" oder eine gespeicherte Ansicht unter "View".
    void activateViewItem(QTreeWidgetItem* item);
    // Haekchen bei einer Teilansicht oder Gruppe unter "View".
    void onViewItemChanged(QTreeWidgetItem* item);
    // Auswahl von Scans (SelectionManager) <-> markierte Objekte im Baum.
    void applySelectionToTree();
    void applySelectionImpl(bool scroll);              // scroll: zum ersten gewaehlten Scan blaettern
    void applyTreeToSelection();
    QString askGroupName(const QString& title, const QString& initial);

    core::ApplicationContext& m_ctx;
    QTreeWidget* m_view = nullptr;
    bool m_rebuilding = false;
    bool m_rebuildPending = false;
    bool m_dirty = false;                           // Aenderung kam, waehrend das Fenster verborgen war: beim Zeigen nachholen
    std::vector<pc::core::Section> m_secSig;        // Schnitte beim letzten Aenderungssignal (ohne Sichtbarkeit)
    bool m_haveSecSig = false;
    bool m_built = false;
    bool m_objectsPending = false;
    bool m_syncing = false;       // Abgleich Auswahl <-> Baum laeuft (verhindert Rueckkopplung)
    QStringList m_baseIds;        // Basisknoten dieses Fensters (leer = alles)
    QString m_pendingExpand;      // Ordner, der nach dem naechsten Neuaufbau aufgeklappt wird
    int  m_checkColumn = -1;      // Spalte der gerade gemeldeten Aenderung (itemChanged)
};

}  // namespace pc::gui
