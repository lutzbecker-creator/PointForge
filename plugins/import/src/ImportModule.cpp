#include "ImportModule.h"
#include <pc/core/PointEdit.h>
#include <pc/core/ApplicationContext.h>
#include <pc/core/ResidencyControl.h>
#include <pc/core/IImportProvider.h>
#include <QFileDialog>
#include <QDebug>
#include <QFileInfo>
#include <QLocale>
#include <QMap>
#include <QMessageBox>
#include <QDir>
#include <QSettings>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>
#include <exception>
#include <filesystem>

using namespace pc;

namespace {

using Providers = std::vector<std::shared_ptr<core::IImportProvider>>;

QString formatCount(qint64 n)
{
    return QLocale().toString(n);
}

std::shared_ptr<core::IImportProvider> providerFor(const Providers& all, const QString& path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    for (const auto& p : all)
        if (p->extensions().contains(ext))
            return p;
    return nullptr;
}

QString buildFilter(const Providers& all)
{
    QStringList allPatterns;
    QStringList single;
    for (const auto& p : all) {
        QStringList patterns;
        for (const QString& e : p->extensions())
            patterns << QStringLiteral("*.") + e;
        allPatterns << patterns;
        single << QStringLiteral("%1 (%2)").arg(p->formatName(), patterns.join(' '));
    }
    QStringList parts;
    parts << QStringLiteral("Alle Punktwolken (%1)").arg(allPatterns.join(' '));
    parts << single;
    parts << QStringLiteral("Alle Dateien (*)");
    return parts.join(QStringLiteral(";;"));
}


// Einstellungen fuer den Octree-Aufbau; werden im GUI-Thread gelesen und dem Hintergrundthread uebergeben.
struct LodConfig {
    qint64 thresholdPoints = 5'000'000;
    core::OctreeParams params;
    std::filesystem::path cacheDir;
};

QString defaultCacheDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/PointForge/cache");
}

LodConfig readLodConfig(const core::ApplicationContext& ctx)
{
    const auto& s = ctx.settings();
    LodConfig c;
    c.thresholdPoints = static_cast<qint64>(s.doubleValue(QStringLiteral("import/octreeThresholdMpts")) * 1e6);
    c.params.leafPoints = static_cast<uint32_t>(s.intValue(QStringLiteral("import/octreeLeafPoints")));
    c.params.gridSize = s.intValue(QStringLiteral("import/octreeGrid"));
    QString dir = s.stringValue(QStringLiteral("files/cacheDir"));
    if (dir.isEmpty())
        dir = defaultCacheDir();
    c.cacheDir = std::filesystem::path(dir.toStdWString());
    return c;
}

// Rechnet den Fortschritt eines Teilschritts auf einen Bereich des Gesamtbalkens um.
class ScaledSink : public core::ProgressSink {
public:
    ScaledSink(core::ProgressSink& base, int lo, int hi) : m_base(base), m_lo(lo), m_hi(hi) {}
    void report(int percent) override { m_base.report(m_lo + (m_hi - m_lo) * percent / 100); }
    bool isCancelled() const override { return m_base.isCancelled(); }
private:
    core::ProgressSink& m_base;
    int m_lo, m_hi;
};

// Macht aus grossen Scans einen Octree auf der Platte (Hintergrundthread). Der Speicher der Chunks wird dabei frei.
void buildOctrees(core::ImportOutcome& outcome, const LodConfig& cfg, core::ProgressSink& progress, int lo, int hi)
{
    const int n = static_cast<int>(outcome.scans.size());
    for (int i = 0; i < n; ++i) {
        core::ImportedScan& scan = outcome.scans[static_cast<size_t>(i)];
        const int a = lo + (hi - lo) * i / n;
        const int b = lo + (hi - lo) * (i + 1) / n;
        if (scan.pointCount < cfg.thresholdPoints || scan.chunks.empty()) {
            progress.report(b);
            continue;
        }
        std::error_code ec;
        std::filesystem::create_directories(cfg.cacheDir, ec);
        const std::filesystem::path file =
            cfg.cacheDir / (QStringLiteral("pf_%1.pfo").arg(QUuid::createUuid().toString(QUuid::Id128)).toStdWString());
        ScaledSink sink(progress, a, b);
        std::string err;
        if (!core::buildOctree(scan.chunks, file, cfg.params, &sink, &err)) {
            if (progress.isCancelled())
                outcome.cancelled = true;
            else
                outcome.error = QStringLiteral("Octree konnte nicht erzeugt werden: ") + QString::fromStdString(err);
            return;
        }
        scan.octree = core::OctreeFile::open(file, &err, /*temporary=*/true);
        if (!scan.octree) {
            outcome.error = QStringLiteral("Octree-Datei nicht lesbar: ") + QString::fromStdString(err);
            return;
        }
    }
}

