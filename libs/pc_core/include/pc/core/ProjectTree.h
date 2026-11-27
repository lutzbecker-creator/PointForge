#pragma once
#include <pc_core_export.h>
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>
#include <vector>

namespace pc::core {

enum class NodeKind { Folder, Object };
enum class Category { PointCloud, Cad, Bim };

struct TreeNode {
    QString  id;                 // "N0001"; Wurzeln: "root.pointclouds", "root.cad", "root.bim"
    QString  parentId;           // leer bei den Wurzeln
    NodeKind kind = NodeKind::Folder;
    Category category = Category::PointCloud;
    QString  name;
    QString  objectId;           // bei Objekten: ID des Datensatzes (spaeter auch CAD/BIM-Objekte)
    bool isRoot() const { return parentId.isEmpty(); }
    bool operator==(const TreeNode&) const = default;
};

// Ordnerstruktur des Projekts, wie sie der Projektbrowser zeigt. Drei feste Wurzeln
// (Punktwolken, CAD, BIM); darunter Ordner und Objekte. Objekte bleiben in ihrer Kategorie.
// Die Reihenfolge der Geschwister ist die Reihenfolge in nodes().
class PC_CORE_EXPORT ProjectTree : public QObject {
    Q_OBJECT
public:
    explicit ProjectTree(QObject* parent = nullptr);

    static QString rootId(Category c);
    static QString categoryName(Category c);       // Anzeigename der Wurzel

    const std::vector<TreeNode>& nodes() const { return m_nodes; }   // Wurzeln zuerst
    const TreeNode* node(const QString& id) const;
    std::vector<const TreeNode*> children(const QString& parentId) const;
    const TreeNode* findObject(const QString& objectId) const;

    // Alle Aenderungen melden changed(), ausser sie aendern nichts. Rueckgabe leer/false = nicht moeglich.
    QString addFolder(const QString& parentId, const QString& name);
    QString addObject(Category category, const QString& objectId, const QString& name,
                      const QString& parentId = {});            // leer = Wurzel der Kategorie
    bool rename(const QString& id, const QString& name);        // Wurzeln sind nicht umbenennbar
    bool move(const QString& id, const QString& newParentId);   // ans Ende des Zielordners
    bool removeFolder(const QString& id);                       // Inhalt rutscht eine Ebene hoch
    bool removeObject(const QString& objectId);

    // Gleicht die Objekte mit den vorhandenen Datensaetzen ab: fehlende werden unter die Wurzel
    // der Punktwolken gelegt, verwaiste entfernt.
    void reconcilePointClouds(const QStringList& datasetIds,
                              const std::function<QString(const QString&)>& nameFor);

    // Projekt speichern/laden: ohne die festen Wurzeln.
    std::vector<TreeNode> userNodes() const;
    int  counter() const { return m_counter; }
    void restore(std::vector<TreeNode> userNodes, int counter);
    void clear();

signals:
    void changed();

public:
    void setUndoStack(class UndoStack* u) { m_undo = u; }

private:
    class UndoStack* m_undo = nullptr;
    void resetRoots();
    bool isDescendant(const QString& id, const QString& ancestorId) const;
    int indexOf(const QString& id) const;

    std::vector<TreeNode> m_nodes;
    int m_counter = 0;
};

}  // namespace pc::core
