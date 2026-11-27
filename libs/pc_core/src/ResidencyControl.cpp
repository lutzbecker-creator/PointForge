#include <pc/core/ResidencyControl.h>
#include <pc/core/ApplicationContext.h>
#include <pc/core/IWindowHost.h>
#include <pc/core/SettingsRegistry.h>
#include <algorithm>
#include <QLocale>
#include <QMetaObject>
#include <atomic>
#include <chrono>
#include <functional>
#include <thread>

namespace pc::core {

namespace {

ResidencyItem itemOf(const PointCloudDataset& d)
{
    ResidencyItem it;
    it.points = d.octree ? d.octree->pointCount() : d.pointCount;
    it.hasOctree = static_cast<bool>(d.octree);
    it.hasRgb = d.octree ? d.octree->hasRgb() : (!d.chunks.empty() && !d.chunks.front()->rgb.empty());
    it.hasIntensity = d.octree ? d.octree->hasIntensity() : (!d.chunks.empty() && !d.chunks.front()->intensity.empty());
    return it;
}

QString gb(uint64_t bytes)
{
    return QLocale().toString(static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0), 'f', 1);
}

}  // namespace

void registerResidencySettings(SettingsRegistry& reg)
{
    using T = SettingDescriptor::Type;
    SettingDescriptor d;
    d.key = QStringLiteral("memory/mode");
    d.category = QStringLiteral("Daten/Speicher");
    d.title = QStringLiteral("Datenhaltung");
    d.tooltip = QStringLiteral(
        "Automatisch: So viele Scans, wie in das Speicherbudget passen, werden komplett in den Arbeitsspeicher geladen "
        "(sehr flüssige Navigation), der Rest wird nur für den sichtbaren Ausschnitt von der Festplatte nachgeladen.\n"
        "Im Arbeitsspeicher: alles laden (bis 90 % des Rechners).\n"
        "Octree von Festplatte: nichts vorladen; schont den Arbeitsspeicher, die Navigation hängt dann von Festplatte "
        "und Prozessor ab.\n"
        "Das Projekt selbst bleibt immer gleich und lässt sich auf jedem Rechner öffnen.");
    d.type = T::Choice;
    d.choices = {QStringLiteral("Automatisch (nach Arbeitsspeicher)"), QStringLiteral("Immer im Arbeitsspeicher"),
                 QStringLiteral("Immer Octree von der Festplatte")};
    d.defaultValue = 0;
    d.order = 10;
    reg.add(d);

    d = {};
    d.key = QStringLiteral("memory/budgetGB");
    d.category = QStringLiteral("Daten/Speicher");
    d.title = QStringLiteral("Speicherbudget für Punktdaten");
    d.tooltip = QStringLiteral("Wie viel Arbeitsspeicher die Punktdaten im Modus „Automatisch“ belegen dürfen. "
                               "0 = 55 % des Arbeitsspeichers des Rechners. Grafikkarte, Anzeige und Betriebssystem "
                               "brauchen den Rest.");
    d.type = T::Double;
    d.defaultValue = 0.0;
    d.minimum = 0.0; d.maximum = 4096.0; d.decimals = 1;
    d.unit = QStringLiteral("GB");
    d.order = 20;
    reg.add(d);

    d = {};
    d.key = QStringLiteral("memory/backgroundLoad");
    d.category = QStringLiteral("Daten/Speicher");
    d.title = QStringLiteral("Projekt sofort öffnen, Punkte im Hintergrund in den Speicher laden");
    d.tooltip = QStringLiteral(
        "An: Ein Projekt öffnet sich sofort und lässt sich gleich bedienen (die Punkte kommen zunächst aus den Octree-Dateien neben "
        "dem Projekt, das ist der Zwischenspeicher). Gleichzeitig werden die Scans im Hintergrund in den Arbeitsspeicher geladen; "
        "sobald ein Scan dort liegt, wird die Anzeige umgestellt. Der Fortschritt steht in der Statusleiste.\n"
        "Aus: Das Projekt wird erst angezeigt, wenn alles im Arbeitsspeicher liegt (Fortschrittsdialog).");
    d.type = T::Bool;
    d.defaultValue = true;
    d.order = 30;
    reg.add(d);
}

std::vector<bool> residencyPlan(const SettingsRegistry& reg, const std::vector<PointCloudDataset>& ds)
{
    std::vector<ResidencyItem> items;
    items.reserve(ds.size());
    for (const auto& d : ds)
        items.push_back(itemOf(d));
    const int m = reg.intValue(QStringLiteral("memory/mode"));
    const ResidencyMode mode = m == 1 ? ResidencyMode::Memory : m == 2 ? ResidencyMode::Octree : ResidencyMode::Auto;
    return planResidency(items, mode, memoryBudgetBytes(reg.doubleValue(QStringLiteral("memory/budgetGB"))),
                         systemMemoryBytes());
}

