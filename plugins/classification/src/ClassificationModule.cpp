#include "ClassificationModule.h"
#include "PointEditCommands.h"
#include <pc/core/ApplicationContext.h>
#include <pc/core/Classification.h>
#include <pc/core/ClassificationRun.h>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <array>
#include <QSettings>
#include <QVBoxLayout>
#include <algorithm>
#include <exception>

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

// Scans (Datensaetze) der gewaehlten Standpunkte; ohne Auswahl leer.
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

// "sel" oder leer = gewaehlte Scans (ohne Auswahl alle), "all" = alle, sonst Liste "D0001,D0002" oder Namen.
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

core::ClassifyParams loadParams()
{
    QSettings st("PointForge", "PointForge");
    core::ClassifyParams p;
    p.voxel       = st.value("classification/voxel", p.voxel).toDouble();
    p.groundCell  = st.value("classification/groundCell", p.groundCell).toDouble();
    p.maxBuilding = st.value("classification/maxBuilding", p.maxBuilding).toDouble();
    p.maxSlopeDeg = st.value("classification/maxSlope", p.maxSlopeDeg).toDouble();
    p.groundTol   = st.value("classification/groundTol", p.groundTol).toDouble();
    p.separate    = st.value("classification/separate", p.separate).toBool();
    return p;
}

void saveParams(const core::ClassifyParams& p)
{
    QSettings st("PointForge", "PointForge");
    st.setValue("classification/voxel", p.voxel);
    st.setValue("classification/groundCell", p.groundCell);
    st.setValue("classification/maxBuilding", p.maxBuilding);
    st.setValue("classification/maxSlope", p.maxSlopeDeg);
    st.setValue("classification/groundTol", p.groundTol);
    st.setValue("classification/separate", p.separate);
}

QString percent(uint64_t part, uint64_t total)
{
    return total ? QStringLiteral("%1 %").arg(100.0 * static_cast<double>(part) / static_cast<double>(total), 0, 'f', 1) : QStringLiteral("0 %");
}

