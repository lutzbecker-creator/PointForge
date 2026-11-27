#include "PointEditCommands.h"
#include <pc/core/ApplicationContext.h>
#include <pc/core/Classification.h>
#include <pc/core/ClassificationRun.h>
#include <pc/core/PointEdit.h>
#include <pc/core/ResidencyControl.h>
#include <QFileInfo>
#include <QInputDialog>
#include <QLocale>
#include <QMessageBox>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>
#include <array>
#include <exception>
#include <filesystem>
#include <memory>

using namespace pc;

namespace {

using core::CommandArgs;
using core::CommandParam;

QWidget* dialogParent(core::ApplicationContext& ctx)
{
    return ctx.windowHost() ? ctx.windowHost()->dialogParent() : nullptr;
}

QString scanName(const core::PointCloudDataset& ds)
{
    if (!ds.displayName.isEmpty())
        return ds.displayName;
    return ds.sourceFile.isEmpty() ? ds.datasetId : QFileInfo(ds.sourceFile).fileName();
}

QStringList selectedScans(const core::ApplicationContext& ctx)
{
    QStringList out;
    for (const QString& sid : ctx.selection().stationList())
        if (const core::ScanStation* st = ctx.stations().station(sid))
            for (const QString& id : st->scanIds)
                if (!out.contains(id))
                    out << id;
    return out;
}

QStringList allScans(const core::ApplicationContext& ctx)
{
    QStringList out;
    for (const auto& ds : ctx.data().datasets())
        out << ds.datasetId;
    return out;
}

// "sel"/leer = gewaehlte Scans (ohne Auswahl alle), "all", sonst Liste "D0001,D0002" oder Namen.
QStringList resolveScans(const core::ApplicationContext& ctx, const QString& text, QString& err)
{
    const QString t = text.trimmed();
    if (t.isEmpty() || t.compare(QStringLiteral("sel"), Qt::CaseInsensitive) == 0) {
        const QStringList sel = selectedScans(ctx);
        return sel.isEmpty() ? allScans(ctx) : sel;
    }
    if (t.compare(QStringLiteral("all"), Qt::CaseInsensitive) == 0 || t.compare(QStringLiteral("alle"), Qt::CaseInsensitive) == 0)
        return allScans(ctx);
    QStringList out;
    for (const QString& part : t.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString p = part.trimmed();
        QString found;
        for (const auto& ds : ctx.data().datasets())
            if (ds.datasetId.compare(p, Qt::CaseInsensitive) == 0 || scanName(ds).compare(p, Qt::CaseInsensitive) == 0) {
                found = ds.datasetId;
                break;
            }
        if (found.isEmpty()) {
            err = QStringLiteral("Scan „%1“ nicht gefunden.").arg(p);
            return {};
        }
        out << found;
    }
    return out;
}

QString countText(uint64_t n)
{
    return QLocale().toString(static_cast<qulonglong>(n));
}

// Die Markierungen liegen neben der Octree-Datei: Scans nur im Speicher werden zuerst in Octrees umgewandelt.
// false = abgebrochen oder fehlgeschlagen (err gesetzt, wenn fehlgeschlagen).
bool ensureOctrees(core::ApplicationContext& ctx, const QStringList& ids, bool interactive, QString& err)
{
    auto missing = [&] {
        for (const QString& id : ids) {
            const auto* ds = ctx.data().dataset(id);
            if (ds && !ds->octree && ds->pointCount > 0)
                return true;
        }
        return false;
    };
    if (!missing())
        return true;
    if (interactive) {
        const auto answer = QMessageBox::question(
            dialogParent(ctx), QStringLiteral("Punkte bearbeiten"),
            QStringLiteral("Einige Scans liegen nur im Arbeitsspeicher. Löschmarkierungen und Klassen werden neben der Octree-Datei "
                           "eines Scans gespeichert; deshalb werden diese Scans zuerst in Octrees umgewandelt (wie bei „Für "
                           "schwächere Rechner vorbereiten“). Fortfahren?"));
        if (answer != QMessageBox::Yes)
            return false;
    }
    ctx.commands().execute(QStringLiteral("project.convert"), ctx);
    if (missing()) {
        err = QStringLiteral("Die Scans konnten nicht in Octrees umgewandelt werden.");
        return false;
    }
    return true;
}

struct EditSummary {
    uint64_t changed = 0;
    uint64_t selected = 0;
    int scansChanged = 0;
    bool cancelled = false;
    std::vector<std::pair<QString, uint64_t>> perScan;     // je Scan: Zahl der geaenderten Punkte
};

// Fuehrt eine Bearbeitung auf den Scans ids aus (Hintergrund mit Fortschritt) und uebernimmt das Ergebnis.
// Rueckgabe: Fehlertext (leer = in Ordnung, auch bei Abbruch).
QString runEdit(core::ApplicationContext& ctx, const QStringList& ids, const core::EditParams& params, const QString& title,
                EditSummary& sum)
{
    if (!ctx.windowHost())
        return QStringLiteral("Kein Fenster für den Fortschritt.");
    struct Job { QString id; std::shared_ptr<core::OctreeFile> octree; };
    std::vector<Job> jobs;
    for (const QString& id : ids) {
        const auto* ds = ctx.data().dataset(id);
        if (ds && ds->octree && ds->pointCount > 0)
            jobs.push_back({id, ds->octree});
    }
    if (jobs.empty())
        return QStringLiteral("Die gewählten Scans enthalten keine Punkte.");

    std::vector<std::array<double, 16>> toWorld;
    std::vector<std::vector<std::shared_ptr<core::PointCloudChunk>>> chunkSets;
    for (const auto& j : jobs) {
        const base::Matrix4d T = ctx.transforms().get(j.id);
        std::array<double, 16> m{};
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
                m[static_cast<size_t>(r * 4 + c)] = T(r, c);
        toWorld.push_back(m);
        const auto* ds = ctx.data().dataset(j.id);
        chunkSets.push_back(ds ? ds->chunks : std::vector<std::shared_ptr<core::PointCloudChunk>>{});
    }

    QString error;
    std::vector<core::EditStats> stats;
    std::vector<std::vector<std::vector<uint8_t>>> resident(jobs.size());
    std::vector<bool> changed(jobs.size(), false);
    auto session = ctx.windowHost()->beginProgress(title, 1);
    session->beginItem(0, jobs.size() == 1 ? title : QStringLiteral("%1 (%2 Scans)").arg(title).arg(jobs.size()));
    const bool ok = session->run([&](core::ProgressSink& progress) {
        try {
            std::string e;
            std::vector<std::shared_ptr<core::OctreeFile>> readers;
            std::vector<core::ClassifyInput> inputs;
            for (size_t i = 0; i < jobs.size(); ++i) {
                auto reader = jobs[i].octree->openReader(&e);
                if (!reader) {
                    error = QString::fromStdString(e);
                    return;
                }
                readers.push_back(reader);
                core::ClassifyInput in;
                in.reader = reader.get();
                in.target = jobs[i].octree.get();
                in.toWorld = toWorld[i];
                inputs.push_back(in);
            }
            if (!core::editOctrees(inputs, params, &progress, &stats, &e)) {
                if (!progress.isCancelled())
                    error = QString::fromStdString(e);
                return;
            }
            for (size_t i = 0; i < jobs.size(); ++i) {
                if (stats[i].changed == 0)
                    continue;
                changed[i] = true;
                if (!chunkSets[i].empty() && !core::distributeClasses(*jobs[i].octree, chunkSets[i], resident[i]))
                    error = QStringLiteral("Markierungen konnten nicht in den Speicher übernommen werden.");
            }
        } catch (const std::exception& ex) {
            error = QStringLiteral("Fehler: %1").arg(QString::fromUtf8(ex.what()));
        }
    });
    session.reset();
    sum.cancelled = !ok;
    if (!error.isEmpty())
        return error;
    if (stats.size() != jobs.size())
        return {};
    for (size_t i = 0; i < jobs.size(); ++i) {
        sum.perScan.push_back({jobs[i].id, stats[i].changed});
        sum.changed += stats[i].changed;
        sum.selected += stats[i].selected;
        if (!changed[i])
            continue;
        ++sum.scansChanged;
        if (const auto* ds = ctx.data().dataset(jobs[i].id))
            for (size_t k = 0; k < ds->chunks.size() && k < resident[i].size(); ++k)
                ds->chunks[k]->classId = std::move(resident[i][k]);
        emit ctx.data().datasetClassesChanged(jobs[i].id);
    }
    return {};
}

// Papierkorb wirklich leeren: der Octree jedes Scans wird ohne die gelöschten Punkte neu aufgebaut (Klassen bleiben).
QString purgeTrash(core::ApplicationContext& ctx, const QStringList& ids)
{
    if (!ctx.windowHost())
        return QStringLiteral("Kein Fenster für den Fortschritt.");
    struct Job { QString id, name; std::shared_ptr<core::OctreeFile> octree; std::shared_ptr<core::OctreeFile> result; uint64_t removed = 0; QString error; };
    std::vector<Job> jobs;
    for (const QString& id : ids) {
        const auto* ds = ctx.data().dataset(id);
        if (!ds || !ds->octree)
            continue;
        uint64_t tr = 0, pu = 0;
        ds->octree->classByteCounts(tr, pu);
        if (tr + pu > 0)
            jobs.push_back({id, scanName(*ds), ds->octree, nullptr, 0, {}});
    }
    if (jobs.empty())
        return {};
    // Ablage und Octree-Parameter wie beim Import
    const auto& st = ctx.settings();
    QString dir = st.stringValue(QStringLiteral("files/cacheDir"));
    if (dir.isEmpty())
        dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/PointForge/cache");
    core::OctreeParams prm;
    prm.leafPoints = static_cast<uint32_t>(st.intValue(QStringLiteral("import/octreeLeafPoints")));
    prm.gridSize = st.intValue(QStringLiteral("import/octreeGrid"));
    const std::filesystem::path cache(dir.toStdWString());
    std::error_code ec;
    std::filesystem::create_directories(cache, ec);

    bool cancelled = false;
    {
        auto session = ctx.windowHost()->beginProgress(QStringLiteral("Papierkorb leeren …"), static_cast<int>(jobs.size()));
        for (size_t i = 0; i < jobs.size() && !cancelled; ++i) {
            session->beginItem(static_cast<int>(i), QStringLiteral("Scan %1 von %2: %3").arg(i + 1).arg(jobs.size()).arg(jobs[i].name));
            const bool ok = session->run([&](core::ProgressSink& progress) {
                try {
                    std::string e;
                    auto reader = jobs[i].octree->openReader(&e);
                    if (!reader) {
                        jobs[i].error = QString::fromStdString(e);
                        return;
                    }
                    const auto file = cache / (QStringLiteral("pf_%1.pfo").arg(QUuid::createUuid().toString(QUuid::Id128)).toStdWString());
                    jobs[i].result = core::compactOctree(*reader, file, prm, &progress, &jobs[i].removed, &e);
                    if (!jobs[i].result && !progress.isCancelled())
                        jobs[i].error = QString::fromStdString(e);
                } catch (const std::exception& ex) {
                    jobs[i].error = QStringLiteral("Fehler: %1 (zu wenig Arbeitsspeicher?)").arg(QString::fromUtf8(ex.what()));
                }
            });
            if (!ok)
                cancelled = true;
        }
    }
    QString firstError;
    uint64_t removed = 0;
    int n = 0;
    for (auto& j : jobs) {
        if (!j.error.isEmpty() && firstError.isEmpty())
            firstError = QStringLiteral("%1: %2").arg(j.name, j.error);
        if (!j.result)
            continue;
        const qint64 points = static_cast<qint64>(j.result->pointCount());
        if (ctx.data().replacePoints(j.id, {}, std::move(j.result), points)) {
            removed += j.removed;
            ++n;
        }
    }
    if (n > 0) {
        core::applyResidency(ctx);          // Speicherkopie neu aufbauen, wenn die Einstellung es verlangt
        ctx.log(QStringLiteral("Papierkorb geleert: %1 Punkte aus %2 Scan(s) entfernt.").arg(countText(removed)).arg(n));
        if (ctx.windowHost())
            ctx.windowHost()->showStatusMessage(QStringLiteral("Papierkorb geleert: %1 Punkte endgültig entfernt (%2 Scan(s) neu aufgebaut).").arg(countText(removed)).arg(n));
    }
    return firstError;
}

void status(core::ApplicationContext& ctx, const QString& text)
{
    ctx.log(text);
    if (ctx.windowHost())
        ctx.windowHost()->showStatusMessage(text);
}

// Gewaehlte Punkte in den Papierkorb (Trash) bzw. Klasse zuweisen (SetClass). Alle Scans werden geprueft; Knoten, die das
// Volumen nicht beruehren, werden nicht gelesen.
QString editSelection(core::ApplicationContext& ctx, core::EditOp op, uint8_t classId, bool interactive)
{
    if (ctx.pointSelection().empty())
        return QStringLiteral("Keine Punkte gewählt. Zuerst „Punkte per Fenster wählen“ oder „per Quader wählen“.");
    const QStringList ids = allScans(ctx);
    QString err;
    if (!ensureOctrees(ctx, ids, interactive, err))
        return err;
    core::EditParams p;
    p.op = op;
    p.classId = classId;
    p.volumes = ctx.pointSelection().volumes();
    EditSummary sum;
    err = runEdit(ctx, ids, p, op == core::EditOp::Trash ? QStringLiteral("Punkte löschen …") : QStringLiteral("Klasse zuweisen …"), sum);
    if (!err.isEmpty() || sum.cancelled)
        return err;
    if (op == core::EditOp::Trash) {
        // Einen Loeschvorgang im Papierkorb anlegen: je betroffenem Scan die Punktzahl und das Auswahlvolumen in Dateikoordinaten
        std::vector<core::TrashScanPart> parts;
        for (const auto& [scanId, n] : sum.perScan) {
            if (n == 0)
                continue;
            const base::Matrix4d T = ctx.transforms().get(scanId);
            std::array<double, 16> m{};
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c)
                    m[static_cast<size_t>(r * 4 + c)] = T(r, c);
            core::TrashScanPart part;
            part.scanId = scanId;
            part.count = n;
            for (const auto& v : p.volumes)
                part.volumes.push_back(core::volumeToLocal(v, m));
            parts.push_back(std::move(part));
        }
        const QString delId = ctx.trashLog().add(std::move(parts));
        const core::TrashDeletion* del = ctx.trashLog().find(delId);
        status(ctx, QStringLiteral("%1 Punkte in den Papierkorb gelegt als „%2“ (Projektbrowser > Papierkorb: wiederherstellen oder endgültig löschen).")
                        .arg(countText(sum.changed), del ? del->name : QStringLiteral("Löschvorgang")));
        ctx.pointSelection().clear();
    } else {
        status(ctx, QStringLiteral("Klasse „%1“ für %2 Punkte gesetzt.").arg(QString::fromStdString(core::classNameUtf8(classId)), countText(sum.changed)));
    }
    return {};
}