// Legt aus dem Ergebnis eines Importers Standpunkte, Datensaetze und Transformationen an.
// Gibt die Anzahl der Punkte zurueck.
qint64 commit(core::ApplicationContext& ctx, const QString& path, core::ImportOutcome& outcome)
{
    const QFileInfo fi(path);
    qint64 total = 0;
    for (core::ImportedScan& scan : outcome.scans) {
        const QString name = scan.name.isEmpty() ? fi.completeBaseName() : scan.name;
        auto& stations = ctx.stations();
        const QString stationId = stations.createStation(scan.sourceId, name, path);
        if (scan.hasPosition)
            stations.setPosition(stationId, scan.position);
        if (!scan.panorama.isEmpty())
            stations.setPanorama(stationId, scan.panorama, scan.panoramaFormat);

        core::PointCloudDataset ds;
        ds.sourceFile = path;
        ds.sourceFormat = outcome.format;
        ds.displayName = name;
        ds.pointCount = scan.pointCount;
        ds.chunks = std::move(scan.chunks);
        ds.octree = std::move(scan.octree);
        total += scan.pointCount;

        // Die Transformation muss vor dem Datensatz da sein, damit die erste Anzeige schon stimmt.
        const QString datasetId = ctx.data().nextId();
        if (scan.hasPose)
            ctx.transforms().set(datasetId, scan.pose);
        ctx.data().addDataset(std::move(ds));      // meldet datasetAdded an Viewer und Projektbaum
        stations.assignScan(stationId, datasetId);
    }
    return total;
}

// Importiert eine Datei im offenen Fortschrittsdialog. Gibt einen Statustext zurueck; bei Abbruch oder Fehler
// einen leeren String (Fehler landen in errors und werden am Ende gesammelt angezeigt, weil ein Meldungsfenster
// den modalen Fortschrittsdialog blockieren wuerde).
QString importOne(core::ApplicationContext& ctx, core::IProgressSession& session, core::IImportProvider& provider,
                  const QString& path, int index, int total, QStringList& errors, QStringList& notes)
{
    const QFileInfo fi(path);
    const uint32_t first = static_cast<uint32_t>(ctx.stations().stations().size());

    session.beginItem(index, QStringLiteral("Datei %1 von %2: %3").arg(index + 1).arg(total).arg(fi.fileName()));
    core::ImportOutcome outcome;
    const LodConfig lod = readLodConfig(ctx);
    const bool finished = session.run([&](core::ProgressSink& progress) {
        try {
            // Lesen belegt 0 bis 60 %, der Octree-Aufbau (nur bei grossen Scans) 60 bis 100 %.
            ScaledSink readSink(progress, 0, 60);
            outcome = provider.read(path, first, readSink);
            if (outcome.ok())
                buildOctrees(outcome, lod, progress, 60, 100);
        } catch (const std::exception& e) {
            outcome.error = QString::fromUtf8(e.what());
        } catch (...) {
            outcome.error = QStringLiteral("Unbekannter Fehler beim Lesen.");
        }
    });
    if (!finished || outcome.cancelled)
        return {};
    if (!outcome.ok()) {
        errors << QStringLiteral("%1: %2").arg(fi.fileName(),
            outcome.error.isEmpty() ? QStringLiteral("Die Datei enthält keine Punkte.") : outcome.error);
        return {};
    }

    notes << outcome.notes;
    session.setItemStatus(QStringLiteral("Datei %1 von %2: %3 – übernehme Daten …")
                              .arg(index + 1).arg(total).arg(fi.fileName()));
    const qint64 scans = static_cast<qint64>(outcome.scans.size());
    const qint64 points = commit(ctx, path, outcome);

    QString text = scans > 1
        ? QStringLiteral("%1: %2 Scans, %3 Punkte (%4)").arg(fi.fileName(), formatCount(scans), formatCount(points), outcome.format)
        : QStringLiteral("%1: %2 Punkte (%3: %4)").arg(fi.fileName(), formatCount(points), outcome.format, outcome.description);
    if (scans > 1 && !outcome.description.isEmpty())
        text += QStringLiteral(", ") + outcome.description;
    if (outcome.skipped > 0)
        text += QStringLiteral(", %1 übersprungen").arg(formatCount(outcome.skipped));
    return text;
}