// Klassifiziert die Scans. Rueckgabe: Fehlertext (leer = in Ordnung, auch bei Abbruch durch den Benutzer).
QString runClassify(core::ApplicationContext& ctx, const QStringList& ids, const core::ClassifyParams& params, bool interactive)
{
    if (ids.isEmpty())
        return QStringLiteral("Keine Scans vorhanden.");
    if (!ctx.windowHost())
        return QStringLiteral("Kein Fenster für den Fortschritt.");

    // Die Klassen liegen neben der Octree-Datei: Scans nur im Speicher werden zuerst in Octrees umgewandelt.
    auto missingOctree = [&] {
        QStringList m;
        for (const QString& id : ids) {
            const auto* ds = ctx.data().dataset(id);
            if (ds && !ds->octree && ds->pointCount > 0)
                m << id;
        }
        return m;
    };
    if (!missingOctree().isEmpty()) {
        if (interactive) {
            const auto answer = QMessageBox::question(
                dialogParent(ctx), QStringLiteral("Klassifizieren"),
                QStringLiteral("Einige Scans liegen nur im Arbeitsspeicher. Die Klassen werden neben der Octree-Datei eines Scans "
                               "gespeichert; deshalb werden diese Scans zuerst in Octrees umgewandelt (wie bei „Für schwächere "
                               "Rechner vorbereiten“). Fortfahren?"));
            if (answer != QMessageBox::Yes)
                return {};
        }
        ctx.commands().execute(QStringLiteral("project.convert"), ctx);
        if (!missingOctree().isEmpty())
            return QStringLiteral("Die Scans konnten nicht in Octrees umgewandelt werden.");
    }

    struct Job { QString id; QString name; std::shared_ptr<core::OctreeFile> octree; };
    std::vector<Job> jobs;
    for (const QString& id : ids) {
        const auto* ds = ctx.data().dataset(id);
        if (ds && ds->octree && ds->pointCount > 0)
            jobs.push_back({id, scanName(*ds), ds->octree});
    }
    if (jobs.empty())
        return QStringLiteral("Die gewählten Scans enthalten keine Punkte.");

    // Alle gewaehlten Scans werden GEMEINSAM klassifiziert (ein gemeinsames Bodenmodell in Projektkoordinaten), damit
    // Zwischendecken und Boeden hoeherer Geschosse nicht als Boden gelten.
    struct Result { bool done = false; QString error; core::ClassifyStats stats; std::vector<std::vector<uint8_t>> resident; };
    std::vector<Result> results(jobs.size());
    auto session = ctx.windowHost()->beginProgress(QStringLiteral("Klassifiziere Punkte …"), 1);
    bool cancelled = false;
    session->beginItem(0, jobs.size() == 1 ? jobs[0].name : QStringLiteral("%1 Scans gemeinsam").arg(jobs.size()));
    std::vector<std::vector<std::shared_ptr<core::PointCloudChunk>>> chunkSets;
    std::vector<std::array<double, 16>> toWorld;
    for (const auto& j : jobs) {
        const auto* ds = ctx.data().dataset(j.id);
        chunkSets.push_back(ds ? ds->chunks : std::vector<std::shared_ptr<core::PointCloudChunk>>{});
        const base::Matrix4d T = ctx.transforms().get(j.id);
        std::array<double, 16> m{};
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
                m[static_cast<size_t>(r * 4 + c)] = T(r, c);
        toWorld.push_back(m);
    }
    const bool ok = session->run([&](core::ProgressSink& progress) {
        try {
            std::string e;
            std::vector<std::shared_ptr<core::OctreeFile>> readers;
            std::vector<core::ClassifyInput> inputs;
            for (size_t i = 0; i < jobs.size(); ++i) {
                auto reader = jobs[i].octree->openReader(&e);                // eigener Dateizugriff: die Anzeige bleibt bedienbar
                if (!reader) {
                    results[i].error = QString::fromStdString(e);
                    return;
                }
                readers.push_back(reader);
                core::ClassifyInput in;
                in.reader = reader.get();
                in.target = jobs[i].octree.get();
                in.toWorld = toWorld[i];
                inputs.push_back(in);
            }
            std::vector<core::ClassifyStats> stats;
            if (!core::classifyOctrees(inputs, params, &progress, &stats, &e)) {
                if (!progress.isCancelled())
                    results[0].error = QString::fromStdString(e);
                return;
            }
            for (size_t i = 0; i < jobs.size(); ++i) {
                results[i].stats = stats[i];
                if (!chunkSets[i].empty() && !core::distributeClasses(*jobs[i].octree, chunkSets[i], results[i].resident))
                    results[i].error = QStringLiteral("Klassen konnten nicht in den Speicher übernommen werden.");
                else
                    results[i].done = true;
            }
        } catch (const std::exception& ex) {
            results[0].error = QStringLiteral("Fehler: %1 (zu wenig Arbeitsspeicher? Voxelgröße erhöhen)").arg(QString::fromUtf8(ex.what()));
        }
    });
    if (!ok)
        cancelled = true;
    session.reset();

    QString firstError;
    QStringList lines;
    bool switchView = false;
    int doneCount = 0;
    for (size_t i = 0; i < jobs.size(); ++i) {
        Result& r = results[i];
        if (!r.error.isEmpty() && firstError.isEmpty())
            firstError = QStringLiteral("%1: %2").arg(jobs[i].name, r.error);
        if (!r.done)
            continue;
        ++doneCount;
        // Speicherkopie des Scans (Chunks) bekommt die Klassen; danach meldet der Datenverwalter die Aenderung.
        if (const auto* ds = ctx.data().dataset(jobs[i].id))
            for (size_t k = 0; k < ds->chunks.size() && k < r.resident.size(); ++k)
                ds->chunks[k]->classId = std::move(r.resident[k]);
        emit ctx.data().datasetClassesChanged(jobs[i].id);
        switchView = true;
        const auto& c = r.stats.counts;
        lines << QStringLiteral("%1: Boden %2 | Bauten %3 | Vegetation %4 | Überirdisch %5")
                     .arg(jobs[i].name, percent(c[2], r.stats.total), percent(c[6], r.stats.total), percent(c[5], r.stats.total),
                          percent(c[64], r.stats.total));
    }
    if (switchView && interactive)
        ctx.commands().execute(QStringLiteral("view.color.class"), ctx);       // Ergebnis gleich zeigen
    for (const QString& l : lines)
        ctx.log(QStringLiteral("Klassifiziert – ") + l);
    if (doneCount > 0) {
        ctx.windowHost()->showStatusMessage(QStringLiteral("%1 Scan(s) klassifiziert. Die Ansicht zeigt jetzt die Klassenfarben (Ansicht > Farbmodus); speichern Sie das Projekt, um die Klassen zu behalten.").arg(doneCount));
        if (interactive && firstError.isEmpty())
            QMessageBox::information(dialogParent(ctx), QStringLiteral("Klassifizieren"),
                                     lines.join(QLatin1Char('\n')) +
                                         QStringLiteral("\n\nDie Ansicht zeigt jetzt die Klassenfarben (Ansicht > Farbmodus > Farbe nach Klasse)."));
    }
    if (cancelled && doneCount < static_cast<int>(jobs.size()))
        ctx.windowHost()->showStatusMessage(QStringLiteral("Klassifizierung abgebrochen (%1 von %2 Scans fertig).").arg(doneCount).arg(jobs.size()));
    return firstError;
}

