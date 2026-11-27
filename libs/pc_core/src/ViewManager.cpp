#include <pc/core/ViewManager.h>
#include <pc/core/UndoStack.h>
#include <algorithm>
#include <cmath>

namespace pc::core {

bool ViewManager::isValid(const Box& b)
{
    for (double v : b)
        if (!std::isfinite(v))
            return false;
    return b[1] > b[0] && b[3] > b[2] && b[5] > b[4];
}

int ViewManager::indexOf(const QString& id) const
{
    for (size_t i = 0; i < m_views.size(); ++i)
        if (m_views[i].id == id)
            return static_cast<int>(i);
    return -1;
}

int ViewManager::groupIndex(const QString& id) const
{
    for (size_t i = 0; i < m_groups.size(); ++i)
        if (m_groups[i].id == id)
            return static_cast<int>(i);
    return -1;
}

const SavedView* ViewManager::view(const QString& id) const
{
    const int i = indexOf(id);
    return i < 0 ? nullptr : &m_views[static_cast<size_t>(i)];
}

const ViewGroup* ViewManager::group(const QString& id) const
{
    const int i = groupIndex(id);
    return i < 0 ? nullptr : &m_groups[static_cast<size_t>(i)];
}

std::vector<QString> ViewManager::viewsOfGroup(const QString& groupId) const
{
    std::vector<QString> r;
    for (const SavedView& v : m_views)
        if (v.groupId == groupId)
            r.push_back(v.id);
    return r;
}

bool ViewManager::isActive(const QString& id) const
{
    return std::find(m_active.begin(), m_active.end(), id) != m_active.end();
}

std::vector<ClipRegion> ViewManager::regions() const
{
    std::vector<ClipRegion> r;
    if (multi()) {
        for (const QString& id : m_active)
            if (const SavedView* v = view(id))
                r.push_back({v->box, v->yaw});
    } else if (m_workOn) {
        r.push_back({m_clip, m_clipYaw});
    }
    return r;
}

QString ViewManager::addView(const QString& name, const Box& box, double yaw, const QString& groupId)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("views"), QStringLiteral("Ausschnitt speichern"));
    if (!isValid(box))
        return {};
    ++m_counter;
    SavedView v;
    v.id = QStringLiteral("V%1").arg(m_counter, 4, 10, QLatin1Char('0'));
    v.name = name.trimmed().isEmpty() ? QStringLiteral("Ausschnitt %1").arg(m_views.size() + 1) : name.trimmed();
    v.box = box;
    v.yaw = yaw;
    v.groupId = groupIndex(groupId) >= 0 ? groupId : QString();
    m_views.push_back(std::move(v));
    emit listChanged();
    emit changed();
    return m_views.back().id;
}

bool ViewManager::rename(const QString& id, const QString& name)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("views"), QStringLiteral("Ausschnitt umbenennen"));
    const int i = indexOf(id);
    const QString n = name.trimmed();
    if (i < 0 || n.isEmpty() || m_views[static_cast<size_t>(i)].name == n)
        return false;
    m_views[static_cast<size_t>(i)].name = n;
    emit listChanged();
    emit changed();
    return true;
}

bool ViewManager::updateBox(const QString& id, const Box& box, double yaw)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("views"), QStringLiteral("Ausschnitt ändern"), QStringLiteral("view.box.") + id);
    const int i = indexOf(id);
    if (i < 0 || !isValid(box))
        return false;
    m_views[static_cast<size_t>(i)].box = box;
    m_views[static_cast<size_t>(i)].yaw = yaw;
    emit listChanged();
    emit changed();
    if (isActive(id)) {
        if (!multi()) {
            m_clip = box;
            m_clipYaw = yaw;
            m_workOn = true;
        }
        emit clipChanged();
    }
    return true;
}

bool ViewManager::remove(const QString& id)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("views"), QStringLiteral("Ausschnitt löschen"));
    const int i = indexOf(id);
    if (i < 0)
        return false;
    m_views.erase(m_views.begin() + i);
    emit listChanged();
    emit changed();
    const auto it = std::find(m_active.begin(), m_active.end(), id);
    if (it != m_active.end()) {
        m_active.erase(it);
        afterActiveChanged();
    }
    return true;
}

bool ViewManager::setViewGroup(const QString& viewId, const QString& groupId)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("views"), QStringLiteral("Ausschnitt einer Gruppe zuordnen"));
    const int i = indexOf(viewId);
    if (i < 0 || (!groupId.isEmpty() && groupIndex(groupId) < 0) || m_views[static_cast<size_t>(i)].groupId == groupId)
        return false;
    m_views[static_cast<size_t>(i)].groupId = groupId;
    emit listChanged();
    emit changed();
    return true;
}

QString ViewManager::addGroup(const QString& name)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("views"), QStringLiteral("Ausschnittgruppe anlegen"));
    ++m_groupCounter;
    ViewGroup g;
    g.id = QStringLiteral("G%1").arg(m_groupCounter, 4, 10, QLatin1Char('0'));
    g.name = name.trimmed().isEmpty() ? QStringLiteral("Gruppe %1").arg(m_groups.size() + 1) : name.trimmed();
    m_groups.push_back(std::move(g));
    emit listChanged();
    emit changed();
    return m_groups.back().id;
}

