#include <pc/core/SelectionManager.h>
#include <algorithm>

namespace pc::core {

void SelectionManager::setMode(Mode m)
{
    if (m_mode == m)
        return;
    m_mode = m;
    emit modeChanged();
}

void SelectionManager::setTarget(Target t)
{
    if (m_target == t)
        return;
    m_target = t;
    emit targetChanged();
}

QStringList SelectionManager::stationList() const
{
    QStringList l(m_stations.begin(), m_stations.end());
    l.sort();
    return l;
}

void SelectionManager::set(const QSet<QString>& ids)
{
    if (m_stations == ids)
        return;
    m_stations = ids;
    emit changed();
}

void SelectionManager::add(const QSet<QString>& ids)
{
    const int before = m_stations.size();
    m_stations.unite(ids);
    if (m_stations.size() != before)
        emit changed();
}

void SelectionManager::remove(const QSet<QString>& ids)
{
    const int before = m_stations.size();
    m_stations.subtract(ids);
    if (m_stations.size() != before)
        emit changed();
}

void SelectionManager::toggle(const QSet<QString>& ids)
{
    if (ids.isEmpty())
        return;
    for (const QString& id : ids) {
        if (!m_stations.remove(id))
            m_stations.insert(id);
    }
    emit changed();
}

void SelectionManager::clear()
{
    if (m_stations.isEmpty())
        return;
    m_stations.clear();
    emit changed();
}

}  // namespace pc::core