// ---- Originaldaten neu laden ----------------------------------------------------------------------------------------
// Liest die Scans aus ihrer Quelldatei neu ein und ersetzt die Punkte (Loeschungen, Papierkorb, Klassen gehen verloren).
// Transformation (Registrierung), Standpunkt, Name und Zielpunkte bleiben.

struct ReloadJob {
    QString datasetId, name, stationId, sourceId, stationName;
    int stationIdx = 0;
    int orderInFile = 0;       // wievielter Scan dieser Quelldatei im Projekt
    std::shared_ptr<core::OctreeFile> octree;   // aktueller Octree (fuer "nur fehlende Punkte ergaenzen")
};

// missingOnly: nur Punkte ergaenzen, die im Scan fehlen (z. B. endgueltig geloescht); alle vorhandenen Punkte behalten ihre Klasse.
QString reloadOriginals(core::ApplicationContext& ctx, const QStringList& ids, bool interactive, bool missingOnly = false)
{
    if (!ctx.windowHost())
        return QStringLiteral("Kein Fenster für den Fortschritt.");
    const Providers providers = ctx.extensions().all<core::IImportProvider>();
    // Aufgaben je Quelldatei sammeln
    QMap<QString, std::vector<ReloadJob>> byFile;
    QMap<QString, int> orderCount;
    for (const auto& ds : ctx.data().datasets()) {
        const int order = orderCount[ds.sourceFile]++;
        if (!ids.contains(ds.datasetId))
            continue;
        ReloadJob j;
        j.datasetId = ds.datasetId;
        j.name = ds.displayName.isEmpty() ? QFileInfo(ds.sourceFile).fileName() : ds.displayName;
        j.orderInFile = order;
        j.octree = ds.octree;
        if (const core::ScanStation* st = ctx.stations().stationOfScan(ds.datasetId)) {
            j.stationId = st->internalId;
            j.sourceId = st->sourceId;
            j.stationName = st->sourceName;
            j.stationIdx = std::max(0, ctx.stations().indexOf(st->internalId));
        }
        if (ds.sourceFile.isEmpty() || ds.sourceFormat == QStringLiteral("Demo"))
            return QStringLiteral("Scan „%1“ hat keine Quelldatei (Demodaten).").arg(j.name);
        byFile[ds.sourceFile].push_back(j);
    }
    if (byFile.isEmpty())
        return QStringLiteral("Keine Scans gewählt.");

    // Fehlende Dateien: nachfragen, wo sie liegen
    QMap<QString, QString> path;       // Quelldatei laut Projekt -> tatsaechlicher Pfad
    for (auto it = byFile.begin(); it != byFile.end(); ++it) {
        QString p = it.key();
        if (!QFileInfo::exists(p)) {
            if (!interactive)
                return QStringLiteral("Quelldatei nicht gefunden: %1").arg(p);
            p = QFileDialog::getOpenFileName(ctx.windowHost()->dialogParent(),
                                             QStringLiteral("Quelldatei suchen: %1").arg(QFileInfo(it.key()).fileName()),
                                             QFileInfo(it.key()).absolutePath(), buildFilter(providers));
            if (p.isEmpty())
                return {};             // abgebrochen
        }
        path[it.key()] = p;
    }
    if (interactive) {
        const auto a = missingOnly
            ? QMessageBox::question(
                  ctx.windowHost()->dialogParent(), QStringLiteral("Gelöschte Punkte ergänzen"),
                  QStringLiteral("Die Quelldateien von %1 Scan(s) werden neu eingelesen. Nur Punkte, die im Scan fehlen (z. B. endgültig gelöscht), "
                                 "werden wieder ergänzt und sind danach nicht klassifiziert. Alle vorhandenen Punkte behalten Klasse und Papierkorb-"
                                 "Markierung. Fortfahren?").arg(ids.size()))
            : QMessageBox::question(
                  ctx.windowHost()->dialogParent(), QStringLiteral("Originaldaten neu laden"),
                  QStringLiteral("Die Punkte von %1 Scan(s) werden aus den Quelldateien neu eingelesen. Löschungen, Papierkorb und Klassen dieser Scans "
                                 "gehen dabei verloren; Registrierung, Zielpunkte und Namen bleiben. Fortfahren?").arg(ids.size()));
        if (a != QMessageBox::Yes)
            return {};
    }

    struct Loaded { ReloadJob job; core::ImportedScan scan; std::shared_ptr<core::OctreeFile> merged; uint64_t added = 0; QString error; };
    std::vector<Loaded> loaded;
    QStringList errors;
    const LodConfig lod = readLodConfig(ctx);
    {
        auto session = ctx.windowHost()->beginProgress(QStringLiteral("Originaldaten neu laden"), static_cast<int>(byFile.size()));
        int fileIdx = 0;
        for (auto it = byFile.begin(); it != byFile.end(); ++it, ++fileIdx) {
            const QString file = path[it.key()];
            const auto provider = providerFor(providers, file);
            if (!provider) {
                errors << QStringLiteral("%1: Es gibt keinen Importer für diese Dateiendung.").arg(QFileInfo(file).fileName());
                continue;
            }
            const std::vector<ReloadJob> jobs = it.value();
            session->beginItem(fileIdx, QStringLiteral("Datei %1 von %2: %3").arg(fileIdx + 1).arg(byFile.size()).arg(QFileInfo(file).fileName()));
            core::ImportOutcome outcome;
            std::vector<Loaded> mine;
            QString matchError;
            const bool finished = session->run([&](core::ProgressSink& progress) {
                try {
                    ScaledSink readSink(progress, 0, 60);
                    outcome = provider->read(file, static_cast<uint32_t>(jobs.front().stationIdx), readSink);
                    if (!outcome.ok())
                        return;
                    // Scan der Datei zu jedem Projekt-Scan finden: Original-ID, dann Name, sonst Reihenfolge
                    std::vector<bool> used(outcome.scans.size(), false);
                    for (const ReloadJob& j : jobs) {
                        int found = -1;
                        if (outcome.scans.size() == 1)
                            found = 0;
                        for (size_t k = 0; found < 0 && k < outcome.scans.size(); ++k)
                            if (!used[k] && !j.sourceId.isEmpty() && outcome.scans[k].sourceId == j.sourceId)
                                found = static_cast<int>(k);
                        for (size_t k = 0; found < 0 && k < outcome.scans.size(); ++k)
                            if (!used[k] && !outcome.scans[k].name.isEmpty() && (outcome.scans[k].name == j.name || outcome.scans[k].name == j.stationName))
                                found = static_cast<int>(k);
                        if (found < 0 && j.orderInFile >= 0 && static_cast<size_t>(j.orderInFile) < outcome.scans.size() && !used[static_cast<size_t>(j.orderInFile)])
                            found = j.orderInFile;
                        if (found < 0) {
                            matchError += QStringLiteral("Scan „%1“ ist in der Datei nicht zu finden. ").arg(j.name);
                            continue;
                        }
                        used[static_cast<size_t>(found)] = true;
                        Loaded l;
                        l.job = j;
                        l.scan = std::move(outcome.scans[static_cast<size_t>(found)]);
                        // Standpunktindex der Punkte: der des Projekt-Standpunkts (eine Datei kann mehrere Scans haben)
                        for (auto& c : l.scan.chunks)
                            std::fill(c->stationIdx.begin(), c->stationIdx.end(), static_cast<uint32_t>(j.stationIdx));
                        mine.push_back(std::move(l));
                    }
                    if (missingOnly) {
                        // Vorhandenen Octree um die fehlenden Originalpunkte ergaenzen (Lesen 0 bis 60 %, Aufbau 60 bis 100 %)
                        std::error_code ec;
                        std::filesystem::create_directories(lod.cacheDir, ec);
                        const int n = std::max<int>(1, static_cast<int>(mine.size()));
                        int i = 0;
                        for (auto& l : mine) {
                            ScaledSink sink(progress, 60 + 40 * i / n, 60 + 40 * (i + 1) / n);
                            ++i;
                            if (!l.job.octree)
                                continue;          // ohne Octree kann nichts endgueltig geloescht sein
                            std::string e;
                            auto reader = l.job.octree->openReader(&e);
                            if (!reader) {
                                l.error = QString::fromStdString(e);
                                continue;
                            }
                            const auto file = lod.cacheDir / (QStringLiteral("pf_%1.pfo").arg(QUuid::createUuid().toString(QUuid::Id128)).toStdWString());
                            l.merged = core::mergeMissingPoints(*reader, l.scan.chunks, file, lod.params, &sink, &l.added, &e);
                            if (!l.merged && !e.empty()) {
                                if (progress.isCancelled())
                                    outcome.cancelled = true;
                                else
                                    l.error = QString::fromStdString(e);
                            }
                            l.scan.chunks.clear();
                            l.scan.chunks.shrink_to_fit();
                        }
                        return;
                    }
                    // Octrees nur fuer die uebernommenen Scans
                    core::ImportOutcome tmp;
                    for (auto& l : mine)
                        tmp.scans.push_back(std::move(l.scan));
                    buildOctrees(tmp, lod, progress, 60, 100);
                    outcome.error = tmp.error;
                    outcome.cancelled = tmp.cancelled;
                    for (size_t k = 0; k < mine.size() && k < tmp.scans.size(); ++k)
                        mine[k].scan = std::move(tmp.scans[k]);
                } catch (const std::exception& e) {
                    outcome.error = QString::fromUtf8(e.what());
                } catch (...) {
                    outcome.error = QStringLiteral("Unbekannter Fehler beim Lesen.");
                }
            });
            if (!finished || outcome.cancelled) {
                session.reset();
                return {};              // abgebrochen: nichts uebernommen, was nicht schon uebernommen ist
            }
            if (!outcome.error.isEmpty()) {
                errors << QStringLiteral("%1: %2").arg(QFileInfo(file).fileName(), outcome.error);
                continue;
            }
            if (outcome.scans.empty()) {
                errors << QStringLiteral("%1: Die Datei enthält keine Punkte.").arg(QFileInfo(file).fileName());
                continue;
            }
            if (!matchError.isEmpty())
                errors << QStringLiteral("%1: %2").arg(QFileInfo(file).fileName(), matchError.trimmed());
            for (auto& l : mine) {
                if (!l.error.isEmpty())
                    errors << QStringLiteral("%1: %2").arg(l.job.name, l.error);
                loaded.push_back(std::move(l));
            }
        }
    }
    if (missingOnly) {
        uint64_t added = 0;
        int scans = 0;
        for (auto& l : loaded) {
            if (!l.merged)
                continue;
            const qint64 n = static_cast<qint64>(l.merged->pointCount());
            if (ctx.data().replacePoints(l.job.datasetId, {}, std::move(l.merged), n)) {
                added += l.added;
                ++scans;
            }
        }
        QString text;
        if (scans > 0) {
            core::applyResidency(ctx);
            text = QStringLiteral("Aus den Originaldaten wurden %1 fehlende Punkte in %2 Scan(s) ergänzt (nicht klassifiziert).").arg(formatCount(static_cast<qint64>(added))).arg(scans);
        } else if (errors.isEmpty()) {
            text = QStringLiteral("Es fehlen keine Punkte: alle Originalpunkte sind noch im Scan.");
        }
        if (!text.isEmpty()) {
            ctx.log(text);
            ctx.windowHost()->showStatusMessage(text);
        }
        return errors.join(QLatin1Char('\n'));
    }
    qint64 total = 0;
    for (auto& l : loaded) {
        const qint64 n = l.scan.pointCount;
        if (!ctx.data().replacePoints(l.job.datasetId, std::move(l.scan.chunks), std::move(l.scan.octree), n))
            continue;
        total += n;
    }
    if (!loaded.empty()) {
        core::applyResidency(ctx);
        ctx.log(QStringLiteral("Originaldaten neu geladen: %1 Scan(s), %2 Punkte.").arg(loaded.size()).arg(formatCount(total)));
        ctx.windowHost()->showStatusMessage(QStringLiteral("Originaldaten neu geladen: %1 Scan(s), %2 Punkte.").arg(loaded.size()).arg(formatCount(total)));
    }
    return errors.join(QLatin1Char('\n'));
}

