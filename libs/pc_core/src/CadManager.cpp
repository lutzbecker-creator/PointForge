#include <pc/core/CadManager.h>
#include <algorithm>
#include <cmath>

namespace pc::core {

const CadLine* CadManager::find(const QString& id) const
{
    for (const CadLine& l : m_lines)
        if (l.id == id)
            return &l;
    return nullptr;
}

CadLine* CadManager::findMutable(const QString& id)
{
    for (CadLine& l : m_lines)
        if (l.id == id)
            return &l;
    return nullptr;
}

QString CadManager::add(const QString& sectionId, std::vector<std::array<double, 3>> pts, bool closed, bool automatic, const QString& name,
                        const QString& layer)
{
    if (pts.size() < 2)
        return {};
    CadLine l;
    ++m_counter;
    l.id = QStringLiteral("L%1").arg(m_counter, 4, 10, QLatin1Char('0'));
    l.name = name.trimmed().isEmpty() ? QStringLiteral("LINIE %1").arg(m_counter) : name.trimmed();
    l.layer = layer.trimmed().isEmpty() ? QStringLiteral("LINIE") : layer.trimmed();
    l.sectionId = sectionId;
    l.closed = closed && pts.size() >= 3;
    l.automatic = automatic;
    l.pts = std::move(pts);
    const QString id = l.id;
    m_lines.push_back(std::move(l));
    emit changed();
    return id;
}

bool CadManager::remove(const QString& id)
{
    const auto it = std::remove_if(m_lines.begin(), m_lines.end(), [&](const CadLine& l) { return l.id == id; });
    if (it == m_lines.end())
        return false;
    m_lines.erase(it, m_lines.end());
    emit changed();
    return true;
}

int CadManager::removeAll()
{
    const int n = static_cast<int>(m_lines.size());
    if (n == 0)
        return 0;
    m_lines.clear();
    emit changed();
    return n;
}

bool CadManager::setName(const QString& id, const QString& name)
{
    CadLine* l = findMutable(id);
    if (!l || name.trimmed().isEmpty() || l->name == name.trimmed())
        return false;
    l->name = name.trimmed();
    emit changed();
    return true;
}

bool CadManager::setLayer(const QString& id, const QString& layer)
{
    CadLine* l = findMutable(id);
    if (!l || layer.trimmed().isEmpty() || l->layer == layer.trimmed())
        return false;
    l->layer = layer.trimmed();
    emit changed();
    return true;
}

bool CadManager::setClosed(const QString& id, bool closed)
{
    CadLine* l = findMutable(id);
    if (!l)
        return false;
    closed = closed && l->pts.size() >= 3;
    if (l->closed == closed)
        return false;
    l->closed = closed;
    emit changed();
    return true;
}

bool CadManager::setPoints(const QString& id, std::vector<std::array<double, 3>> pts)
{
    CadLine* l = findMutable(id);
    if (!l || pts.size() < 2)
        return false;
    l->pts = std::move(pts);
    if (l->pts.size() < 3)
        l->closed = false;
    emit changed();
    return true;
}

double CadManager::length(const CadLine& l)
{
    double s = 0;
    const size_t n = l.pts.size();
    for (size_t i = 1; i < n; ++i)
        s += std::sqrt(std::pow(l.pts[i][0] - l.pts[i - 1][0], 2) + std::pow(l.pts[i][1] - l.pts[i - 1][1], 2) + std::pow(l.pts[i][2] - l.pts[i - 1][2], 2));
    if (l.closed && n >= 3)
        s += std::sqrt(std::pow(l.pts[0][0] - l.pts[n - 1][0], 2) + std::pow(l.pts[0][1] - l.pts[n - 1][1], 2) + std::pow(l.pts[0][2] - l.pts[n - 1][2], 2));
    return s;
}

void CadManager::clear()
{
    m_lines.clear();
    m_counter = 0;
    emit changed();
}

void CadManager::restore(std::vector<CadLine> lines, int counter)
{
    m_lines = std::move(lines);
    m_counter = counter;
    emit changed();
}

}  // namespace pc::core