QString trashOp(core::ApplicationContext& ctx, const QString& scans, core::EditOp op, bool interactive)
{
    QString err;
    const QStringList ids = resolveScans(ctx, scans, err);
    if (!err.isEmpty())
        return err;
    uint64_t total = 0;
    QStringList withTrash;
    for (const QString& id : ids) {
        const auto* ds = ctx.data().dataset(id);
        if (!ds || !ds->octree)
            continue;
        uint64_t tr = 0, pu = 0;
        ds->octree->classByteCounts(tr, pu);
        if (tr > 0) {
            total += tr;
            withTrash << id;
        }
    }
    if (withTrash.isEmpty())
        return interactive ? QStringLiteral("Der Papierkorb ist leer.") : QString();
    if (op == core::EditOp::Purge && interactive) {
        const auto a = QMessageBox::warning(dialogParent(ctx), QStringLiteral("Papierkorb leeren"),
                                            QStringLiteral("%1 Punkte endgültig löschen? Der Octree der Scans wird dazu neu aufgebaut (das dauert bei großen "
                                                           "Scans einige Minuten). Zurück kommen sie danach nur über „Originaldaten neu laden“.").arg(countText(total)),
                                            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
        if (a != QMessageBox::Yes)
            return {};
    }
    // Nach dem Vorgang aus dem Protokoll der Loeschvorgaenge streichen, was im Papierkorb nicht mehr liegt
    auto pruneLog = [&ctx, &withTrash] {
        for (const QString& id : withTrash) {
            const auto* ds = ctx.data().dataset(id);
            uint64_t tr = 0, pu = 0;
            if (ds && ds->octree)
                ds->octree->classByteCounts(tr, pu);
            if (tr == 0)
                ctx.trashLog().removeScan(id);
        }
    };
    if (op == core::EditOp::Purge) {
        const QString perr = purgeTrash(ctx, withTrash);
        pruneLog();
        return perr;
    }
    core::EditParams p;
    p.op = op;
    EditSummary sum;
    err = runEdit(ctx, withTrash, p, op == core::EditOp::Restore ? QStringLiteral("Punkte wiederherstellen …") : QStringLiteral("Papierkorb leeren …"), sum);
    pruneLog();
    if (!err.isEmpty() || sum.cancelled)
        return err;
    status(ctx, QStringLiteral("%1 Punkte wiederhergestellt.").arg(countText(sum.changed)));
    return {};
}

// Einen Loeschvorgang (oder nur seinen Teil in einem Scan) wiederherstellen: Die Punkte, die damals von der Auswahl erfasst wurden und
// noch im Papierkorb liegen, kommen zurueck. Punkte, die schon ein frueherer Vorgang in den Papierkorb gelegt hat, bleiben dort.
QString restoreDeletion(core::ApplicationContext& ctx, const QString& deletionId, const QString& scanId)
{
    const core::TrashDeletion* del = ctx.trashLog().find(deletionId);
    if (!del)
        return QStringLiteral("Der Löschvorgang ist nicht (mehr) vorhanden.");
    const std::vector<core::TrashScanPart> parts = del->parts;       // Kopie: das Protokoll wird waehrenddessen veraendert
    const QString name = del->name;
    uint64_t total = 0;
    bool any = false;
    for (const core::TrashScanPart& part : parts) {
        if (!scanId.isEmpty() && part.scanId != scanId)
            continue;
        any = true;
        const auto* ds = ctx.data().dataset(part.scanId);
        if (!ds || !ds->octree) {
            ctx.trashLog().removePart(deletionId, part.scanId);      // Scan gibt es nicht mehr
            continue;
        }
        core::EditParams p;
        p.op = core::EditOp::Restore;
        p.volumes = part.volumes;
        p.exclude = ctx.trashLog().earlierVolumes(deletionId, part.scanId);
        p.volumesAreLocal = true;
        EditSummary sum;
        const QString err = runEdit(ctx, {part.scanId}, p, QStringLiteral("Punkte wiederherstellen …"), sum);
        if (!err.isEmpty())
            return err;
        if (sum.cancelled)
            return {};
        total += sum.changed;
        ctx.trashLog().removePart(deletionId, part.scanId);
    }
    if (!any)
        return QStringLiteral("Der Scan gehört nicht zu diesem Löschvorgang.");
    status(ctx, QStringLiteral("%1: %2 Punkte wiederhergestellt.").arg(name, countText(total)));
    return {};
}

// Nur die Punkte eines Scans wiederherstellen, die zu keinem protokollierten Loeschvorgang gehoeren ("Ohne Zuordnung").
QString restoreUnassigned(core::ApplicationContext& ctx, const QString& scanId)
{
    const auto* ds = ctx.data().dataset(scanId);
    if (!ds || !ds->octree)
        return QStringLiteral("Der Scan ist nicht vorhanden.");
    core::EditParams p;
    p.op = core::EditOp::Restore;
    p.volumesAreLocal = true;
    for (const auto& d : ctx.trashLog().deletions())
        for (const auto& part : d.parts)
            if (part.scanId == scanId)
                p.exclude.insert(p.exclude.end(), part.volumes.begin(), part.volumes.end());
    EditSummary sum;
    const QString err = runEdit(ctx, {scanId}, p, QStringLiteral("Punkte wiederherstellen …"), sum);
    if (!err.isEmpty() || sum.cancelled)
        return err;
    status(ctx, QStringLiteral("%1 Punkte ohne Zuordnung wiederhergestellt.").arg(countText(sum.changed)));
    return {};
}

// Klasse aus Zahl oder Name.
bool parseClass(const QString& text, uint8_t& id)
{
    bool ok = false;
    const int n = text.trimmed().toInt(&ok);
    if (ok && n >= 0 && n < 127) {
        id = static_cast<uint8_t>(n);
        return true;
    }
    for (uint8_t c : core::standardClasses())
        if (QString::fromStdString(core::classNameUtf8(c)).compare(text.trimmed(), Qt::CaseInsensitive) == 0) {
            id = c;
            return true;
        }
    static const std::pair<const char*, uint8_t> alias[] = {{"boden", 2}, {"ground", 2}, {"bauten", 6}, {"building", 6}, {"vegetation", 5},
                                                              {"ueberirdisch", 64}, {"elevated", 64}, {"unklassifiziert", 0}};
    for (const auto& a : alias)
        if (text.trimmed().compare(QString::fromLatin1(a.first), Qt::CaseInsensitive) == 0) {
            id = a.second;
            return true;
        }
    return false;
}

}  // namespace