void importWithDialog(core::ApplicationContext& ctx)
{
    if (!ctx.windowHost())
        return;
    QWidget* parent = ctx.windowHost()->dialogParent();
    const Providers providers = ctx.extensions().all<core::IImportProvider>();
    if (providers.empty()) {
        QMessageBox::information(parent, QStringLiteral("Import"),
                                 QStringLiteral("Es ist kein Importer-Plugin geladen."));
        return;
    }

    QSettings settings("PointForge", "PointForge");
    const QStringList files = QFileDialog::getOpenFileNames(
        parent, QStringLiteral("Punktwolke importieren"), settings.value("import/lastDir").toString(),
        buildFilter(providers));
    if (files.isEmpty())
        return;
    settings.setValue("import/lastDir", QFileInfo(files.first()).absolutePath());

    QStringList messages;
    QStringList errors;
    QStringList notes;
    {
        auto session = ctx.windowHost()->beginProgress(QStringLiteral("Import"), static_cast<int>(files.size()));
        for (int i = 0; i < files.size(); ++i) {
            if (session->isCancelled())
                break;
            const QString& f = files[i];
            const auto provider = providerFor(providers, f);
            if (!provider) {
                errors << QStringLiteral("%1: Es gibt keinen Importer für diese Dateiendung.").arg(QFileInfo(f).fileName());
                continue;
            }
            const QString m = importOne(ctx, *session, *provider, f, i, static_cast<int>(files.size()), errors, notes);
            if (!m.isEmpty())
                messages << m;
        }
    }   // Dialog schliesst hier
    if (!errors.isEmpty())
        QMessageBox::warning(parent, QStringLiteral("Import"),
                             QStringLiteral("Folgende Dateien konnten nicht importiert werden:\n\n") + errors.join('\n'));
    for (const QString& n : notes)
        qInfo().noquote() << "Import:" << n;      // Hinweise nur noch im Debug-Ausgabefenster
    if (!ctx.windowHost())
        return;
    core::applyResidency(ctx);         // Datenhaltung nach Einstellung (Speicher oder Octree)
    if (messages.isEmpty())
        ctx.windowHost()->showStatusMessage(QStringLiteral("Import abgebrochen oder fehlgeschlagen."));
    else if (messages.size() == 1)
        ctx.windowHost()->showStatusMessage(messages.first());
    else
        ctx.windowHost()->showStatusMessage(
            QStringLiteral("%1 Dateien importiert. Zuletzt: %2").arg(messages.size()).arg(messages.last()));
}

}  // namespace

