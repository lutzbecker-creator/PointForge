#include <pc/core/ModuleManager.h>
#include <pc/core/ApplicationContext.h>
#include <pc/core/IApplicationModule.h>
#include <QJsonObject>
#include <QSettings>
#include <QDebug>
#include <QCoreApplication>
#include <QFileInfo>


#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <QFile>
#include <QSet>
#include <cstring>

namespace {

// Liest die Namen der importierten DLLs aus einer PE-Datei (ohne sie zu laden).
QStringList importsOf(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray data = f.readAll();
    const auto* base = reinterpret_cast<const unsigned char*>(data.constData());
    const size_t size = static_cast<size_t>(data.size());
    if (size < sizeof(IMAGE_DOS_HEADER))
        return {};
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0
        || static_cast<size_t>(dos->e_lfanew) + sizeof(IMAGE_NT_HEADERS) > size)
        return {};
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE)
        return {};
    const IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (dir.VirtualAddress == 0)
        return {};
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    const unsigned secCount = nt->FileHeader.NumberOfSections;
    auto rvaToOffset = [&](DWORD rva) -> size_t {
        for (unsigned i = 0; i < secCount; ++i) {
            const DWORD len = sec[i].Misc.VirtualSize > sec[i].SizeOfRawData ? sec[i].Misc.VirtualSize
                                                                             : sec[i].SizeOfRawData;
            if (rva >= sec[i].VirtualAddress && rva < sec[i].VirtualAddress + len)
                return static_cast<size_t>(rva - sec[i].VirtualAddress + sec[i].PointerToRawData);
        }
        return 0;
    };
    QStringList names;
    size_t off = rvaToOffset(dir.VirtualAddress);
    while (off != 0 && off + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= size) {
        const auto* desc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + off);
        if (desc->Name == 0)
            break;
        const size_t nameOff = rvaToOffset(desc->Name);
        if (nameOff == 0 || nameOff >= size)
            break;
        const size_t maxLen = size - nameOff;
        const void* end = std::memchr(base + nameOff, 0, maxLen);
        if (!end)
            break;
        names << QString::fromLatin1(reinterpret_cast<const char*>(base + nameOff));
        off += sizeof(IMAGE_IMPORT_DESCRIPTOR);
    }
    return names;
}

// Sucht fehlende DLL-Abhaengigkeiten (auch indirekte, soweit die DLL in den eigenen Ordnern liegt).
void findMissing(const QString& dllPath, const QDir& pluginDir, const QDir& appDir,
                 QSet<QString>& visited, QStringList& missing, int depth)
{
    const QString owner = QFileInfo(dllPath).fileName();
    for (const QString& name : importsOf(dllPath)) {
        const QString key = name.toLower();
        if (key.startsWith(QStringLiteral("api-ms-win-")) || key.startsWith(QStringLiteral("ext-ms-")))
            continue;
        if (visited.contains(key))
            continue;
        visited.insert(key);
        QString found;
        if (pluginDir.exists(name))
            found = pluginDir.absoluteFilePath(name);
        else if (appDir.exists(name))
            found = appDir.absoluteFilePath(name);
        if (!found.isEmpty()) {
            if (depth < 5)
                findMissing(found, pluginDir, appDir, visited, missing, depth + 1);
            // Abhaengigkeiten zuerst, dann die DLL selbst probeweise laden: so zeigt sich, welche DLL
            // wirklich scheitert und mit welchem Windows-Fehler.
            HMODULE h = LoadLibraryExW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(found).utf16()),
                                       nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
            if (h) {
                FreeLibrary(h);
            } else {
                const DWORD err = GetLastError();
                wchar_t msg[512] = L"";
                FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, err, 0, msg,
                               512, nullptr);
                missing << QStringLiteral("%1 laesst sich nicht laden, Windows-Fehler %2: %3")
                               .arg(name).arg(err).arg(QString::fromWCharArray(msg).trimmed());
            }
            continue;
        }
        wchar_t buf[MAX_PATH];
        if (SearchPathW(nullptr, reinterpret_cast<LPCWSTR>(name.utf16()), nullptr, MAX_PATH, buf, nullptr) == 0)
            missing << QStringLiteral("%1 (benoetigt von %2)").arg(name, owner);
    }
}

}  // namespace
#endif

