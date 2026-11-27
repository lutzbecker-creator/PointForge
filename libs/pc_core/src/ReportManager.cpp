#include <pc/core/ReportManager.h>
#include <QDateTime>

namespace pc::core {

const Report* ReportManager::find(const QString& id) const
{
    for (const Report& r : m_reports)
        if (r.id == id)
            return &r;
    return nullptr;
}

QString ReportManager::add(const QString& name, const QString& kind, const QByteArray& pdf, const QString& created)
{
    Report r;
    do {
        r.id = QStringLiteral("B%1").arg(++m_counter, 4, 10, QLatin1Char('0'));
    } while (find(r.id));
    r.name = name;
    r.kind = kind;
    r.created = created.isEmpty() ? QDateTime::currentDateTimeUtc().toString(Qt::ISODate) : created;
    r.pdf = pdf;
    m_reports.push_back(r);
    emit changed();
    return r.id;
}

bool ReportManager::rename(const QString& id, const QString& name)
{
    for (Report& r : m_reports)
        if (r.id == id) {
            if (r.name != name) {
                r.name = name;
                emit changed();
            }
            return true;
        }
    return false;
}

bool ReportManager::remove(const QString& id)
{
    for (size_t i = 0; i < m_reports.size(); ++i)
        if (m_reports[i].id == id) {
            m_reports.erase(m_reports.begin() + static_cast<std::ptrdiff_t>(i));
            emit changed();
            return true;
        }
    return false;
}

void ReportManager::clear()
{
    m_counter = 0;
    if (m_reports.empty())
        return;
    m_reports.clear();
    emit changed();
}

void ReportManager::restore(std::vector<Report> reports, int counter)
{
    m_reports = std::move(reports);
    m_counter = counter;
    emit changed();
}

}  // namespace pc::core
