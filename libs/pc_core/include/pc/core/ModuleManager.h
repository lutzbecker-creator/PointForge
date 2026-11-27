#pragma once
#include <pc_core_export.h>
#include <QDir>
#include <QPluginLoader>
#include <QString>
#include <QStringList>
#include <memory>
#include <vector>

namespace pc::core {

class ApplicationContext;
class IApplicationModule;

class PC_CORE_EXPORT ModuleManager {
public:
    ModuleManager();
    ~ModuleManager();
    // Wegen unique_ptr-Membern explizit nicht kopierbar (noetig bei dllexport unter MSVC).
    ModuleManager(const ModuleManager&) = delete;
    ModuleManager& operator=(const ModuleManager&) = delete;

    // Laedt alle Plugins aus dem Ordner. Pflichtmodule ("required": true) laden immer,
    // andere nur, wenn sie nicht in den Benutzereinstellungen deaktiviert sind.
    void loadPlugins(const QDir& dir, ApplicationContext& ctx);
    void unloadAll();
    QStringList loadedModuleIds() const;
    // Protokoll des letzten loadPlugins(): Ordner, gefundene Dateien, geladen/fehlgeschlagen mit Grund.
    QString report() const { return m_report.join('\n'); }
    bool hasProblems() const { return m_problems; }

private:
    struct Loaded {
        std::unique_ptr<QPluginLoader> loader;
        IApplicationModule* module = nullptr;
        QString id;
    };
    std::vector<Loaded> m_loaded;
    QStringList m_report;
    bool m_problems = false;
};

}  // namespace pc::core
