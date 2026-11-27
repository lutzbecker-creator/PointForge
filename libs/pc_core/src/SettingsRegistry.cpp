#include <pc/core/SettingsRegistry.h>
#include <QRegularExpression>
#include <QSettings>
#include <algorithm>

namespace pc::core {

namespace {

QString storageKey(const QString& key)
{
    return QStringLiteral("options/") + key;
}

QVariant coerce(const SettingDescriptor& d, const QVariant& v)
{
    switch (d.type) {
    case SettingDescriptor::Type::Bool:
        return v.toBool();
    case SettingDescriptor::Type::Int:
        return std::clamp(v.toInt(), static_cast<int>(d.minimum), static_cast<int>(d.maximum));
    case SettingDescriptor::Type::Double:
        return std::clamp(v.toDouble(), d.minimum, d.maximum);
    case SettingDescriptor::Type::Choice: {
        const int last = std::max<int>(0, static_cast<int>(d.choices.size()) - 1);
        return std::clamp(v.toInt(), 0, last);
    }
    case SettingDescriptor::Type::Color: {
        const QString s = v.toString().trimmed();
        static const QRegularExpression rx(QStringLiteral("^#[0-9a-fA-F]{6}$"));
        return rx.match(s).hasMatch() ? s.toLower() : d.defaultValue.toString();
    }
    case SettingDescriptor::Type::Path:
    case SettingDescriptor::Type::Text:
        return v.toString();
    }
    return v;
}

}  // namespace

bool SettingsRegistry::add(SettingDescriptor d)
{
    if (d.key.isEmpty() || find(d.key))
        return false;
    m_settings.push_back(std::move(d));
    std::stable_sort(m_settings.begin(), m_settings.end(),
                     [](const SettingDescriptor& a, const SettingDescriptor& b) { return a.order < b.order; });
    return true;
}

void SettingsRegistry::addCategory(const QString& path, const QString& note)
{
    if (!m_categories.contains(path) || m_categories[path].isEmpty())
        m_categories[path] = note;
}

const SettingDescriptor* SettingsRegistry::find(const QString& key) const
{
    for (const auto& d : m_settings)
        if (d.key == key)
            return &d;
    return nullptr;
}

QVariant SettingsRegistry::value(const QString& key) const
{
    const SettingDescriptor* d = find(key);
    if (!d)
        return {};
    QSettings s("PointForge", "PointForge");
    const QVariant stored = s.value(storageKey(key));
    return coerce(*d, stored.isValid() ? stored : d->defaultValue);
}

void SettingsRegistry::setValue(const QString& key, const QVariant& v)
{
    const SettingDescriptor* d = find(key);
    if (!d)
        return;
    const QVariant now = coerce(*d, v);
    if (now == value(key))
        return;
    QSettings s("PointForge", "PointForge");
    s.setValue(storageKey(key), now);
    emit changed(key);
}

void SettingsRegistry::resetToDefault(const QString& key)
{
    const SettingDescriptor* d = find(key);
    if (!d)
        return;
    const QVariant before = value(key);
    QSettings s("PointForge", "PointForge");
    s.remove(storageKey(key));
    if (before != value(key))
        emit changed(key);
}

bool SettingsRegistry::exportToFile(const QString& path) const
{
    QSettings f(path, QSettings::IniFormat);
    f.clear();
    f.setValue(QStringLiteral("PointForge/settingsVersion"), 1);
    for (const auto& d : m_settings)
        f.setValue(QStringLiteral("options/") + d.key, value(d.key));
    f.sync();
    return f.status() == QSettings::NoError;
}

QMap<QString, QVariant> SettingsRegistry::readFile(const QString& path) const
{
    QMap<QString, QVariant> out;
    QSettings f(path, QSettings::IniFormat);
    for (const auto& d : m_settings) {
        const QString k = QStringLiteral("options/") + d.key;
        if (f.contains(k))
            out.insert(d.key, coerce(d, f.value(k)));
    }
    return out;
}

void SettingsRegistry::resetAllToDefault()
{
    for (const auto& d : m_settings)
        resetToDefault(d.key);
}

}  // namespace pc::core