void loadResident(std::vector<PointCloudDataset>& ds, const std::vector<bool>& plan, ProgressSink& progress,
                  std::string* error)
{
    uint64_t total = 0, done = 0;
    for (size_t i = 0; i < ds.size(); ++i)
        if (plan[i] && ds[i].octree && !ds[i].resident)
            total += static_cast<uint64_t>(ds[i].octree->pointCount());
    if (total == 0)
        return;
    for (size_t i = 0; i < ds.size(); ++i) {
        if (!plan[i] || !ds[i].octree || ds[i].resident)
            continue;
        std::vector<std::shared_ptr<PointCloudChunk>> chunks;
        if (!readAllNodes(*ds[i].octree, chunks, nullptr, error) || progress.isCancelled())
            return;
        done += static_cast<uint64_t>(ds[i].octree->pointCount());
        ds[i].chunks = std::move(chunks);
        ds[i].resident = true;
        progress.report(static_cast<int>(100 * done / total));
    }
}

void applyResidency(ApplicationContext& ctx)
{
    const auto& all = ctx.data().datasets();
    const std::vector<bool> plan = residencyPlan(ctx.settings(), all);

    struct Job { QString id; std::shared_ptr<OctreeFile> octree; std::vector<std::shared_ptr<PointCloudChunk>> chunks; };
    std::vector<Job> loads;
    std::vector<QString> drops;
    uint64_t total = 0;
    for (size_t i = 0; i < all.size(); ++i) {
        const auto& d = all[i];
        if (!d.octree)
            continue;
        if (plan[i] && !d.resident) {
            loads.push_back({d.datasetId, d.octree, {}});
            total += static_cast<uint64_t>(d.octree->pointCount());
        } else if (!plan[i] && d.resident) {
            drops.push_back(d.datasetId);
        }
    }
    if (loads.empty() && drops.empty())
        return;

    for (const QString& id : drops)
        ctx.data().setResident(id, {});

    if (!loads.empty() && ctx.windowHost()) {
        uint64_t done = 0;
        std::string err;
        ctx.windowHost()->runWithProgress(QStringLiteral("Lade Punktdaten in den Arbeitsspeicher …"),
            [&](ProgressSink& progress) {
                for (Job& j : loads) {
                    if (!readAllNodes(*j.octree, j.chunks, nullptr, &err) || progress.isCancelled()) {
                        j.chunks.clear();
                        return;
                    }
                    done += static_cast<uint64_t>(j.octree->pointCount());
                    progress.report(static_cast<int>(100 * done / std::max<uint64_t>(1, total)));
                }
            });
        for (Job& j : loads)
            if (!j.chunks.empty())
                ctx.data().setResident(j.id, std::move(j.chunks));
    }

    if (ctx.windowHost()) {
        uint64_t resident = 0;
        int nRes = 0, nLod = 0;
        for (const auto& d : ctx.data().datasets()) {
            if (d.resident) { ++nRes; resident += residentBytes(itemOf(d)); }
            else if (d.octree) ++nLod;
        }
        ctx.windowHost()->showStatusMessage(
            QStringLiteral("Datenhaltung: %1 Scans im Arbeitsspeicher (%2 GB), %3 als Octree von der Festplatte.")
                .arg(nRes).arg(gb(resident)).arg(nLod));
    }
}

namespace {

struct FlagSink : ProgressSink {
    const std::atomic<bool>* cancel = nullptr;
    std::function<void(int)> onReport;
    void report(int percent) override { if (onReport) onReport(percent); }
    bool isCancelled() const override { return cancel && cancel->load(); }
};

std::shared_ptr<std::atomic<bool>>& currentCancel()
{
    static std::shared_ptr<std::atomic<bool>> c;
    return c;
}

void showResidencySummary(ApplicationContext& ctx)
{
    uint64_t resident = 0;
    int nRes = 0, nLod = 0;
    for (const auto& d : ctx.data().datasets()) {
        if (d.resident) { ++nRes; resident += residentBytes(itemOf(d)); }
        else if (d.octree) ++nLod;
    }
    ctx.log(
        QStringLiteral("Datenhaltung: %1 Scans im Arbeitsspeicher (%2 GB), %3 als Octree von der Festplatte.")
            .arg(nRes).arg(gb(resident)).arg(nLod));
}

}  // namespace

