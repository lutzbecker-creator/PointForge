#include <pc/core/ProjectTree.h>
#include <pc/core/UndoStack.h>
#include <algorithm>

namespace pc::core {

ProjectTree::ProjectTree(QObject* parent) : QObject(parent)
{
    resetRoots();
}

QString ProjectTree::rootId(Category c)
{
    switch (c) {
    case Category::Cad: return QStringLiteral("root.cad");
    case Category::Bim: return QStringLiteral("root.bim");
    default:            return QStringLiteral("root.pointclouds");
    }
}

QString ProjectTree::categoryName(Category c)
{
    switch (c) {
    case Category::Cad: return QStringLiteral("CAD (Objekte)");
    case Category::Bim: return QStringLiteral("BIM (Objekte)");
    default:            return QStringLiteral("Punktwolken");
    }
}

void ProjectTree::resetRoots()
{
    m_nodes.clear();
    for (Category c : {Category::PointCloud, Category::Cad, Category::Bim}) {
        TreeNode n;
        n.id = rootId(c);
        n.kind = NodeKind::Folder;
        n.category = c;
        n.name = categoryName(c);
        m_nodes.push_back(std::move(n));
    }
}

int ProjectTree::indexOf(const QString& id) const
{
    for (size_t i = 0; i < m_nodes.size(); ++i)
        if (m_nodes[i].id == id)
            return static_cast<int>(i);
    return -1;
}

const TreeNode* ProjectTree::node(const QString& id) const
{
    const int i = indexOf(id);
    return i < 0 ? nullptr : &m_nodes[static_cast<size_t>(i)];
}

std::vector<const TreeNode*> ProjectTree::children(const QString& parentId) const
{
    std::vector<const TreeNode*> result;
    for (const TreeNode& n : m_nodes)
        if (!n.parentId.isEmpty() && n.parentId == parentId)
            result.push_back(&n);
    return result;
}

const TreeNode* ProjectTree::findObject(const QString& objectId) const
{
    for (const TreeNode& n : m_nodes)
        if (n.kind == NodeKind::Object && n.objectId == objectId)
            return &n;
    return nullptr;
}

bool ProjectTree::isDescendant(const QString& id, const QString& ancestorId) const
{
    // Ist id gleich ancestorId oder liegt sie darunter?
    QString cur = id;
    for (size_t guard = 0; guard <= m_nodes.size() && !cur.isEmpty(); ++guard) {
        if (cur == ancestorId)
            return true;
        const TreeNode* n = node(cur);
        cur = n ? n->parentId : QString();
    }
    return false;
}

QString ProjectTree::addFolder(const QString& parentId, const QString& name)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("tree"), QStringLiteral("Ordner anlegen"));
    const QString trimmed = name.trimmed();
    const TreeNode* parent = node(parentId);
    if (trimmed.isEmpty() || !parent || parent->kind != NodeKind::Folder)
        return {};
    TreeNode n;
    n.id = QStringLiteral("N%1").arg(++m_counter, 4, 10, QChar('0'));
    n.parentId = parentId;
    n.kind = NodeKind::Folder;
    n.category = parent->category;
    n.name = trimmed;
    const QString id = n.id;
    m_nodes.push_back(std::move(n));
    emit changed();
    return id;
}

QString ProjectTree::addObject(Category category, const QString& objectId, const QString& name,
                               const QString& parentId)
{
    if (objectId.isEmpty() || findObject(objectId))
        return {};
    const QString target = parentId.isEmpty() ? rootId(category) : parentId;
    const TreeNode* parent = node(target);
    if (!parent || parent->kind != NodeKind::Folder || parent->category != category)
        return {};
    TreeNode n;
    n.id = QStringLiteral("N%1").arg(++m_counter, 4, 10, QChar('0'));
    n.parentId = target;
    n.kind = NodeKind::Object;
    n.category = category;
    n.name = name.trimmed().isEmpty() ? objectId : name.trimmed();
    n.objectId = objectId;
    const QString id = n.id;
    m_nodes.push_back(std::move(n));
    emit changed();
    return id;
}

bool ProjectTree::rename(const QString& id, const QString& name)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("tree"), QStringLiteral("Umbenennen"));
    const int i = indexOf(id);
    const QString trimmed = name.trimmed();
    if (i < 0 || trimmed.isEmpty() || m_nodes[static_cast<size_t>(i)].isRoot())
        return false;
    if (m_nodes[static_cast<size_t>(i)].name == trimmed)
        return true;
    m_nodes[static_cast<size_t>(i)].name = trimmed;
    emit changed();
    return true;
}