bool ImportModule::initialize(core::ApplicationContext& ctx)
{
    using T = core::SettingDescriptor::Type;
    auto& reg = ctx.settings();

    core::SettingDescriptor d;
    d.key = QStringLiteral("import/octreeThresholdMpts");
    d.category = QStringLiteral("Import");
    d.title = QStringLiteral("Octree erzeugen ab");
    d.tooltip = QStringLiteral("Scans mit mindestens so vielen Punkten werden als Octree auf der Festplatte abgelegt "
                               "und nur für den sichtbaren Ausschnitt geladen. Kleinere Scans bleiben komplett im Arbeitsspeicher. "
                               "0 = jeden Scan als Octree ablegen.");
    d.type = T::Double;
    d.defaultValue = 5.0;
    d.minimum = 0.0; d.maximum = 100000.0; d.decimals = 1;
    d.unit = QStringLiteral("Mio. Punkte");
    d.order = 10;
    reg.add(d);

    d = {};
    d.key = QStringLiteral("import/octreeLeafPoints");
    d.category = QStringLiteral("Import/Octree");
    d.title = QStringLiteral("Punkte je Blattknoten");
    d.tooltip = QStringLiteral("Bis zu dieser Punktzahl wird ein Knoten nicht weiter unterteilt. Kleinere Werte ergeben "
                               "feinere Ladeschritte, aber mehr Knoten. Gilt für neu importierte Scans.");
    d.type = T::Int;
    d.defaultValue = 30000;
    d.minimum = 1000; d.maximum = 500000;
    d.order = 10;
    reg.add(d);

    d = {};
    d.key = QStringLiteral("import/octreeGrid");
    d.category = QStringLiteral("Import/Octree");
    d.title = QStringLiteral("Rasterzellen je Achse");
    d.tooltip = QStringLiteral("Je Knoten bestimmt ein Raster, wie dünn die Stichprobe der groben Stufen ist. "
                               "Höher = dichter schon in den groben Stufen. Gilt für neu importierte Scans.");
    d.type = T::Int;
    d.defaultValue = 64;
    d.minimum = 16; d.maximum = 128;
    d.order = 20;
    reg.add(d);

    d = {};
    d.key = QStringLiteral("files/cacheDir");
    d.category = QStringLiteral("Dateien");
    d.title = QStringLiteral("Zwischenspeicher für Octree-Daten");
    d.tooltip = QStringLiteral("Hier legt der Import große Scans ab, solange das Projekt nicht gespeichert ist. "
                               "Beim Speichern wandern die Dateien neben die Projektdatei. Leer = temporärer Ordner "
                               "des Systems. Bei 1 Milliarde Punkten werden rund 25 GB benötigt.");
    d.type = T::Path;
    d.defaultValue = QString();
    d.order = 10;
    reg.add(d);
    return true;
}