// Dialog mit den Parametern; false = abgebrochen.
bool askParams(core::ApplicationContext& ctx, QStringList& ids, core::ClassifyParams& p)
{
    const QStringList sel = selectedScans(ctx);
    QDialog dlg(dialogParent(ctx));
    dlg.setWindowTitle(QStringLiteral("Punkte klassifizieren"));
    auto* lay = new QVBoxLayout(&dlg);
    auto* intro = new QLabel(QStringLiteral(
        "Ordnet die Punkte in Boden, Bauten, Vegetation und Überirdisch ein. Das Verfahren nimmt an, dass die Z-Achse oben ist "
        "(nivellierte Scans). Große Punktwolken brauchen einige Minuten; die Scans werden dreimal gelesen. Alle Scans eines Gebäudes sollten gemeinsam klassifiziert werden, damit Geschossdecken nicht als Boden gelten."));
    intro->setWordWrap(true);
    lay->addWidget(intro);
    auto* form = new QFormLayout;
    lay->addLayout(form);

    auto* scope = new QComboBox;
    scope->addItem(sel.isEmpty() ? QStringLiteral("Alle Scans (keine Auswahl)") : QStringLiteral("Gewählte Scans (%1)").arg(sel.size()), 0);
    if (!sel.isEmpty())
        scope->addItem(QStringLiteral("Alle Scans (%1)").arg(ctx.data().datasets().size()), 1);
    form->addRow(QStringLiteral("Bereich:"), scope);

    auto* separate = new QCheckBox(QStringLiteral("Bauten und Vegetation unterscheiden"));
    separate->setChecked(p.separate);
    separate->setToolTip(QStringLiteral("Aus: alles über dem Boden wird „Überirdisch“ (schneller, weniger Speicher)."));
    form->addRow(separate);

    auto spin = [&](double lo, double hi, double val, double step, int dec, const QString& suffix, const QString& tip) {
        auto* s = new QDoubleSpinBox;
        s->setRange(lo, hi);
        s->setDecimals(dec);
        s->setSingleStep(step);
        s->setValue(val);
        s->setSuffix(suffix);
        s->setToolTip(tip);
        return s;
    };
    auto* tol = spin(1, 200, p.groundTol * 100.0, 5, 0, QStringLiteral(" cm"),
                     QStringLiteral("Punkte bis zu dieser Höhe über dem Geländemodell zählen als Boden (Rauschen, Gras, Bordsteine)."));
    auto* slope = spin(5, 70, p.maxSlopeDeg, 5, 0, QStringLiteral(" °"), QStringLiteral("Steilste Geländeneigung, die noch als Boden gilt."));
    auto* build = spin(5, 500, p.maxBuilding, 5, 0, QStringLiteral(" m"),
                       QStringLiteral("Größte Ausdehnung eines Gebäudes oder Objekts, das nicht Boden ist. Zu klein: Dächer werden Boden; zu groß: Gelände wird geglättet."));
    auto* cell = spin(0.1, 5, p.groundCell, 0.1, 1, QStringLiteral(" m"), QStringLiteral("Rasterweite der Bodenkarte."));
    auto* vox = spin(0.1, 5, p.voxel, 0.1, 2, QStringLiteral(" m"),
                     QStringLiteral("Kantenlänge der Würfel, in denen die Form der Punkte (flach = Bauten, verstreut = Vegetation) bestimmt wird. "
                                    "Kleiner = genauer, aber mehr Speicher; bei sehr dichten Scans nicht unter 0,3 m."));
    form->addRow(QStringLiteral("Bodentoleranz:"), tol);
    form->addRow(QStringLiteral("Größte Geländeneigung:"), slope);
    form->addRow(QStringLiteral("Größtes Bauwerk:"), build);
    form->addRow(QStringLiteral("Rasterweite Boden:"), cell);
    form->addRow(QStringLiteral("Voxelgröße (Form):"), vox);
    QObject::connect(separate, &QCheckBox::toggled, vox, &QWidget::setEnabled);
    vox->setEnabled(separate->isChecked());

    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    box->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Klassifizieren"));
    QObject::connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(box);
    if (dlg.exec() != QDialog::Accepted)
        return false;

    p.separate = separate->isChecked();
    p.groundTol = tol->value() / 100.0;
    p.maxSlopeDeg = slope->value();
    p.maxBuilding = build->value();
    p.groundCell = cell->value();
    p.voxel = vox->value();
    saveParams(p);
    ids = (sel.isEmpty() || scope->currentData().toInt() == 1) ? allScans(ctx) : sel;
    return true;
}