bool ViewManager::renameGroup(const QString& id, const QString& name)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("views"), QStringLiteral("Ausschnittgruppe umbenennen"));
    const int i = groupIndex(id);
    const QString n = name.trimmed();
    if (i < 0 || n.isEmpty() || m_groups[static_cast<size_t>(i)].name == n)
        return false;
    m_groups[static_cast<size_t>(i)].name = n;
    emit listChanged();
    emit changed();
    return true;
}

bool ViewManager::removeGroup(const QString& id)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("views"), QStringLiteral("Ausschnittgruppe löschen"));
    const int i = groupIndex(id);
    if (i < 0)
        return false;
    m_groups.erase(m_groups.begin() + i);
    for (SavedView& v : m_views)
        if (v.groupId == id)
            v.groupId.clear();
    emit listChanged();
    emit changed();
    return true;
}

// Nach einer Aenderung der aktiven Ansichten: bei genau einer wird ihr Quader zum Arbeitsquader, sonst gibt es keinen.
void ViewManager::afterActiveChanged()
{
    const bool wasEditing = m_editing;
    if (m_active.size() == 1) {
        if (const SavedView* v = view(m_active.front())) {
            m_clip = v->box;
            m_clipYaw = v->yaw;
            m_workOn = true;
        }
    } else {
        m_workOn = false;
    }
    if (m_editing && !m_workOn)
        m_editing = false;
    emit changed();
    if (wasEditing != m_editing)
        emit editingChanged();
    emit clipChanged();
}

void ViewManager::activate(const QString& id)
{
    if (!view(id))
        return;
    m_freeSession = false;
    m_active = {id};
    const bool wasEditing = m_editing;
    m_editing = false;                  // Ansicht gewechselt: eine laufende Quaderbearbeitung ist damit beendet
    afterActiveChanged();
    if (wasEditing)
        emit editingChanged();
}

void ViewManager::setActive(const QString& id, bool on)
{
    setActive(std::vector<QString>{id}, on);
}

void ViewManager::setActive(const std::vector<QString>& ids, bool on)
{
    bool any = false;
    for (const QString& id : ids) {
        if (!view(id))
            continue;
        const auto it = std::find(m_active.begin(), m_active.end(), id);
        if (on && it == m_active.end()) {
            m_active.push_back(id);
            any = true;
        } else if (!on && it != m_active.end()) {
            m_active.erase(it);
            any = true;
        }
    }
    if (any) {
        m_freeSession = false;
        const bool wasEditing = m_editing;
        m_editing = false;              // Ansicht gewechselt: eine laufende Quaderbearbeitung ist damit beendet
        afterActiveChanged();
        if (wasEditing)
            emit editingChanged();
    }
}

void ViewManager::showAll()
{
    const bool had = m_workOn || !m_active.empty() || m_editing;
    const bool wasEditing = m_editing;
    m_freeSession = false;
    m_active.clear();
    m_workOn = false;
    m_editing = false;
    if (had) {
        emit changed();
        if (wasEditing)
            emit editingChanged();
        emit clipChanged();
    }
}

void ViewManager::setClip(const Box& box, double yaw)
{
    if (!isValid(box) || !std::isfinite(yaw))
        return;
    const bool wasMulti = multi();
    if (wasMulti)
        m_active.clear();               // ein frei gezeichneter Quader ersetzt die Auswahl
    m_clip = box;
    m_clipYaw = yaw;
    m_workOn = true;
    if (m_active.empty()) {             // freier Quader: Groesse fuer das naechste Anzeigen merken
        m_lastFree = box;
        m_lastFreeYaw = yaw;
        m_lastFreeValid = true;
    }
    if (wasMulti)
        emit changed();
    emit clipChanged();
}

void ViewManager::setEditing(bool on)
{
    if (m_editing == on)
        return;
    m_editing = on;
    emit editingChanged();
}

void ViewManager::beginFreeBox(const Box& defaultBox, double defaultYaw)
{
    if (clipActive() && !multi()) {     // Arbeitsquader oder einzelne Ansicht: nur bearbeiten
        setEditing(true);
        return;
    }
    m_savedActive = m_active;
    m_freeSession = true;
    setEditing(true);                   // zuerst: dann genuegt die Begrenzung auf der Grafikkarte, kein Neuaufbau
    setClip(defaultBox, defaultYaw);    // Ausmasse der gerade angezeigten Ansicht (vom Aufrufer berechnet)
}

bool ViewManager::endFreeBox()
{
    if (!m_freeSession)
        return false;
    m_freeSession = false;
    m_editing = false;
    std::vector<QString> prev;
    for (const QString& id : m_savedActive)
        if (view(id))
            prev.push_back(id);
    m_savedActive.clear();
    m_active = prev;
    m_workOn = false;
    emit editingChanged();
    afterActiveChanged();               // eine Ansicht: ihr Quader; sonst Gesamt bzw. Vereinigung
    return true;
}

void ViewManager::restore(std::vector<SavedView> views, int counter, std::vector<ViewGroup> groups, int groupCounter)
{
    m_views = std::move(views);
    m_groups = std::move(groups);
    m_counter = counter;
    m_groupCounter = groupCounter;
    for (SavedView& v : m_views)
        if (!v.groupId.isEmpty() && groupIndex(v.groupId) < 0)
            v.groupId.clear();
    m_active.clear();
    m_workOn = false;
    m_editing = false;
    m_freeSession = false;
    m_savedActive.clear();
    m_lastFreeValid = false;
    emit listChanged();
    emit changed();
    emit editingChanged();
    emit clipChanged();
}

void ViewManager::clear()
{
    restore({}, 0, {}, 0);
}

}  // namespace pc::core