void ImportModule::registerCommands(core::CommandRegistry& reg)
{
    core::CommandDescriptor cmd;
    cmd.id = QStringLiteral("file.import.points");
    cmd.title = QStringLiteral("Punktwolke importieren …");
    cmd.tooltip = QStringLiteral("Punktwolken aus ASCII, PLY und E57 laden");
    cmd.ribbonTab = QStringLiteral("home");
    cmd.ribbonGroup = QStringLiteral("Import");
    cmd.menuPath = QStringLiteral("Datei/Punktwolke importieren …");
    cmd.shortcut = QStringLiteral("Ctrl+I");
    cmd.order = 20;
    cmd.aiCallable = false;     // braucht einen Dateidialog; ein Befehl mit Pfad folgt mit dem KI-Modul
    cmd.execute = [](core::ApplicationContext& ctx) { importWithDialog(ctx); };
    reg.registerCommand(std::move(cmd));

    {
        core::CommandDescriptor rc;
        rc.order = 8;
        rc.id = QStringLiteral("points.reload");
        rc.title = QStringLiteral("Originaldaten neu laden");
        rc.tooltip = QStringLiteral("Liest die gewählten Scans (ohne Auswahl: alle) aus ihrer Quelldatei neu ein. Gelöschte Punkte, Papierkorb "
                                    "und Klassen dieser Scans gehen verloren; Registrierung, Zielpunkte und Namen bleiben.");
        rc.ribbonTab = QStringLiteral("points");
        rc.ribbonGroup = QStringLiteral("Papierkorb");
        rc.menuPath = QStringLiteral("Punkte/Papierkorb/Originaldaten neu laden");
        rc.aliases = {QStringLiteral("original neu laden"), QStringLiteral("reload original")};
        rc.aiCallable = true;
        rc.access = core::AccessLevel::Points;
        rc.params = {{QStringLiteral("scans"), core::CommandParam::Type::Text, QStringLiteral("sel (Standard: gewählte Scans, ohne Auswahl alle), all oder Liste D0001,D0002"), false}};
        rc.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.data().datasets().empty(); };
        auto resolve = [](core::ApplicationContext& ctx, const QString& text, QString& err) {
            QStringList out;
            const QString t = text.trimmed();
            QStringList all;
            for (const auto& ds : ctx.data().datasets())
                all << ds.datasetId;
            if (t.isEmpty() || t.compare(QStringLiteral("sel"), Qt::CaseInsensitive) == 0) {
                for (const QString& sid : ctx.selection().stationList())
                    if (const core::ScanStation* st = ctx.stations().station(sid))
                        for (const QString& id : st->scanIds)
                            if (!out.contains(id))
                                out << id;
                return out.isEmpty() ? all : out;
            }
            if (t.compare(QStringLiteral("all"), Qt::CaseInsensitive) == 0 || t.compare(QStringLiteral("alle"), Qt::CaseInsensitive) == 0)
                return all;
            for (const QString& part : t.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                const QString p = part.trimmed();
                if (!all.contains(p, Qt::CaseInsensitive)) {
                    err = QStringLiteral("Scan „%1“ nicht gefunden.").arg(p);
                    return QStringList();
                }
                for (const QString& a : all)
                    if (a.compare(p, Qt::CaseInsensitive) == 0)
                        out << a;
            }
            return out;
        };
        rc.execute = [resolve](core::ApplicationContext& ctx) {
            QString err;
            const QStringList ids = resolve(ctx, {}, err);
            const QString e = reloadOriginals(ctx, ids, /*interactive=*/true);
            if (!e.isEmpty() && ctx.windowHost())
                QMessageBox::warning(ctx.windowHost()->dialogParent(), QStringLiteral("Originaldaten neu laden"), e);
        };
        rc.executeArgs = [resolve](core::ApplicationContext& ctx, const core::CommandArgs& a) -> QString {
            QString err;
            const QStringList ids = resolve(ctx, a.value(QStringLiteral("scans")).toString(), err);
            if (!err.isEmpty())
                return err;
            return reloadOriginals(ctx, ids, /*interactive=*/false);
        };
        reg.registerCommand(std::move(rc));
    }

    {
        core::CommandDescriptor rc;
        rc.order = 9;
        rc.id = QStringLiteral("points.reload.missing");
        rc.title = QStringLiteral("Gelöschte Punkte ergänzen");
        rc.tooltip = QStringLiteral("Liest die gewählten Scans (ohne Auswahl: alle) aus ihrer Quelldatei und ergänzt nur die Punkte, die im Scan fehlen "
                                    "(z. B. endgültig gelöscht). Vorhandene Punkte behalten ihre Klassifizierung; ergänzte Punkte sind nicht klassifiziert.");
        rc.ribbonTab = QStringLiteral("points");
        rc.ribbonGroup = QStringLiteral("Papierkorb");
        rc.menuPath = QStringLiteral("Punkte/Papierkorb/Gelöschte Punkte ergänzen");
        rc.aliases = {QStringLiteral("fehlende punkte ergaenzen"), QStringLiteral("restore missing points")};
        rc.aiCallable = true;
        rc.access = core::AccessLevel::Points;
        rc.params = {{QStringLiteral("scans"), core::CommandParam::Type::Text, QStringLiteral("sel (Standard: gewählte Scans, ohne Auswahl alle), all oder Liste D0001,D0002"), false}};
        rc.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.data().datasets().empty(); };
        auto resolveIds = [](core::ApplicationContext& ctx, const QString& text, QString& err) {
            const QString t = text.trimmed();
            QStringList all, out;
            for (const auto& ds : ctx.data().datasets())
                all << ds.datasetId;
            if (t.isEmpty() || t.compare(QStringLiteral("sel"), Qt::CaseInsensitive) == 0) {
                for (const QString& sid : ctx.selection().stationList())
                    if (const core::ScanStation* st = ctx.stations().station(sid))
                        for (const QString& id : st->scanIds)
                            if (!out.contains(id))
                                out << id;
                return out.isEmpty() ? all : out;
            }
            if (t.compare(QStringLiteral("all"), Qt::CaseInsensitive) == 0 || t.compare(QStringLiteral("alle"), Qt::CaseInsensitive) == 0)
                return all;
            for (const QString& part : t.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                const QString p = part.trimmed();
                bool ok = false;
                for (const QString& a : all)
                    if (a.compare(p, Qt::CaseInsensitive) == 0) {
                        out << a;
                        ok = true;
                    }
                if (!ok) {
                    err = QStringLiteral("Scan „%1“ nicht gefunden.").arg(p);
                    return QStringList();
                }
            }
            return out;
        };
        rc.execute = [resolveIds](core::ApplicationContext& ctx) {
            QString err;
            const QStringList ids = resolveIds(ctx, {}, err);
            const QString e = reloadOriginals(ctx, ids, /*interactive=*/true, /*missingOnly=*/true);
            if (!e.isEmpty() && ctx.windowHost())
                QMessageBox::warning(ctx.windowHost()->dialogParent(), QStringLiteral("Gelöschte Punkte ergänzen"), e);
        };
        rc.executeArgs = [resolveIds](core::ApplicationContext& ctx, const core::CommandArgs& a) -> QString {
            QString err;
            const QStringList ids = resolveIds(ctx, a.value(QStringLiteral("scans")).toString(), err);
            if (!err.isEmpty())
                return err;
            return reloadOriginals(ctx, ids, /*interactive=*/false, /*missingOnly=*/true);
        };
        reg.registerCommand(std::move(rc));
    }
}
