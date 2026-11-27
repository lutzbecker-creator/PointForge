#include <pc/core/TransformationManager.h>

namespace pc::core {

void TransformationManager::set(const QString& scanId, const base::Matrix4d& t)
{
    auto it = m_transforms.find(scanId);
    if (it == m_transforms.end())
        m_history.push_back({scanId, false, base::Matrix4d::Identity()});
    else
        m_history.push_back({scanId, true, it->second});
    m_transforms[scanId] = t;
}

base::Matrix4d TransformationManager::get(const QString& scanId) const
{
    auto it = m_transforms.find(scanId);
    return it == m_transforms.end() ? base::Matrix4d::Identity() : it->second;
}

bool TransformationManager::has(const QString& scanId) const
{
    return m_transforms.find(scanId) != m_transforms.end();
}

std::vector<std::pair<QString, base::Matrix4d>> TransformationManager::all() const
{
    return std::vector<std::pair<QString, base::Matrix4d>>(m_transforms.begin(), m_transforms.end());
}

void TransformationManager::restore(const std::vector<std::pair<QString, base::Matrix4d>>& transforms)
{
    clear();
    for (const auto& [id, m] : transforms)
        m_transforms[id] = m;
}

bool TransformationManager::undo()
{
    if (m_history.empty())
        return false;
    const HistoryEntry e = m_history.back();
    m_history.pop_back();
    if (e.hadValue)
        m_transforms[e.scanId] = e.previous;
    else
        m_transforms.erase(e.scanId);
    return true;
}

}  // namespace pc::core