void registerPointEditCommands(core::CommandRegistry& reg)
{
    const auto hasData = [](const core::ApplicationContext& ctx) { return !ctx.data().datasets().empty(); };
    const auto hasSel = [](const core::ApplicationContext& ctx) { return !ctx.pointSelection().empty(); };
    const auto hasTrash = [](const core::ApplicationContext& ctx) {
        for (const auto& ds : ctx.data().datasets())
            if (ds.octree) {
                uint64_t tr = 0, pu = 0;
                ds.octree->classByteCounts(tr, pu);
                if (tr > 0)
                    return true;
            }
        return false;
    };

    {
        core::CommandDescriptor cmd;
        cmd.order = 4;
        cmd.id = QStringLiteral("points.delete");
        cmd.title = QStringLiteral("Auswahl löschen");
        cmd.tooltip = QStringLiteral("Legt die gewählten Punkte in den Papierkorb (Projektbrowser). Dort lassen sie sich wiederherstellen "
                                     "oder endgültig löschen.");
        cmd.ribbonTab = QStringLiteral("points");
        cmd.ribbonGroup = QStringLiteral("Auswahl");
        cmd.menuPath = QStringLiteral("Punkte/Auswahl/Löschen");
        cmd.aliases = {QStringLiteral("punkte loeschen"), QStringLiteral("delete points")};
        cmd.aiCallable = true;
        cmd.access = core::AccessLevel::Points;
        cmd.isEnabled = hasSel;
        cmd.execute = [](core::ApplicationContext& ctx) {
            const QString err = editSelection(ctx, core::EditOp::Trash, 0, true);
            if (!err.isEmpty())
                QMessageBox::warning(dialogParent(ctx), QStringLiteral("Auswahl löschen"), err);
        };
        cmd.executeArgs = [](core::ApplicationContext& ctx, const CommandArgs&) { return editSelection(ctx, core::EditOp::Trash, 0, false); };
        reg.registerCommand(std::move(cmd));
    }
    {
        core::CommandDescriptor cmd;
        cmd.order = 5;
        cmd.id = QStringLiteral("points.setclass");
        cmd.title = QStringLiteral("Klasse zuweisen …");
        cmd.tooltip = QStringLiteral("Setzt die Klasse der gewählten Punkte (Boden, Bauten, Vegetation, Überirdisch, nicht klassifiziert), "
                                     "z. B. um das Ergebnis der Klassifizierung von Hand zu korrigieren.");
        cmd.ribbonTab = QStringLiteral("points");
        cmd.ribbonGroup = QStringLiteral("Auswahl");
        cmd.menuPath = QStringLiteral("Punkte/Auswahl/Klasse zuweisen …");
        cmd.aliases = {QStringLiteral("klasse zuweisen"), QStringLiteral("set class")};
        cmd.aiCallable = true;
        cmd.access = core::AccessLevel::Points;
        cmd.params = {{QStringLiteral("class"), CommandParam::Type::Text, QStringLiteral("Klasse: Name (Boden, Bauten, Vegetation, Überirdisch, unklassifiziert) oder Nummer (2, 6, 5, 64, 0)"), true}};
        cmd.isEnabled = hasSel;
        cmd.execute = [](core::ApplicationContext& ctx) {
            QStringList names;
            std::vector<uint8_t> ids;
            for (uint8_t c : core::standardClasses()) {
                names << QString::fromStdString(core::classNameUtf8(c));
                ids.push_back(c);
            }
            bool ok = false;
            const QString pick = QInputDialog::getItem(dialogParent(ctx), QStringLiteral("Klasse zuweisen"),
                                                       QStringLiteral("Klasse für die gewählten Punkte:"), names, 0, false, &ok);
            if (!ok)
                return;
            const int idx = names.indexOf(pick);
            if (idx < 0)
                return;
            const QString err = editSelection(ctx, core::EditOp::SetClass, ids[static_cast<size_t>(idx)], true);
            if (!err.isEmpty())
                QMessageBox::warning(dialogParent(ctx), QStringLiteral("Klasse zuweisen"), err);
        };
        cmd.executeArgs = [](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
            uint8_t id = 0;
            if (!parseClass(a.value(QStringLiteral("class")).toString(), id))
                return QStringLiteral("Klasse unbekannt.");
            return editSelection(ctx, core::EditOp::SetClass, id, false);
        };
        reg.registerCommand(std::move(cmd));
    }
    {
        core::CommandDescriptor cmd;
        cmd.order = 6;
        cmd.id = QStringLiteral("points.trash.restore");
        cmd.title = QStringLiteral("Papierkorb wiederherstellen");
        cmd.tooltip = QStringLiteral("Holt alle gelöschten Punkte der gewählten Scans (ohne Auswahl: aller Scans) aus dem Papierkorb zurück.");
        cmd.ribbonTab = QStringLiteral("points");
        cmd.ribbonGroup = QStringLiteral("Papierkorb");
        cmd.menuPath = QStringLiteral("Punkte/Papierkorb/Wiederherstellen");
        cmd.aliases = {QStringLiteral("papierkorb wiederherstellen")};
        cmd.aiCallable = true;
        cmd.access = core::AccessLevel::Points;
        cmd.params = {{QStringLiteral("scans"), CommandParam::Type::Text, QStringLiteral("sel (Standard), all oder Liste D0001,D0002"), false},
                      {QStringLiteral("unassigned"), CommandParam::Type::Text, QStringLiteral("Nur die nicht zugeordneten Punkte dieses Scans wiederherstellen (Datensatz-Id)"), false},
                      {QStringLiteral("deletion"), CommandParam::Type::Text, QStringLiteral("Nur diesen Löschvorgang wiederherstellen, z. B. del3 (siehe Projektbrowser > Papierkorb)"), false}};
        cmd.isEnabled = hasTrash;
        cmd.execute = [](core::ApplicationContext& ctx) {
            const QString err = trashOp(ctx, {}, core::EditOp::Restore, true);
            if (!err.isEmpty())
                QMessageBox::warning(dialogParent(ctx), QStringLiteral("Papierkorb"), err);
        };
        cmd.executeArgs = [](core::ApplicationContext& ctx, const CommandArgs& a) {
            const QString un = a.value(QStringLiteral("unassigned")).toString();
            if (!un.isEmpty())
                return restoreUnassigned(ctx, un);
            const QString del = a.value(QStringLiteral("deletion")).toString();
            if (!del.isEmpty())
                return restoreDeletion(ctx, del, a.value(QStringLiteral("scan")).toString());
            return trashOp(ctx, a.value(QStringLiteral("scans")).toString(), core::EditOp::Restore, false);
        };
        reg.registerCommand(std::move(cmd));
    }
    {
        core::CommandDescriptor cmd;
        cmd.order = 7;
        cmd.id = QStringLiteral("points.trash.empty");
        cmd.title = QStringLiteral("Papierkorb leeren");
        cmd.tooltip = QStringLiteral("Löscht die Punkte im Papierkorb der gewählten Scans (ohne Auswahl: aller Scans) endgültig: der Octree "
                                     "wird ohne diese Punkte neu aufgebaut. Zurück kommen sie nur über „Originaldaten neu laden“.");
        cmd.ribbonTab = QStringLiteral("points");
        cmd.ribbonGroup = QStringLiteral("Papierkorb");
        cmd.menuPath = QStringLiteral("Punkte/Papierkorb/Leeren");
        cmd.aliases = {QStringLiteral("papierkorb leeren")};
        cmd.aiCallable = true;
        cmd.access = core::AccessLevel::Points;
        cmd.params = {{QStringLiteral("scans"), CommandParam::Type::Text, QStringLiteral("sel (Standard), all oder Liste D0001,D0002"), false}};
        cmd.isEnabled = hasTrash;
        cmd.execute = [](core::ApplicationContext& ctx) {
            const QString err = trashOp(ctx, {}, core::EditOp::Purge, true);
            if (!err.isEmpty())
                QMessageBox::warning(dialogParent(ctx), QStringLiteral("Papierkorb"), err);
        };
        cmd.executeArgs = [](core::ApplicationContext& ctx, const CommandArgs& a) { return trashOp(ctx, a.value(QStringLiteral("scans")).toString(), core::EditOp::Purge, false); };
        reg.registerCommand(std::move(cmd));
    }
    (void)hasData;
}

namespace pf_pointedit {
// Fuer "Klassifizierung loeschen": loescht die Klassen, laesst aber Papierkorb-Markierungen stehen. Rueckgabe: true, wenn
// die Zusatzdatei bleiben muss (es gibt Papierkorb-Punkte); dann wurden die Klassen auf 0 gesetzt.
QString clearClassesKeepingTrash(pc::core::ApplicationContext& ctx, const QStringList& ids, bool& handled)
{
    handled = false;
    QStringList withTrash;
    for (const QString& id : ids) {
        const auto* ds = ctx.data().dataset(id);
        if (!ds || !ds->octree || !ds->octree->hasClasses())
            continue;
        uint64_t tr = 0, pu = 0;
        ds->octree->classByteCounts(tr, pu);
        if (tr + pu > 0)
            withTrash << id;
    }
    if (withTrash.isEmpty())
        return {};
    core::EditParams p;
    p.op = core::EditOp::ClearClasses;
    EditSummary sum;
    const QString err = runEdit(ctx, withTrash, p, QStringLiteral("Klassen löschen …"), sum);
    handled = err.isEmpty();
    return err;
}
}  // namespace pf_pointedit