QString clearClasses(core::ApplicationContext& ctx, const QString& scans)
{
    QString err;
    const QStringList ids = resolveScans(ctx, scans, err);
    if (!err.isEmpty())
        return err;
    int n = 0;
    for (const QString& id : ids) {
        const auto* ds = ctx.data().dataset(id);
        if (!ds)
            continue;
        bool had = false;
        bool keptTrash = false;
        if (ds->octree && ds->octree->hasClasses()) {
            uint64_t tr = 0, pu = 0;
            ds->octree->classByteCounts(tr, pu);
            if (tr + pu > 0) {                 // gibt es Papierkorb-Punkte, muessen deren Markierungen bleiben
                bool handled = false;
                const QString e = pf_pointedit::clearClassesKeepingTrash(ctx, {id}, handled);
                if (!e.isEmpty())
                    return e;
                had = handled;
                keptTrash = handled;
            } else {
                ds->octree->discardClasses();
                had = true;
            }
        }
        for (const auto& c : ds->chunks)
            if (!keptTrash && !c->classId.empty()) {
                c->classId.clear();
                c->classId.shrink_to_fit();
                had = true;
            }
        if (had) {
            ++n;
            emit ctx.data().datasetClassesChanged(id);
        }
    }
    ctx.log(QStringLiteral("Klassifizierung gelöscht (%1 Scan(s)).").arg(n));
    if (ctx.windowHost())
        ctx.windowHost()->showStatusMessage(QStringLiteral("Klassifizierung gelöscht (%1 Scan(s)).").arg(n));
    return {};
}

}  // namespace

bool ClassificationModule::initialize(core::ApplicationContext& ctx)
{
    // Scan entfernt: seine Eintraege aus dem Papierkorb-Protokoll streichen
    core::ApplicationContext* c = &ctx;
    connect(&ctx.data(), &core::DataManager::datasetRemoved, this, [c](const QString& id) { c->trashLog().removeScan(id); });
    return true;
}

