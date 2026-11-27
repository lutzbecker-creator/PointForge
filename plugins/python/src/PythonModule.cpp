#include "PythonModule.h"
#include "PyBridge.h"
#include <pc/core/ApplicationContext.h>
#include <pc/core/Residency.h>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QStandardPaths>
#include <memory>

using namespace pc;
using core::CommandArgs;
using core::CommandParam;

namespace {

core::ApplicationContext* g_ctx = nullptr;

std::string utf8(const QString& s) { return s.toUtf8().toStdString(); }
QString fromUtf8(const std::string& s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

QString scriptDir()
{
    return core::CommandRegistry::userDataDir() + QStringLiteral("/scripts");
}

QString scriptPath(const QString& nameOrPath)
{
    if (nameOrPath.contains(QLatin1Char('/')) || nameOrPath.contains(QLatin1Char('\\')) || QFileInfo(nameOrPath).isAbsolute())
        return nameOrPath;
    QString n = nameOrPath;
    if (!n.endsWith(QLatin1String(".py"), Qt::CaseInsensitive))
        n += QStringLiteral(".py");
    const QString path = QDir(scriptDir()).filePath(n);
    // Skripte, die schon im frueheren Ordner mit doppeltem Namen liegen, werden weiter gefunden
    const QString old = QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/scripts")).filePath(n);
    return !QFileInfo::exists(path) && QFileInfo::exists(old) ? old : path;
}

// Verbindung zwischen Python und dem Programm (laeuft immer im GUI-Thread).
class QtHost final : public pfpy::Host {
public:
    explicit QtHost(core::ApplicationContext& ctx) : m_ctx(ctx) {}

    std::string run(const std::string& line) override
    {
        const core::CommandResult r = m_ctx.commands().run(fromUtf8(line), m_ctx);   // erbt den Aufrufer (Benutzer oder KI)
        return r.ok ? std::string() : utf8(r.message.isEmpty() ? QStringLiteral("Befehl fehlgeschlagen.") : r.message);
    }
    void log(const std::string& text) override { m_ctx.log(fromUtf8(text)); }
    std::string catalog() override
    {
        return utf8(m_ctx.commands().catalog(m_ctx.commands().currentCaller().maxAccess));
    }

    std::vector<pfpy::ScanInfo> scans() override
    {
        std::vector<pfpy::ScanInfo> out;
        for (const core::PointCloudDataset& d : m_ctx.data().datasets()) {
            pfpy::ScanInfo s;
            s.id = utf8(d.datasetId);
            s.name = utf8(d.displayName.isEmpty() ? QFileInfo(d.sourceFile).completeBaseName() : d.displayName);
            s.format = utf8(d.sourceFormat);
            s.file = utf8(d.sourceFile);
            s.points = d.pointCount;
            s.visible = d.visible;
            s.resident = !d.chunks.empty();
            if (const core::ScanStation* st = m_ctx.stations().stationOfScan(d.datasetId)) {
                s.station = utf8(st->internalId);
                s.selected = m_ctx.selection().stationList().contains(st->internalId);
            }
            out.push_back(std::move(s));
        }
        return out;
    }

    std::vector<pfpy::StationInfo> stations() override
    {
        std::vector<pfpy::StationInfo> out;
        for (const core::ScanStation& st : m_ctx.stations().stations()) {
            pfpy::StationInfo s;
            s.id = utf8(st.internalId);
            s.name = utf8(st.sourceName);
            s.hasPosition = st.hasPosition;
            s.x = st.position.x();
            s.y = st.position.y();
            s.z = st.position.z();
            s.visible = st.visible;
            for (const QString& id : st.scanIds)
                s.scans.push_back(utf8(id));
            out.push_back(std::move(s));
        }
        return out;
    }

    std::vector<pfpy::TargetInfo> targets() override
    {
        std::vector<pfpy::TargetInfo> out;
        for (const core::DetectedTarget& t : m_ctx.targets().targets()) {
            pfpy::TargetInfo r;
            r.id = utf8(t.id);
            r.number = utf8(t.number);
            r.station = utf8(t.stationId);
            r.scan = utf8(t.scanId);
            r.templateId = utf8(t.templateId);
            for (int k = 0; k < 3; ++k)
                r.local[k] = t.local[k];
            const base::Matrix4d m = m_ctx.data().dataset(t.scanId) ? m_ctx.registration().effective(t.scanId) : base::Matrix4d::Identity().eval();
            for (int rIdx = 0; rIdx < 3; ++rIdx)
                r.world[rIdx] = m(rIdx, 0) * t.local[0] + m(rIdx, 1) * t.local[1] + m(rIdx, 2) * t.local[2] + m(rIdx, 3);
            r.score = t.score;
            r.byPoints = t.byPoints;
            r.byCamera = t.byCamera;
            r.manual = t.isManual();
            r.visible = t.visible;
            r.deviation = t.deviationM;
            r.range = t.rangeM;
            out.push_back(std::move(r));
        }
        return out;
    }

    long long chunkCount(const std::string& scanId, std::string* error) override
    {
        const QString id = fromUtf8(scanId);
        const core::PointCloudDataset* d = m_ctx.data().dataset(id);
        if (!d) {
            *error = utf8(QStringLiteral("Scan „%1“ ist unbekannt.").arg(id));
            return -1;
        }
        if (!d->chunks.empty())
            return static_cast<long long>(d->chunks.size());
        if (!d->octree)
            return 0;
        // Octree-Scan: einmal komplett einlesen (blockweise zusammengefasst) und bis zum Ende des Skripts merken.
        if (m_cacheId != id) {
            m_ctx.log(QStringLiteral("Python: Octree von %1 wird eingelesen …").arg(id));
            std::vector<std::shared_ptr<core::PointCloudChunk>> chunks;
            std::string err;
            if (!core::readAllNodes(*d->octree, chunks, nullptr, &err)) {
                *error = err.empty() ? std::string("Octree konnte nicht gelesen werden.") : err;
                return -1;
            }
            m_cache = std::move(chunks);
            m_cacheId = id;
        }
        return static_cast<long long>(m_cache.size());
    }

    bool chunk(const std::string& scanId, size_t index, pfpy::ChunkView& out, std::string* error) override
    {
        const QString id = fromUtf8(scanId);
        const core::PointCloudDataset* d = m_ctx.data().dataset(id);
        if (!d) {
            *error = "Scan unbekannt.";
            return false;
        }
        const std::vector<std::shared_ptr<core::PointCloudChunk>>& list = d->chunks.empty() && m_cacheId == id ? m_cache : d->chunks;
        if (index >= list.size() || !list[index]) {
            *error = "Block nicht vorhanden.";
            return false;
        }
        const core::PointCloudChunk& c = *list[index];
        out.count = c.pointCount();
        out.xyz = c.xyz.data();
        out.rgb = c.rgb.size() == out.count * 3 ? c.rgb.data() : nullptr;
        out.intensity = c.intensity.size() == out.count ? c.intensity.data() : nullptr;
        out.origin[0] = c.origin.x();
        out.origin[1] = c.origin.y();
        out.origin[2] = c.origin.z();
        return true;
    }

    bool matrix(const std::string& scanId, double out[16]) override
    {
        const QString id = fromUtf8(scanId);
        if (!m_ctx.data().dataset(id))
            return false;
        const base::Matrix4d m = m_ctx.registration().effective(id);
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
                out[r * 4 + c] = m(r, c);
        return true;
    }

    bool undoBegin(const std::string& subsystem, const std::string& text) override
    {
        return m_ctx.undo().beginBlock(fromUtf8(subsystem), fromUtf8(text));
    }
    void undoEnd() override { m_ctx.undo().endBlock(); }

    void clearCache()
    {
        m_cache.clear();
        m_cacheId.clear();
    }

private:
    core::ApplicationContext& m_ctx;
    QString m_cacheId;
    std::vector<std::shared_ptr<core::PointCloudChunk>> m_cache;
};

std::unique_ptr<QtHost> g_host;

bool ensureStarted(core::ApplicationContext& ctx, QString* error)
{
    if (pfpy::isInitialized())
        return true;
    g_host = std::make_unique<QtHost>(ctx);
    std::string err;
    QString home = ctx.settings().stringValue(QStringLiteral("python/home"));
#ifdef PF_PYTHON_HOME
    if (home.trimmed().isEmpty() && QDir(QStringLiteral(PF_PYTHON_HOME)).exists())
        home = QStringLiteral(PF_PYTHON_HOME);      // Python-Ordner, mit dem PointForge gebaut wurde
#endif
    if (!pfpy::initialize(g_host.get(), utf8(home.trimmed()), &err)) {
        g_host.reset();
        *error = fromUtf8(err);
        return false;
    }
    ctx.log(QStringLiteral("Python %1 gestartet. Skripte liegen in %2")
                .arg(fromUtf8(pfpy::version()).section(QLatin1Char(' '), 0, 0), QDir::toNativeSeparators(scriptDir())));
    return true;
}

// Fuehrt Code oder eine Datei aus. Befehle des Skripts werden nicht in Makros mitgeschrieben (der py-Aufruf selbst schon).
QString runScript(core::ApplicationContext& ctx, const QString& what, bool isFile)
{
    QString err;
    if (!ensureStarted(ctx, &err))
        return err;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    ctx.commands().enterScript();
    std::string out;
    const bool ok = isFile ? pfpy::runFile(utf8(what), &out) : pfpy::runCode(utf8(what), &out);
    ctx.commands().leaveScript();
    ctx.undo().endBlock();               // falls ein Skript einen Rueckgaengig-Block offen gelassen hat
    QGuiApplication::restoreOverrideCursor();
    if (g_host)
        g_host->clearCache();
    if (!ok)
        return fromUtf8(out);
    if (!out.empty())
        ctx.log(fromUtf8(out));
    return {};
}

}  // namespace

bool PythonModule::initialize(core::ApplicationContext& ctx)
{
    g_ctx = &ctx;
    core::SettingDescriptor d;
    d.key = QStringLiteral("python/home");
    d.category = QStringLiteral("Python");
    d.title = QStringLiteral("Python-Ordner");
    d.tooltip = QStringLiteral("Ordner der Python-Installation (enthält python.exe und Lib). Leer = automatisch suchen "
                               "(Umgebungsvariable PYTHONHOME, dann PATH). NumPy für pf.points() installiert man in dieser "
                               "Python-Installation. Wirkt beim nächsten Start von Python (nach Neustart von PointForge).");
    d.type = core::SettingDescriptor::Type::Path;
    d.defaultValue = QString();
    d.needsRestart = true;
    d.order = 10;
    ctx.settings().add(d);
    return true;
}

void PythonModule::shutdown()
{
    g_host.reset();
    pfpy::shutdown();
    g_ctx = nullptr;
}

void PythonModule::registerCommands(core::CommandRegistry& reg)
{
    using T = CommandParam::Type;
    {
        core::CommandDescriptor c;
        c.id = QStringLiteral("py");
        c.title = QStringLiteral("Python-Ausdruck");
        c.tooltip = QStringLiteral("Führt Python-Code aus, z. B.  py 1+2  oder  py pf.run('select all'). Variablen bleiben erhalten.");
        c.aliases = {QStringLiteral("python")};
        c.access = core::AccessLevel::Scripts;
        c.aiCallable = true;
        c.rawRest = true;
        c.params = {{QStringLiteral("code"), T::Text, QStringLiteral("Python-Code (Rest der Zeile)"), true}};
        c.executeArgs = [](core::ApplicationContext& ctx, const CommandArgs& a) {
            return runScript(ctx, a.value(QStringLiteral("code")).toString(), false);
        };
        reg.registerCommand(std::move(c));
    }
    {
        core::CommandDescriptor c;
        c.id = QStringLiteral("py.run");
        c.title = QStringLiteral("Python-Skript ausführen …");
        c.tooltip = QStringLiteral("Führt eine Python-Datei aus. Ein Name ohne Pfad wird im Skriptordner gesucht (.py wird ergänzt).");
        c.ribbonTab = QStringLiteral("tools");
        c.ribbonGroup = QStringLiteral("Python");
        c.menuPath = QStringLiteral("Werkzeuge/Python-Skript ausführen …");
        c.order = 720;
        c.aliases = {QStringLiteral("pyrun")};
        c.access = core::AccessLevel::Scripts;
        c.aiCallable = true;
        c.params = {{QStringLiteral("file"), T::Text, QStringLiteral("Skriptname oder Dateipfad (.py)"), true}};
        c.execute = [](core::ApplicationContext& ctx) {
            QWidget* parent = ctx.windowHost() ? ctx.windowHost()->dialogParent() : nullptr;
            const QString file = QFileDialog::getOpenFileName(parent, QStringLiteral("Python-Skript ausführen"), scriptDir(),
                                                              QStringLiteral("Python (*.py);;Alle Dateien (*)"));
            if (file.isEmpty())
                return;
            ctx.commands().record(QStringLiteral("py.run ") + core::CommandRegistry::quote(file));
            const QString err = runScript(ctx, file, true);
            if (!err.isEmpty())
                ctx.log(err);
        };
        c.executeArgs = [](core::ApplicationContext& ctx, const CommandArgs& a) {
            const QString path = scriptPath(a.value(QStringLiteral("file")).toString());
            if (!QFileInfo::exists(path))
                return QStringLiteral("Skript nicht gefunden: %1").arg(QDir::toNativeSeparators(path));
            return runScript(ctx, path, true);
        };
        reg.registerCommand(std::move(c));
    }
    {
        core::CommandDescriptor c;
        c.id = QStringLiteral("py.list");
        c.title = QStringLiteral("Python-Skripte auflisten");
        c.tooltip = QStringLiteral("Zeigt die Skripte im Skriptordner");
        c.aliases = {QStringLiteral("scripts")};
        c.execute = [](core::ApplicationContext& ctx) {
            QDir().mkpath(scriptDir());
            const QStringList names = QDir(scriptDir()).entryList({QStringLiteral("*.py")}, QDir::Files, QDir::Name);
            ctx.log(names.isEmpty() ? QStringLiteral("Keine Skripte in %1").arg(QDir::toNativeSeparators(scriptDir()))
                                    : QStringLiteral("Skripte (%1):\n  %2").arg(QDir::toNativeSeparators(scriptDir()), names.join(QStringLiteral("\n  "))));
        };
        reg.registerCommand(std::move(c));
    }
}