void applyResidencyInBackground(ApplicationContext& ctx)
{
    static bool connected = false;
    if (!connected) {                        // Projektwechsel: laufendes Vorladen abbrechen
        connected = true;
        DataManager* dmc = &ctx.data();
        QObject::connect(dmc, &DataManager::datasetsReset, dmc, [dmc] {
            if (currentCancel())
                currentCancel()->store(true);
            emit dmc->residencyProgress(-1);
        });
    }
    if (currentCancel())
        currentCancel()->store(true);          // ein frueherer Auftrag ist ueberholt
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    currentCancel() = cancel;

    const auto& all = ctx.data().datasets();
    const std::vector<bool> plan = residencyPlan(ctx.settings(), all);
    struct Job { QString id; std::shared_ptr<OctreeFile> octree; };
    std::vector<Job> jobs;
    std::vector<QString> drops;
    uint64_t total = 0;
    for (size_t i = 0; i < all.size(); ++i) {
        const auto& d = all[i];
        if (!d.octree)
            continue;
        if (plan[i] && !d.resident) {
            jobs.push_back({d.datasetId, d.octree});
            total += static_cast<uint64_t>(std::max<int64_t>(1, d.octree->pointCount()));
        } else if (!plan[i] && d.resident) {
            drops.push_back(d.datasetId);
        }
    }
    for (const QString& id : drops)
        ctx.data().setResident(id, {});
    if (jobs.empty()) {
        emit ctx.data().residencyProgress(-1);
        showResidencySummary(ctx);
        return;
    }

    DataManager* dm = &ctx.data();
    ApplicationContext* pctx = &ctx;
    emit dm->residencyProgress(0);
    std::thread([dm, pctx, jobs, total, cancel] {
        struct Result { QString id; std::shared_ptr<OctreeFile> octree; std::vector<std::shared_ptr<PointCloudChunk>> chunks; };
        auto pending = std::make_shared<std::vector<Result>>();
        uint64_t done = 0;
        auto lastMsg = std::chrono::steady_clock::now();
        auto lastApply = lastMsg;
        auto finishCancelled = [&] {
            QMetaObject::invokeMethod(dm, [dm, cancel] { if (currentCancel() == cancel) emit dm->residencyProgress(-1); }, Qt::QueuedConnection);
        };
        // Fertige Scans in die Anzeige uebernehmen (GUI-Thread). Nicht nach jedem Scan, sonst bricht jeder Neuaufbau der Szene
        // den vorherigen ab (bei vielen Scans nie fertig): hoechstens alle 30 s einmal, am Ende der Rest.
        auto applyPending = [&](bool last) {
            auto batch = std::make_shared<std::vector<Result>>(std::move(*pending));
            pending->clear();
            QMetaObject::invokeMethod(dm, [dm, pctx, cancel, batch, last] {
                if (cancel->load())
                    return;
                for (auto& r : *batch) {
                    const PointCloudDataset* d = dm->dataset(r.id);
                    if (d && d->octree == r.octree && !d->resident)
                        dm->setResident(r.id, std::move(r.chunks));
                }
                if (last) {
                    emit dm->residencyProgress(-1);
                    showResidencySummary(*pctx);
                }
            }, Qt::QueuedConnection);
            lastApply = std::chrono::steady_clock::now();
        };
        for (const Job& j : jobs) {
            if (cancel->load()) { finishCancelled(); return; }
            const uint64_t jobPoints = static_cast<uint64_t>(std::max<int64_t>(1, j.octree->pointCount()));
            Result r;
            r.id = j.id;
            r.octree = j.octree;
            std::string err;
            // eigener Dateizugriff: die Anzeige (LOD) wartet nicht auf diesen Thread
            std::shared_ptr<OctreeFile> reader = j.octree->openReader(&err);
            if (!reader)
                reader = j.octree;
            FlagSink sink;
            sink.cancel = cancel.get();
            sink.onReport = [&](int pct) {
                const auto now = std::chrono::steady_clock::now();
                if (now - lastMsg < std::chrono::milliseconds(500))
                    return;
                lastMsg = now;
                const int allPct = static_cast<int>(100 * (done + jobPoints * static_cast<uint64_t>(pct) / 100) / total);
                QMetaObject::invokeMethod(dm, [dm, cancel, allPct] { if (!cancel->load()) emit dm->residencyProgress(std::min(allPct, 99)); }, Qt::QueuedConnection);
            };
            if (!readAllNodes(*reader, r.chunks, &sink, &err) || cancel->load()) {
                finishCancelled();              // Fehler/Abbruch: der Rest bleibt ein Octree
                return;
            }
            done += jobPoints;
            pending->push_back(std::move(r));
            const bool lastJob = (&j == &jobs.back());
            if (lastJob)
                applyPending(true);
            else if (std::chrono::steady_clock::now() - lastApply >= std::chrono::seconds(30))
                applyPending(false);
        }
    }).detach();
}

}  // namespace pc::core
