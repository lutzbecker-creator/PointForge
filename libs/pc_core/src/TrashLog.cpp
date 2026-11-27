#include <pc/core/TrashLog.h>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <algorithm>

namespace pc::core {

const TrashDeletion* TrashLog::find(const QString& id) const
{
    for (const auto& d : m_deletions)
        if (d.id == id)
            return &d;
    return nullptr;
}

QString TrashLog::add(std::vector<TrashScanPart> parts, const QDateTime& time)
{
    parts.erase(std::remove_if(parts.begin(), parts.end(), [](const TrashScanPart& p) { return p.count == 0; }), parts.end());
    if (parts.empty())
        return {};
    TrashDeletion d;
    d.id = QStringLiteral("del%1").arg(++m_counter);
    d.name = QStringLiteral("Löschvorgang %1").arg(m_counter);
    d.time = time;
    d.parts = std::move(parts);
    m_deletions.push_back(std::move(d));
    emit changed();
    return m_deletions.back().id;
}

void TrashLog::removePart(const QString& deletionId, const QString& scanId)
{
    for (size_t i = 0; i < m_deletions.size(); ++i) {
        if (m_deletions[i].id != deletionId)
            continue;
        auto& ps = m_deletions[i].parts;
        ps.erase(std::remove_if(ps.begin(), ps.end(), [&](const TrashScanPart& p) { return p.scanId == scanId; }), ps.end());
        if (ps.empty())
            m_deletions.erase(m_deletions.begin() + static_cast<std::ptrdiff_t>(i));
        emit changed();
        return;
    }
}

void TrashLog::removeDeletion(const QString& id)
{
    const auto n = std::remove_if(m_deletions.begin(), m_deletions.end(), [&](const TrashDeletion& d) { return d.id == id; });
    if (n != m_deletions.end()) {
        m_deletions.erase(n, m_deletions.end());
        emit changed();
    }
}

void TrashLog::removeScan(const QString& scanId)
{
    bool any = false;
    for (auto& d : m_deletions) {
        const auto n = std::remove_if(d.parts.begin(), d.parts.end(), [&](const TrashScanPart& p) { return p.scanId == scanId; });
        if (n != d.parts.end()) {
            d.parts.erase(n, d.parts.end());
            any = true;
        }
    }
    if (!any)
        return;
    m_deletions.erase(std::remove_if(m_deletions.begin(), m_deletions.end(), [](const TrashDeletion& d) { return d.parts.empty(); }),
                      m_deletions.end());
    emit changed();
}

void TrashLog::clear()
{
    if (m_deletions.empty() && m_counter == 0)
        return;
    m_deletions.clear();
    m_counter = 0;
    emit changed();
}

quint64 TrashLog::loggedCount(const QString& scanId) const
{
    quint64 n = 0;
    for (const auto& d : m_deletions)
        for (const auto& p : d.parts)
            if (p.scanId == scanId)
                n += p.count;
    return n;
}

std::vector<SelVolume> TrashLog::earlierVolumes(const QString& deletionId, const QString& scanId) const
{
    std::vector<SelVolume> out;
    for (const auto& d : m_deletions) {
        if (d.id == deletionId)
            break;
        for (const auto& p : d.parts)
            if (p.scanId == scanId)
                out.insert(out.end(), p.volumes.begin(), p.volumes.end());
    }
    return out;
}

QByteArray TrashLog::toJson() const
{
    if (m_deletions.empty() && m_counter == 0)
        return {};
    QJsonArray dels;
    for (const auto& d : m_deletions) {
        QJsonArray parts;
        for (const auto& p : d.parts) {
            QJsonArray vols;
            for (const auto& v : p.volumes) {
                QJsonArray planes;
                for (const auto& pl : v.planes)
                    planes.append(QJsonArray{pl[0], pl[1], pl[2], pl[3]});
                vols.append(planes);
            }
            parts.append(QJsonObject{{"scan", p.scanId}, {"count", static_cast<double>(p.count)}, {"volumes", vols}});
        }
        dels.append(QJsonObject{{"id", d.id}, {"name", d.name}, {"time", d.time.toString(Qt::ISODate)}, {"parts", parts}});
    }
    return QJsonDocument(QJsonObject{{"counter", m_counter}, {"deletions", dels}}).toJson(QJsonDocument::Compact);
}

void TrashLog::fromJson(const QByteArray& json)
{
    m_deletions.clear();
    m_counter = 0;
    if (!json.isEmpty()) {
        const QJsonObject root = QJsonDocument::fromJson(json).object();
        m_counter = root.value(QStringLiteral("counter")).toInt();
        for (const QJsonValue& dv : root.value(QStringLiteral("deletions")).toArray()) {
            const QJsonObject o = dv.toObject();
            TrashDeletion d;
            d.id = o.value(QStringLiteral("id")).toString();
            d.name = o.value(QStringLiteral("name")).toString();
            d.time = QDateTime::fromString(o.value(QStringLiteral("time")).toString(), Qt::ISODate);
            for (const QJsonValue& pv : o.value(QStringLiteral("parts")).toArray()) {
                const QJsonObject po = pv.toObject();
                TrashScanPart p;
                p.scanId = po.value(QStringLiteral("scan")).toString();
                p.count = static_cast<quint64>(po.value(QStringLiteral("count")).toDouble());
                for (const QJsonValue& vv : po.value(QStringLiteral("volumes")).toArray()) {
                    SelVolume v;
                    for (const QJsonValue& plv : vv.toArray()) {
                        const QJsonArray a = plv.toArray();
                        if (a.size() == 4)
                            v.planes.push_back({a[0].toDouble(), a[1].toDouble(), a[2].toDouble(), a[3].toDouble()});
                    }
                    p.volumes.push_back(std::move(v));
                }
                if (!p.scanId.isEmpty())
                    d.parts.push_back(std::move(p));
            }
            if (!d.id.isEmpty() && !d.parts.empty())
                m_deletions.push_back(std::move(d));
        }
    }
    emit changed();
}

}  // namespace pc::core