bool ProjectTree::move(const QString& id, const QString& newParentId)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("tree"), QStringLiteral("Verschieben"), QStringLiteral("tree.move"));
    const int i = indexOf(id);
    const TreeNode* parent = node(newParentId);
    if (i < 0 || !parent || parent->kind != NodeKind::Folder)
        return false;
    const TreeNode current = m_nodes[static_cast<size_t>(i)];
    if (current.isRoot() || current.category != parent->category)
        return false;
    if (isDescendant(newParentId, id))          // nicht in sich selbst oder einen Unterordner
        return false;
    // Ans Ende des Zielordners: Knoten entfernen und hinten anfuegen (Geschwisterreihenfolge = Reihenfolge im Vektor).
    TreeNode moved = current;
    moved.parentId = newParentId;
    m_nodes.erase(m_nodes.begin() + i);
    m_nodes.push_back(std::move(moved));
    emit changed();
    return true;
}

bool ProjectTree::removeFolder(const QString& id)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("tree"), QStringLiteral("Ordner auflösen"));
    const int i = indexOf(id);
    if (i < 0)
        return false;
    const TreeNode folder = m_nodes[static_cast<size_t>(i)];
    if (folder.isRoot() || folder.kind != NodeKind::Folder)
        return false;
    for (TreeNode& n : m_nodes)
        if (n.parentId == id)
            n.parentId = folder.parentId;
    m_nodes.erase(m_nodes.begin() + indexOf(id));
    emit changed();
    return true;
}

bool ProjectTree::removeObject(const QString& objectId)
{
    for (size_t i = 0; i < m_nodes.size(); ++i)
        if (m_nodes[i].kind == NodeKind::Object && m_nodes[i].objectId == objectId) {
            m_nodes.erase(m_nodes.begin() + static_cast<std::ptrdiff_t>(i));
            emit changed();
            return true;
        }
    return false;
}

void ProjectTree::reconcilePointClouds(const QStringList& datasetIds,
                                       const std::function<QString(const QString&)>& nameFor)
{
    bool modified = false;
    // verwaiste Punktwolken-Objekte entfernen
    for (size_t i = 0; i < m_nodes.size();) {
        const TreeNode& n = m_nodes[i];
        if (n.kind == NodeKind::Object && n.category == Category::PointCloud && !datasetIds.contains(n.objectId)) {
            m_nodes.erase(m_nodes.begin() + static_cast<std::ptrdiff_t>(i));
            modified = true;
        } else {
            ++i;
        }
    }
    // fehlende ergaenzen
    for (const QString& id : datasetIds) {
        if (findObject(id))
            continue;
        TreeNode n;
        n.id = QStringLiteral("N%1").arg(++m_counter, 4, 10, QChar('0'));
        n.parentId = rootId(Category::PointCloud);
        n.kind = NodeKind::Object;
        n.category = Category::PointCloud;
        n.objectId = id;
        n.name = nameFor ? nameFor(id) : id;
        if (n.name.isEmpty())
            n.name = id;
        m_nodes.push_back(std::move(n));
        modified = true;
    }
    if (modified)
        emit changed();
}

std::vector<TreeNode> ProjectTree::userNodes() const
{
    std::vector<TreeNode> result;
    for (const TreeNode& n : m_nodes)
        if (!n.isRoot())
            result.push_back(n);
    return result;
}

void ProjectTree::restore(std::vector<TreeNode> userNodes, int counter)
{
    resetRoots();
    // Nur gueltige Knoten uebernehmen: Eltern muessen vorher oder spaeter existieren, Kategorie muss passen.
    std::vector<TreeNode> pending = std::move(userNodes);
    bool progress = true;
    while (!pending.empty() && progress) {
        progress = false;
        for (size_t i = 0; i < pending.size();) {
            const TreeNode* parent = node(pending[i].parentId);
            if (parent && parent->kind == NodeKind::Folder && parent->category == pending[i].category) {
                m_nodes.push_back(std::move(pending[i]));
                pending.erase(pending.begin() + static_cast<std::ptrdiff_t>(i));
                progress = true;
            } else {
                ++i;
            }
        }
    }
    m_counter = counter;
    emit changed();
}

void ProjectTree::clear()
{
    resetRoots();
    m_counter = 0;
    emit changed();
}

}  // namespace pc::core
