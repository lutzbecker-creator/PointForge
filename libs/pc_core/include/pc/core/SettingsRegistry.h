#pragma once
#include <pc_core_export.h>
#include <QList>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>

namespace pc::core {

// Beschreibung einer Einstellung. Module melden ihre Einstellungen an; das Optionen-Fenster
// erzeugt daraus die Seiten, ohne die Module zu kennen.
struct SettingDescriptor {
    enum class Type { Bool, Int, Double, Choice, Path, Text, Color };   // Color: Text "#rrggbb"

    QString key;                 // eindeutig, z. B. "viewer/pointSize"
    QString category;            // Baum im Optionen-Fenster, z. B. "Darstellung/Punktwolke"
    QString title;
    QString tooltip;
    Type    type = Type::Bool;
    QVariant defaultValue;       // Choice: Index
    double  minimum = 0;
    double  maximum = 1'000'000;
    int     decimals = 2;        // nur Double
    QString unit;                // z. B. "px", "MB"
    QStringList choices;         // nur Choice: Anzeigetexte
    bool    needsRestart = false;
    int     order = 100;         // Reihenfolge innerhalb der Kategorie
};

// Alle Einstellungen der Anwendung. Die Werte liegen in QSettings (Gruppe "options"); fehlt ein Wert,
// gilt der Standardwert der Beschreibung.
class PC_CORE_EXPORT SettingsRegistry : public QObject {
    Q_OBJECT
public:
    explicit SettingsRegistry(QObject* parent = nullptr) : QObject(parent) {}

    // false, wenn der Schluessel schon angemeldet ist.
    bool add(SettingDescriptor d);
    // Kategorie ohne eigene Einstellungen ankuendigen (erscheint im Baum mit einem Hinweis).
    void addCategory(const QString& path, const QString& note = {});

    const QList<SettingDescriptor>& all() const { return m_settings; }
    const QMap<QString, QString>& announcedCategories() const { return m_categories; }
    const SettingDescriptor* find(const QString& key) const;

    QVariant value(const QString& key) const;       // Standardwert, wenn nichts gespeichert ist
    bool     boolValue(const QString& key) const { return value(key).toBool(); }
    int      intValue(const QString& key) const { return value(key).toInt(); }
    double   doubleValue(const QString& key) const { return value(key).toDouble(); }
    QString  stringValue(const QString& key) const { return value(key).toString(); }

    void setValue(const QString& key, const QVariant& v);   // meldet changed, wenn sich der Wert aendert
    void resetToDefault(const QString& key);

    // Alle Einstellungen in eine INI-Datei schreiben / daraus lesen. readFile liefert nur bekannte Schluessel, die Werte
    // sind auf den gueltigen Bereich begrenzt. Angewendet wird nichts (das macht der Aufrufer ueber setValue).
    bool exportToFile(const QString& path) const;
    QMap<QString, QVariant> readFile(const QString& path) const;
    void resetAllToDefault();

signals:
    void changed(const QString& key);

private:
    QList<SettingDescriptor> m_settings;
    QMap<QString, QString>   m_categories;
};

}  // namespace pc::core
