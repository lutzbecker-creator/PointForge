#include <pc/core/ControlPointManager.h>
#include <QSet>

namespace pc::core {

int ControlPointManager::indexOf(const QString& number) const
{
    const QString k = key(number);
    for (size_t i = 0; i < m_points.size(); ++i)
        if (key(m_points[i].number) == k)
            return static_cast<int>(i);
    return -1;
}

const ControlPoint* ControlPointManager::find(const QString& number) const
{
    const int i = indexOf(number);
    return i < 0 ? nullptr : &m_points[static_cast<size_t>(i)];
}

bool ControlPointManager::upsert(ControlPoint p)
{
    p.number = p.number.trimmed();
    if (p.number.isEmpty())
        return false;
    const int i = indexOf(p.number);
    if (i < 0) {
        m_points.push_back(std::move(p));
        emit changed();
        return true;
    }
    ControlPoint& x = m_points[static_cast<size_t>(i)];
    p.number = x.number;                      // die Schreibweise der ersten Eingabe bleibt
    if (!(x == p)) {
        x = std::move(p);
        emit changed();
    }
    return false;
}

bool ControlPointManager::setCoordinates(const QString& number, double x, double y, double z)
{
    const int i = indexOf(number);
    if (i < 0)
        return false;
    ControlPoint& p = m_points[static_cast<size_t>(i)];
    if (p.x != x || p.y != y || p.z != z) {
        p.x = x; p.y = y; p.z = z;
        emit changed();
    }
    return true;
}

bool ControlPointManager::rename(const QString& oldNumber, const QString& newNumber)
{
    const QString nn = newNumber.trimmed();
    const int i = indexOf(oldNumber);
    if (i < 0 || nn.isEmpty())
        return false;
    const int j = indexOf(nn);
    if (j >= 0 && j != i)
        return false;
    if (m_points[static_cast<size_t>(i)].number != nn) {
        m_points[static_cast<size_t>(i)].number = nn;
        emit changed();
    }
    return true;
}

bool ControlPointManager::setActive(const QString& number, bool active)
{
    const int i = indexOf(number);
    if (i < 0)
        return false;
    if (m_points[static_cast<size_t>(i)].active != active) {
        m_points[static_cast<size_t>(i)].active = active;
        emit changed();
    }
    return true;
}

bool ControlPointManager::setRole(const QString& number, ControlRole role)
{
    const int i = indexOf(number);
    if (i < 0)
        return false;
    if (m_points[static_cast<size_t>(i)].role != role) {
        m_points[static_cast<size_t>(i)].role = role;
        emit changed();
    }
    return true;
}

bool ControlPointManager::remove(const QString& number)
{
    const int i = indexOf(number);
    if (i < 0)
        return false;
    m_points.erase(m_points.begin() + i);
    emit changed();
    return true;
}

void ControlPointManager::clear()
{
    if (m_points.empty() && m_excluded.isEmpty() && m_sigmas.empty())
        return;
    m_sigmas.clear();
    m_excluded.clear();
    m_points.clear();
    emit changed();
}

void ControlPointManager::replaceAll(std::vector<ControlPoint> points)
{
    std::vector<ControlPoint> out;
    QSet<QString> seen;
    for (ControlPoint& p : points) {
        p.number = p.number.trimmed();
        if (p.number.isEmpty() || seen.contains(key(p.number)))
            continue;
        seen.insert(key(p.number));
        out.push_back(std::move(p));
    }
    if (out == m_points)
        return;
    m_points = std::move(out);
    emit changed();
}

ControlPointManager::ImportStats ControlPointManager::importPoints(const std::vector<coordfile::Point>& points, ImportMode mode)
{
    ImportStats st;
    bool changedAny = false;
    if (mode == ImportMode::Replace && !m_points.empty()) {
        m_points.clear();
        changedAny = true;
    }
    for (const coordfile::Point& fp : points) {
        ControlPoint p;
        p.number = QString::fromStdString(fp.number).trimmed();
        p.x = fp.x; p.y = fp.y; p.z = fp.z;
        p.description = QString::fromStdString(fp.description);
        if (p.number.isEmpty()) {
            ++st.skipped;
            continue;
        }
        const int i = indexOf(p.number);
        if (i < 0) {
            m_points.push_back(std::move(p));
            ++st.added;
            changedAny = true;
        } else if (mode == ImportMode::AddOnly) {
            ++st.unchanged;
        } else {
            ControlPoint& x = m_points[static_cast<size_t>(i)];
            p.number = x.number;
            p.active = x.active;
            p.role = x.role;
            if (x == p) {
                ++st.unchanged;
            } else {
                x = std::move(p);
                ++st.updated;
                changedAny = true;
            }
        }
    }
    if (changedAny)
        emit changed();
    return st;
}

std::vector<coordfile::Point> ControlPointManager::toFilePoints() const
{
    std::vector<coordfile::Point> out;
    for (const ControlPoint& p : m_points) {
        coordfile::Point f;
        f.number = p.number.toStdString();
        f.x = p.x; f.y = p.y; f.z = p.z;
        f.description = p.description.toStdString();
        out.push_back(std::move(f));
    }
    return out;
}

bool ControlPointManager::isExcluded(const QString& number) const
{
    const QString k = key(number);
    for (const QString& e : m_excluded)
        if (key(e) == k)
            return true;
    return false;
}

void ControlPointManager::setExcluded(const QString& number, bool excluded)
{
    const QString n = number.trimmed();
    if (n.isEmpty() || isExcluded(n) == excluded)
        return;
    if (excluded) {
        m_excluded.push_back(n);
    } else {
        const QString k = key(n);
        for (int i = m_excluded.size() - 1; i >= 0; --i)
            if (key(m_excluded[i]) == k)
                m_excluded.removeAt(i);
    }
    emit changed();
}

double ControlPointManager::sigmaMm(const QString& number) const
{
    const QString k = key(number);
    for (const auto& s : m_sigmas)
        if (key(s.first) == k)
            return s.second;
    return 0.0;
}

void ControlPointManager::setSigmaMm(const QString& number, double sigmaMm)
{
    const QString n = number.trimmed();
    if (n.isEmpty())
        return;
    const QString k = key(n);
    for (size_t i = 0; i < m_sigmas.size(); ++i)
        if (key(m_sigmas[i].first) == k) {
            if (sigmaMm > 0.0) {
                if (m_sigmas[i].second == sigmaMm)
                    return;
                m_sigmas[i].second = sigmaMm;
            } else {
                m_sigmas.erase(m_sigmas.begin() + static_cast<std::ptrdiff_t>(i));
            }
            emit changed();
            return;
        }
    if (sigmaMm > 0.0) {
        m_sigmas.emplace_back(n, sigmaMm);
        emit changed();
    }
}

void ControlPointManager::restore(std::vector<ControlPoint> points, QStringList excluded, SigmaList sigmas)
{
    m_sigmas = std::move(sigmas);
    m_excluded = std::move(excluded);
    m_points = std::move(points);
    emit changed();
}

}  // namespace pc::core