namespace pc::core {

ModuleManager::ModuleManager() = default;

ModuleManager::~ModuleManager()
{
    unloadAll();
}

void ModuleManager::loadPlugins(const QDir& dir, ApplicationContext& ctx)
{
    const QStringList disabled =
        QSettings("PointForge", "PointForge").value("modules/disabled").toStringList();

    // Nur eigene Plugins ("plugin_*"): vcpkg legt Fremd-DLLs (Qt, VTK, E57Format ...) in denselben Ordner.
    const QStringList files = dir.entryList({"plugin_*.dll", "libplugin_*.so", "libplugin_*.dylib"}, QDir::Files);
    m_report.clear();
    m_problems = false;
#ifdef _WIN32
    // Qt laedt Plugins mit LoadLibrary: Abhaengigkeiten (E57Format, Xerces ...) werden dabei im Ordner der EXE
    // und im PATH gesucht, aber nicht im Plugin-Ordner. Deshalb den Plugin-Ordner zum Suchpfad hinzufuegen.
    SetDllDirectoryW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(dir.absolutePath()).utf16()));
#endif
    m_report << QStringLiteral("Plugin-Ordner: %1").arg(QDir::toNativeSeparators(dir.absolutePath()));
    m_report << QStringLiteral("Gefundene DLLs: %1").arg(files.isEmpty() ? QStringLiteral("(keine)") : files.join(QStringLiteral(", ")));
    for (const QString& file : files) {
        auto loader = std::make_unique<QPluginLoader>(dir.absoluteFilePath(file));

        // Metadaten lesen, ohne das Plugin zu instanziieren.
        // Fremde DLLs (z. B. Qt-Bibliotheken neben den Plugins) haben keine Metadaten und werden still uebergangen.
        if (loader->metaData().isEmpty()) {
            m_report << QStringLiteral("Uebergangen (keine Plugin-Metadaten): %1 %2").arg(file, loader->errorString());
            continue;
        }
        const QJsonObject meta = loader->metaData().value("MetaData").toObject();
        const QString id = meta.value("id").toString();
        const bool required = meta.value("required").toBool(false);
        if (id.isEmpty()) {
            qWarning() << "Plugin ohne id uebersprungen:" << file;
            m_report << QStringLiteral("FEHLER ohne id: %1").arg(file);
            m_problems = true;
            continue;
        }
        if (!required && disabled.contains(id)) {
            qInfo() << "Plugin deaktiviert:" << id;
            m_report << QStringLiteral("Deaktiviert: %1").arg(id);
            continue;
        }

        QObject* obj = loader->instance();
        auto* module = qobject_cast<IApplicationModule*>(obj);
        if (!module) {
            qWarning() << "Plugin ungueltig:" << file << loader->errorString();
            m_report << QStringLiteral("FEHLER beim Laden von %1: %2").arg(file, loader->errorString());
#ifdef _WIN32
            {
                QSet<QString> visited;
                QStringList missing;
                findMissing(dir.absoluteFilePath(file), dir, QDir(QCoreApplication::applicationDirPath()),
                            visited, missing, 0);
                if (missing.isEmpty())
                    m_report << QStringLiteral("  Alle Importe auffindbar; Ursache liegt tiefer (Version/Architektur).");
                for (const QString& m : missing)
                    m_report << QStringLiteral("  Fehlende DLL: %1").arg(m);
            }
#endif
            m_problems = true;
            continue;
        }
        if (!module->initialize(ctx)) {
            qWarning() << "Initialisierung fehlgeschlagen:" << id;
            m_report << QStringLiteral("FEHLER Initialisierung: %1").arg(id);
            m_problems = true;
            loader->unload();
            continue;
        }
        module->registerCommands(ctx.commands());
        module->registerExtensions(ctx.extensions());
        qInfo() << "Plugin geladen:" << id;
        m_report << QStringLiteral("Geladen: %1 (%2)").arg(id, file);
        m_loaded.push_back({std::move(loader), module, id});
    }
}

void ModuleManager::unloadAll()
{
    // In umgekehrter Ladereihenfolge beenden.
    for (auto it = m_loaded.rbegin(); it != m_loaded.rend(); ++it) {
        it->module->shutdown();
        it->loader->unload();
    }
    m_loaded.clear();
}

QStringList ModuleManager::loadedModuleIds() const
{
    QStringList ids;
    for (const auto& l : m_loaded)
        ids << l.id;
    return ids;
}

}  // namespace pc::core