void ClassificationModule::registerCommands(core::CommandRegistry& reg)
{
    registerPointEditCommands(reg);
    const auto hasData = [](const core::ApplicationContext& ctx) { return !ctx.data().datasets().empty(); };

    {
        core::CommandDescriptor cmd;
        cmd.order = 10;
        cmd.id = QStringLiteral("points.classify");
        cmd.title = QStringLiteral("Klassifizieren …");
        cmd.tooltip = QStringLiteral("Ordnet die Punkte in Boden, Bauten, Vegetation und Überirdisch ein (Dialog mit Parametern). "
                                     "Ohne Auswahl werden alle Scans bearbeitet.");
        cmd.ribbonTab = QStringLiteral("points");
        cmd.ribbonGroup = QStringLiteral("Klassifizierung");
        cmd.menuPath = QStringLiteral("Punkte/Klassifizieren …");
        cmd.aliases = {QStringLiteral("klassifizieren"), QStringLiteral("classify")};
        cmd.aiCallable = true;
        cmd.access = core::AccessLevel::Points;
        cmd.params = {{QStringLiteral("scans"), CommandParam::Type::Text, QStringLiteral("sel (Standard: gewählte Scans, ohne Auswahl alle), all oder Liste D0001,D0002"), false},
                      {QStringLiteral("separate"), CommandParam::Type::Bool, QStringLiteral("Bauten und Vegetation unterscheiden (Standard ja); nein = alles über dem Boden „Überirdisch“"), false},
                      {QStringLiteral("voxel"), CommandParam::Type::Number, QStringLiteral("Voxelgröße in m (Standard 0,5)"), false},
                      {QStringLiteral("tolerance"), CommandParam::Type::Number, QStringLiteral("Bodentoleranz in m (Standard 0,25)"), false},
                      {QStringLiteral("slope"), CommandParam::Type::Number, QStringLiteral("größte Geländeneigung in Grad (Standard 30)"), false},
                      {QStringLiteral("building"), CommandParam::Type::Number, QStringLiteral("größtes Bauwerk in m (Standard 40)"), false}};
        cmd.isEnabled = hasData;
        cmd.execute = [](core::ApplicationContext& ctx) {
            core::ClassifyParams p = loadParams();
            QStringList ids;
            if (!askParams(ctx, ids, p))
                return;
            const QString err = runClassify(ctx, ids, p, /*interactive=*/true);
            if (!err.isEmpty())
                QMessageBox::warning(dialogParent(ctx), QStringLiteral("Klassifizieren"), err);
        };
        cmd.executeArgs = [](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
            core::ClassifyParams p;                 // Befehlszeile: Standardwerte, nicht die zuletzt im Dialog gewählten
            if (a.contains(QStringLiteral("separate"))) p.separate = a.value(QStringLiteral("separate")).toBool();
            if (a.contains(QStringLiteral("voxel")))    p.voxel = a.value(QStringLiteral("voxel")).toDouble();
            if (a.contains(QStringLiteral("tolerance"))) p.groundTol = a.value(QStringLiteral("tolerance")).toDouble();
            if (a.contains(QStringLiteral("slope")))    p.maxSlopeDeg = a.value(QStringLiteral("slope")).toDouble();
            if (a.contains(QStringLiteral("building"))) p.maxBuilding = a.value(QStringLiteral("building")).toDouble();
            QString err;
            const QStringList ids = resolveScans(ctx, a.value(QStringLiteral("scans")).toString(), err);
            if (!err.isEmpty())
                return err;
            return runClassify(ctx, ids, p, /*interactive=*/false);
        };
        reg.registerCommand(std::move(cmd));
    }
    {
        core::CommandDescriptor cmd;
        cmd.order = 11;
        cmd.id = QStringLiteral("points.classify.clear");
        cmd.title = QStringLiteral("Klassifizierung löschen");
        cmd.tooltip = QStringLiteral("Entfernt die Klassen der gewählten Scans (ohne Auswahl: aller Scans)");
        cmd.ribbonTab = QStringLiteral("points");
        cmd.ribbonGroup = QStringLiteral("Klassifizierung");
        cmd.menuPath = QStringLiteral("Punkte/Klassifizierung löschen");
        cmd.aliases = {QStringLiteral("klassen loeschen")};
        cmd.aiCallable = true;
        cmd.access = core::AccessLevel::Points;
        cmd.params = {{QStringLiteral("scans"), CommandParam::Type::Text, QStringLiteral("sel (Standard), all oder Liste D0001,D0002"), false}};
        cmd.isEnabled = hasData;
        cmd.execute = [](core::ApplicationContext& ctx) {
            const QString err = clearClasses(ctx, {});
            if (!err.isEmpty())
                QMessageBox::warning(dialogParent(ctx), QStringLiteral("Klassifizierung löschen"), err);
        };
        cmd.executeArgs = [](core::ApplicationContext& ctx, const CommandArgs& a) { return clearClasses(ctx, a.value(QStringLiteral("scans")).toString()); };
        reg.registerCommand(std::move(cmd));
    }
}
