#include "RegistrationModule.h"
#include "ControlPointDialogs.h"
#include "PointTable.h"
#include "RegistrationFit.h"
#include "RegistrationReport.h"
#include <pc/core/ApplicationContext.h>
#include <pc/core/BestFit.h>
#include <pc/core/CoordinateFit.h>
#include <pc/core/Icp.h>
#include <QApplication>
#include <QCheckBox>
#include <QElapsedTimer>
#include <QCoreApplication>
#include <QEventLoop>
#include <QDateTime>
#include <QTabWidget>
#include <QTimer>
#include <QTableWidget>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProgressDialog>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QInputDialog>
#include <QMessageBox>
#include <QSet>
#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <functional>
#include <map>

using namespace pc;

namespace {

constexpr double kPi = 3.14159265358979323846;
using core::CommandArgs;
using core::CommandParam;

// Scans (Datensaetze) der gewaehlten Standpunkte.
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

void info(core::ApplicationContext& ctx, const QString& text)
{
    QWidget* parent = ctx.windowHost() ? ctx.windowHost()->dialogParent() : nullptr;
    QMessageBox::information(parent, QStringLiteral("Registrieren"), text);
}

// Scan nach ID ("D0001") oder eindeutigem Anzeigenamen; ohne Angabe der einzige gewaehlte Scan.
QString resolveScan(const core::ApplicationContext& ctx, const QString& text, QString& err)
{
    if (text.isEmpty()) {
        const QStringList sel = selectedScans(ctx);
        if (sel.size() == 1)
            return sel.first();
        err = sel.isEmpty() ? QStringLiteral("Kein Scan angegeben und keiner gewählt (Parameter „scan“: ID oder Name).")
                            : QStringLiteral("Mehrere Scans gewählt; bitte „scan“ angeben.");
        return {};
    }
    QStringList byName;
    for (const auto& ds : ctx.data().datasets()) {
        if (ds.datasetId.compare(text, Qt::CaseInsensitive) == 0)
            return ds.datasetId;
        if (ds.displayName.compare(text, Qt::CaseInsensitive) == 0)
            byName << ds.datasetId;
    }
    if (byName.size() == 1)
        return byName.first();
    err = byName.isEmpty() ? QStringLiteral("Scan „%1“ nicht gefunden.").arg(text)
                           : QStringLiteral("Scan-Name „%1“ ist nicht eindeutig; bitte die ID verwenden.").arg(text);
    return {};
}

// Liste "D0001,D0002" oder Namen; "sel" oder leer = Auswahl; "all" = alle Scans.
QStringList resolveScans(const core::ApplicationContext& ctx, const QString& text, QString& err)
{
    const QString t = text.trimmed();
    if (t.isEmpty() || t.compare(QStringLiteral("sel"), Qt::CaseInsensitive) == 0) {
        const QStringList sel = selectedScans(ctx);
        if (sel.isEmpty())
            err = QStringLiteral("Keine Scans gewählt.");
        return sel;
    }
    if (t.compare(QStringLiteral("all"), Qt::CaseInsensitive) == 0 || t.compare(QStringLiteral("alle"), Qt::CaseInsensitive) == 0) {
        QStringList all;
        for (const auto& ds : ctx.data().datasets())
            all << ds.datasetId;
        return all;
    }
    QStringList out;
    for (const QString& part : t.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        QString e;
        const QString id = resolveScan(ctx, part.trimmed(), e);
        if (id.isEmpty()) {
            err = e;
            return {};
        }
        out << id;
    }
    return out;
}

QString resolveGroup(const core::ApplicationContext& ctx, const QString& text, QString& err)
{
    const auto& groups = ctx.registration().groups();
    if (text.isEmpty()) {
        QSet<QString> gs;
        for (const QString& id : selectedScans(ctx))
            if (!ctx.registration().groupOf(id).isEmpty())
                gs.insert(ctx.registration().groupOf(id));
        if (gs.size() == 1)
            return *gs.begin();
        err = gs.isEmpty() ? QStringLiteral("Keine Gruppe angegeben und die gewählten Scans gehören zu keiner (Parameter „group“).")
                           : QStringLiteral("Die gewählten Scans gehören zu mehreren Gruppen; bitte „group“ angeben.");
        return {};
    }
    QStringList byName;
    for (const auto& g : groups) {
        if (g.id.compare(text, Qt::CaseInsensitive) == 0)
            return g.id;
        if (g.name.compare(text, Qt::CaseInsensitive) == 0)
            byName << g.id;
    }
    if (byName.size() == 1)
        return byName.first();
    err = byName.isEmpty() ? QStringLiteral("Gruppe „%1“ nicht gefunden.").arg(text)
                           : QStringLiteral("Gruppenname „%1“ ist nicht eindeutig; bitte die ID verwenden.").arg(text);
    return {};
}

// Transformationsparameter aus den Befehlsparametern. Nicht genannte Parameter behalten ihren bisherigen Wert.
// Fehlertext, leer = in Ordnung.
QString buildSpec(const core::ApplicationContext& ctx, const core::TransformSpec& current, const CommandArgs& a,
                  core::TransformSpec& out)
{
    const core::RegistrationManager& reg = ctx.registration();
    core::TransformSpec spec = current;
    if (a.contains(QStringLiteral("model"))) {
        const QString text = a.value(QStringLiteral("model")).toString();
        const core::ITransformModel* found = nullptr;
        for (const auto& m : reg.models())
            if (m->id().compare(text, Qt::CaseInsensitive) == 0 || m->name().compare(text, Qt::CaseInsensitive) == 0)
                found = m.get();
        if (!found && (text == QStringLiteral("6") || text.compare(QStringLiteral("starr"), Qt::CaseInsensitive) == 0))
            found = reg.model(QStringLiteral("rigid6"));
        if (!found && (text == QStringLiteral("4") || text.compare(QStringLiteral("vier"), Qt::CaseInsensitive) == 0))
            found = reg.model(QStringLiteral("four"));
        if (!found) {
            QStringList ids;
            for (const auto& m : reg.models())
                ids << m->id();
            return QStringLiteral("Transformationsart „%1“ unbekannt (möglich: %2).").arg(text, ids.join(QStringLiteral(", ")));
        }
        if (found->id() != spec.modelId) {
            std::vector<double> p;
            const core::ITransformModel* old = reg.model(spec.modelId);
            const base::Matrix4d m = old ? old->matrix(spec.params) : base::Matrix4d::Identity();
            if (found->fromMatrix(m, p)) {
                spec.modelId = found->id();
                spec.params = p;
            } else {
                spec = reg.identitySpec(found->id());
            }
        }
    }
    const core::ITransformModel* model = reg.model(spec.modelId);
    if (!model)
        return QStringLiteral("Transformationsart „%1“ unbekannt.").arg(spec.modelId);
    spec.params.resize(model->params().size(), 0.0);

    double angleFactor = kPi / 200.0;                      // Gon -> rad (Standard laut Einstellung)
    const int setUnit = ctx.settings().intValue(QStringLiteral("registration/angleUnit"));
    if (setUnit == 1)
        angleFactor = kPi / 180.0;
    if (a.contains(QStringLiteral("unit"))) {
        const QString u = a.value(QStringLiteral("unit")).toString().toLower();
        if (u == QLatin1String("gon") || u == QLatin1String("gon."))        angleFactor = kPi / 200.0;
        else if (u == QLatin1String("grad") || u == QLatin1String("deg"))   angleFactor = kPi / 180.0;
        else if (u == QLatin1String("rad"))                                 angleFactor = 1.0;
        else return QStringLiteral("Winkeleinheit „%1“ unbekannt (gon, grad, rad).").arg(u);
    }

    QSet<QString> known;
    const auto defs = model->params();
    for (size_t i = 0; i < defs.size(); ++i) {
        known.insert(defs[i].key);
        if (a.contains(defs[i].key)) {
            const double v = a.value(defs[i].key).toDouble();
            spec.params[i] = defs[i].isAngle ? v * angleFactor : v;
        }
    }
    for (const QString& key : {QStringLiteral("tx"), QStringLiteral("ty"), QStringLiteral("tz"), QStringLiteral("omega"),
                               QStringLiteral("phi"), QStringLiteral("kappa")})
        if (a.contains(key) && !known.contains(key))
            return QStringLiteral("Parameter „%1“ gehört nicht zur Art „%2“.").arg(key, model->id());
    out = spec;
    return {};
}

std::vector<CommandParam> transformParams(const QString& targetName, const QString& targetDesc, bool withKeep = false)
{
    using T = CommandParam::Type;
    std::vector<CommandParam> v = {{targetName, T::Text, targetDesc, false},
            {QStringLiteral("model"), T::Text, QStringLiteral("Transformationsart: rigid6 (starr) oder four (4 Parameter)"), false},
            {QStringLiteral("tx"), T::Number, QStringLiteral("Verschiebung X in m"), false},
            {QStringLiteral("ty"), T::Number, QStringLiteral("Verschiebung Y in m"), false},
            {QStringLiteral("tz"), T::Number, QStringLiteral("Verschiebung Z in m"), false},
            {QStringLiteral("omega"), T::Number, QStringLiteral("Drehung um X (nur rigid6)"), false},
            {QStringLiteral("phi"), T::Number, QStringLiteral("Drehung um Y (nur rigid6)"), false},
            {QStringLiteral("kappa"), T::Number, QStringLiteral("Drehung um Z"), false},
            {QStringLiteral("unit"), T::Text, QStringLiteral("Winkeleinheit: gon, grad oder rad (Standard: Einstellung)"), false}};
    if (withKeep)
        v.push_back({QStringLiteral("keep"), T::Bool,
                     QStringLiteral("Horizontale beibehalten (ja/nein). Bei ja sind Drehungen um X und Y (omega, phi) gesperrt."), false});
    return v;
}

// Neigungsanteil einer Matrix (Eintraege, die bei reiner Drehung um Z null bzw. eins sind).
std::array<double, 5> tiltOf(const base::Matrix4d& m)
{
    return {m(2, 0), m(2, 1), m(0, 2), m(1, 2), m(2, 2) - 1.0};
}


using pfreg::scanLabel;

// ---- Best-Fit ueber die Punktwolken (ICP) und gemeinsames Fenster ----------------------------------------------------

// Gleichmaessige Stichprobe der Punkte eines Scans in Scan-Koordinaten (mit Ursprung), hoechstens etwa maxPoints.
std::vector<double> samplePoints(const core::PointCloudDataset& ds, size_t maxPoints)
{
    std::vector<double> out;
    if (!ds.chunks.empty()) {
        size_t total = 0;
        for (const auto& c : ds.chunks)
            if (c)
                total += c->pointCount();
        const size_t stride = std::max<size_t>(1, total / std::max<size_t>(1, maxPoints));
        size_t counter = 0;
        for (const auto& c : ds.chunks) {
            if (!c)
                continue;
            const size_t n = c->pointCount();
            for (size_t i = 0; i < n; ++i, ++counter) {
                if (counter % stride)
                    continue;
                out.push_back(c->origin[0] + c->xyz[i * 3]);
                out.push_back(c->origin[1] + c->xyz[i * 3 + 1]);
                out.push_back(c->origin[2] + c->xyz[i * 3 + 2]);
            }
        }
    } else if (ds.octree) {
        // Die oberen Stufen des Octrees sind eine gleichmaessige, duenne Stichprobe: so viele Stufen, wie ins Budget passen.
        const auto& nodes = ds.octree->nodes();
        std::map<uint32_t, size_t> perLevel;
        for (const auto& n : nodes)
            perLevel[n.level] += n.pointCount;
        uint32_t maxLevel = 0;
        size_t cum = 0;
        bool first = true;
        for (const auto& kv : perLevel) {
            cum += kv.second;
            if (!first && cum > maxPoints)
                break;
            maxLevel = kv.first;
            first = false;
        }
        for (uint32_t id = 0; id < nodes.size(); ++id) {
            if (nodes[id].level > maxLevel)
                continue;
            const auto c = ds.octree->readNode(id);
            if (!c)
                continue;
            for (size_t i = 0; i < c->pointCount(); ++i) {
                out.push_back(c->origin[0] + c->xyz[i * 3]);
                out.push_back(c->origin[1] + c->xyz[i * 3 + 1]);
                out.push_back(c->origin[2] + c->xyz[i * 3 + 2]);
            }
        }
    }
    return out;
}

core::bestfit::Mat4 toMat4(const base::Matrix4d& m)
{
    core::bestfit::Mat4 r{};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            r[static_cast<size_t>(i * 4 + j)] = m(i, j);
    return r;
}

base::Matrix4d toEigen(const core::bestfit::Mat4& m)
{
    base::Matrix4d r;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            r(i, j) = m[static_cast<size_t>(i * 4 + j)];
    return r;
}

struct FitOptions {
    bool targets = false;          // Zielpunkte mit gleicher Nummer verwenden
    bool soll = true;              // dabei die Sollkoordinaten (Georeferenzierung) verwenden
    bool icp = false;              // Punktwolken verwenden
    QStringList moving;            // Scans, die bewegt werden duerfen (festgehaltene und nicht genannte bleiben stehen)
    double toleranceM = 0.0;       // Ausreisser-Grenze fuer die Zielpunkte (0 = aus)
    core::icp::Options icpOpt;
    bool preview = false;
};

// Zahl der Zielpunkte, mit denen sich rechnen laesst: in mindestens zwei Scans oder - mit Sollkoordinaten - in einem Scan
int usableTargetPoints(const core::ApplicationContext& ctx, bool withSoll = true)
{
    int count = 0;
    for (const pfreg::PointRow& r : pfreg::collectPointRows(ctx))
        count += r.use && (r.scans >= 2 || (withSoll && r.hasSoll && r.scans >= 1 && r.role == core::ControlRole::Transformation));
    return count;
}

// ICP ueber die Punktwolken. d: Zusatzbewegung je Scan aus einem vorherigen Schritt (wird ergaenzt). Fehlertext, leer = in Ordnung.
// Koordinatensystem automatisch aus den senkrechten Waenden erzeugen (nur ein neues System; die Punkte bleiben unveraendert)
QString createCoordinateSystemAuto(core::ApplicationContext& ctx, const QString& nameIn, QString& resultText)
{
    const size_t nds = ctx.data().datasets().size();
    if (nds == 0)
        return QStringLiteral("Das Projekt enthält keine Scans.");
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const size_t per = std::max<size_t>(50000, 1500000 / nds);
    std::vector<double> pts;
    for (const auto& ds : ctx.data().datasets()) {
        const std::vector<double> loc = samplePoints(ds, per);
        const base::Matrix4d M = ctx.registration().effective(ds.datasetId);
        for (size_t i = 0; i + 2 < loc.size(); i += 3) {
            pts.push_back(M(0, 0) * loc[i] + M(0, 1) * loc[i + 1] + M(0, 2) * loc[i + 2] + M(0, 3));
            pts.push_back(M(1, 0) * loc[i] + M(1, 1) * loc[i + 1] + M(1, 2) * loc[i + 2] + M(1, 3));
            pts.push_back(M(2, 0) * loc[i] + M(2, 1) * loc[i + 1] + M(2, 2) * loc[i + 2] + M(2, 3));
        }
    }
    const core::CoordinateFitResult r = core::fitCoordinateSystem(pts);
    QApplication::restoreOverrideCursor();
    if (!r.ok)
        return QString::fromStdString(r.message.empty() ? std::string("Es konnte kein Koordinatensystem bestimmt werden.") : r.message);
    const QString name = nameIn.trimmed().isEmpty() ? QStringLiteral("Automatisch %1").arg(ctx.coordinateSystems().counter() + 1) : nameIn.trimmed();
    const QString id = ctx.coordinateSystems().add(name, r.originX, r.originY, r.originZ, r.yawDeg, true);
    ctx.coordinateSystems().setActive(id);
    resultText = QStringLiteral("Koordinatensystem „%1“ erzeugt und aktiviert: Drehung %2°, Ursprung (intern) X %3  Y %4  Z %5, Sicherheit %6 %. "
                                "Boden bei Z %7, Decke bei Z %8.%9")
                     .arg(name).arg(r.yawDeg, 0, 'f', 3).arg(r.originX, 0, 'f', 3).arg(r.originY, 0, 'f', 3).arg(r.originZ, 0, 'f', 3)
                     .arg(r.confidence * 100.0, 0, 'f', 0).arg(r.floorZ, 0, 'f', 3).arg(r.ceilingZ, 0, 'f', 3)
                     .arg(r.message.empty() ? QString() : QStringLiteral(" Hinweis: ") + QString::fromStdString(r.message));
    return {};
}

QString runIcpStep(core::ApplicationContext& ctx, const FitOptions& o, std::map<QString, core::bestfit::Mat4>& d, QString& report,
                   std::map<QString, core::bestfit::Mat4>* icpOnly = nullptr)
{
    using namespace core;
    std::vector<QString> ids;
    for (const auto& ds : ctx.data().datasets())
        ids.push_back(ds.datasetId);
    if (ids.empty())
        return QStringLiteral("Das Projekt enthält keine Scans.");
    const core::RegistrationManager& reg = ctx.registration();
    QWidget* parent = ctx.windowHost() ? ctx.windowHost()->dialogParent() : nullptr;
    QProgressDialog prog(QStringLiteral("Punkte lesen …"), QStringLiteral("Abbrechen"), 0, 100, parent);
    prog.setWindowTitle(QStringLiteral("Best-Fit"));
    prog.setWindowModality(Qt::WindowModal);
    prog.setMinimumDuration(0);
    prog.setValue(0);
    QApplication::processEvents();

    std::vector<icp::ScanCloud> clouds(ids.size());
    int held = 0, free = 0;
    for (size_t i = 0; i < ids.size(); ++i) {
        if (prog.wasCanceled())
            return QStringLiteral("Abgebrochen. Es wurde nichts verändert.");
        const core::PointCloudDataset* ds = ctx.data().dataset(ids[i]);
        icp::ScanCloud& c = clouds[i];
        if (ds)
            c.xyz = samplePoints(*ds, 150000);
        const auto it = d.find(ids[i]);
        c.pose = bestfit::multiply(it != d.end() ? it->second : bestfit::identity(), toMat4(reg.effective(ids[i])));
        c.fixed = reg.isFixed(ids[i]) || !o.moving.contains(ids[i]);
        c.horizontal = reg.keepsHorizontal(ids[i]);
        // Standpunkt = Ursprung des Scan-Koordinatensystems (Standard von ScanCloud::station)
        (c.fixed ? held : free)++;
        prog.setValue(static_cast<int>(20 * (i + 1) / ids.size()));
        QApplication::processEvents();
    }
    if (free == 0)
        return QStringLiteral("Alle Scans sind festgehalten oder nicht gewählt: es gibt nichts zu berechnen.");

    const core::icp::Result res = core::icp::run(clouds, o.icpOpt, [&](int step, int total, const std::string& text) {
        const bool prep = text == "Punkte aufbereiten";
        prog.setLabelText(prep ? QStringLiteral("Punkte aufbereiten …") : QStringLiteral("Ausrichten, Durchlauf %1 von %2 …").arg(step + 1).arg(total));
        prog.setValue(prep ? 20 + static_cast<int>(10.0 * step / std::max(1, total)) : 30 + static_cast<int>(70.0 * step / std::max(1, total)));
        QApplication::processEvents();
        return !prog.wasCanceled();
    });
    prog.setValue(100);
    if (res.cancelled)
        return QStringLiteral("Abgebrochen. Es wurde nichts verändert.");

    const bool gon = ctx.settings().intValue(QStringLiteral("registration/angleUnit")) != 1;
    const QString angleUnit = gon ? QStringLiteral("gon") : QStringLiteral("°");
    const double angleFactor = gon ? 200.0 / 180.0 : 1.0;
    QStringList lines;
    lines << QStringLiteral("Punktwolken (ICP)");
    lines << QStringLiteral("Bewegliche Scans: %1, festgehalten oder nicht gewählt: %2. Punktabstand %3 cm, Suchradius %4 m bis %5 cm, %6 Durchläufe%7.")
                 .arg(free).arg(held).arg(o.icpOpt.spacing * 100.0, 0, 'f', 1).arg(o.icpOpt.startRadius, 0, 'f', 2)
                 .arg(o.icpOpt.endRadius * 100.0, 0, 'f', 1).arg(res.iterations)
                 .arg(res.converged ? QStringLiteral(" (zur Ruhe gekommen)") : QStringLiteral(" (nicht ganz zur Ruhe gekommen)"));
    lines << (o.icpOpt.orientNormals ? QStringLiteral("Normalen zum Standpunkt ausgerichtet: gegenüberliegende Wandseiten werden nicht zugeordnet.")
                                     : QStringLiteral("Normalenrichtung nicht beachtet (nur die Achse zählt)."));
    lines << QStringLiteral("Restabstand gesamt: %1 mm").arg(res.rms * 1000.0, 0, 'f', 1);
    lines << QString();
    lines << QStringLiteral("Scan | Überlappung | Restabstand | Verschiebung | Drehung");
    int computed = 0;
    for (size_t i = 0; i < ids.size(); ++i) {
        const icp::ScanResult& r = res.scans[i];
        if (clouds[i].fixed) {
            continue;
        } else if (r.computed) {
            lines << QStringLiteral("%1 | %2 % | %3 mm | %4 cm | %5 %6%7")
                         .arg(scanLabel(ctx, ids[i])).arg(r.overlap * 100.0, 0, 'f', 0).arg(r.rms * 1000.0, 0, 'f', 1)
                         .arg(r.shift * 100.0, 0, 'f', 1).arg(r.angleDeg * angleFactor, 0, 'f', 3).arg(angleUnit)
                         .arg(r.note.empty() ? QString() : QStringLiteral("  – ") + QString::fromStdString(r.note));
            const auto it = d.find(ids[i]);
            d[ids[i]] = bestfit::multiply(r.delta, it != d.end() ? it->second : bestfit::identity());
            if (icpOnly)
                (*icpOnly)[ids[i]] = r.delta;
            ++computed;
        } else {
            lines << QStringLiteral("%1 | NICHT BERECHNET: %2").arg(scanLabel(ctx, ids[i]), QString::fromStdString(r.note));
        }
    }
    if (computed == 0)
        lines << QStringLiteral("Kein Scan konnte ausgerichtet werden.");
    report = lines.join(QLatin1Char('\n'));
    return {};
}

void showReport(core::ApplicationContext& ctx, const QString& title, const QString& text)
{
    QWidget* parent = ctx.windowHost() ? ctx.windowHost()->dialogParent() : nullptr;
    QDialog dlg(parent);
    dlg.setWindowTitle(title);
    auto* lay = new QVBoxLayout(&dlg);
    auto* edit = new QPlainTextEdit(text);
    edit->setReadOnly(true);
    edit->setLineWrapMode(QPlainTextEdit::NoWrap);
    QFont f = edit->font();
    f.setStyleHint(QFont::Monospace);
    edit->setFont(f);
    lay->addWidget(edit);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Close);
    QObject::connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    QObject::connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    lay->addWidget(box);
    dlg.resize(760, 420);
    dlg.exec();
}

// Ergebnis eines Durchlaufs (fuer das Fenster und den Bericht)
struct FitOutput {
    bool hasTarget = false;
    pfreg::TargetFit target;
    QString icpText;
    int movedScans = 0;
    bool applied = false;
    QString reportId;
    bool reused = false;                             // Ergebnis aus der Vorschau uebernommen
    std::map<QString, core::bestfit::Mat4> deltas;   // Zusatzbewegung je Scan (Zielpunkte und ICP zusammen)
    QString sig;                                     // Kennung der Eingaben, fuer die das Ergebnis gilt (leer = nicht wiederverwendbar)
};

double angleOf(const core::bestfit::Mat4& m)
{
    const double tr = m[0] + m[5] + m[10];
    return std::acos(std::clamp((tr - 1.0) / 2.0, -1.0, 1.0)) * 180.0 / 3.14159265358979323846;
}

// Fuehrt Zielpunkte und/oder Punktwolken aus, wendet an (ausser Vorschau) und liefert den Bericht.
// Nach dem Anwenden wird ein PDF-Bericht im Projekt abgelegt (Projektbrowser > Registrierung > Berichte).
QString runFit(core::ApplicationContext& ctx, const FitOptions& o, QString& report, FitOutput* out = nullptr, const FitOutput* pre = nullptr)
{
    FitOutput local;
    FitOutput& R = out ? *out : local;
    R = FitOutput();
    QStringList sections;
    std::map<QString, core::bestfit::Mat4> d;
    if (pre) {
        // Ergebnis der Vorschau uebernehmen: nicht noch einmal rechnen
        if (o.targets && pre->hasTarget) {
            sections << pfreg::formatTargetFit(ctx, pre->target);
            R.target = pre->target;
            R.hasTarget = true;
        }
        if (o.icp) {
            sections << pre->icpText;
            R.icpText = pre->icpText;
        }
        d = pre->deltas;
        R.reused = true;
    } else {
        int targetSection = -1;
        if (o.targets) {
            // ohne ICP gleich mit Block-Ausrichtung auf die Sollkoordinaten; mit ICP erst danach (siehe unten)
            pfreg::TargetFit tf = pfreg::computeTargetFit(ctx, o.moving, o.toleranceM, o.soll, nullptr, !o.icp);
            if (!tf.error.isEmpty()) {
                if (!o.icp)
                    return tf.error;
                sections << QStringLiteral("Zielpunkte: %1\n(Schritt übersprungen)").arg(tf.error);
            } else {
                targetSection = static_cast<int>(sections.size());
                sections << pfreg::formatTargetFit(ctx, tf);
                d = tf.deltas;
                R.target = std::move(tf);
                R.hasTarget = true;
            }
        }
        if (o.icp) {
            QString rep;
            std::map<QString, core::bestfit::Mat4> icpOnly;
            const QString err = runIcpStep(ctx, o, d, rep, &icpOnly);
            if (!err.isEmpty())
                return err;
            sections << rep;
            R.icpText = rep;
            if (R.hasTarget) {
                // Restfehler der Zielpunkte fuer die Lage nach dem ICP (und, wenn noetig, der Ausrichtung auf die Sollkoordinaten)
                pfreg::TargetFit tf2 = pfreg::computeTargetFit(ctx, o.moving, o.toleranceM, o.soll, &icpOnly, true);
                if (tf2.error.isEmpty()) {
                    d = tf2.deltas;
                    sections[targetSection] = QStringLiteral("Zielpunkte, Lage nach den Punktwolken (ICP)\n") + pfreg::formatTargetFit(ctx, tf2);
                    R.target = std::move(tf2);
                }
            }
        }
    }
    R.deltas = d;
    int movedScans = 0;
    for (const auto& kv : d)
        movedScans += kv.second != core::bestfit::identity();
    R.movedScans = movedScans;

    if (!o.preview && movedScans > 0) {
        // Lage der Standpunkte vorher (fuer den Bericht)
        const core::RegistrationManager& reg = ctx.registration();
        std::vector<pfreg::ScanPose> poses;
        std::vector<base::Matrix4d> before;
        for (const auto& ds : ctx.data().datasets()) {
            const base::Matrix4d M = reg.effective(ds.datasetId);
            before.push_back(M);
            pfreg::ScanPose p;
            p.label = scanLabel(ctx, ds.datasetId);
            p.fixed = reg.isFixed(ds.datasetId);
            p.bx = M(0, 3); p.by = M(1, 3); p.bz = M(2, 3);
            const auto it = d.find(ds.datasetId);
            p.angleDeg = it != d.end() ? angleOf(it->second) : 0.0;
            poses.push_back(p);
        }
        QStringList skipped;
        {
            core::UndoStack::Scope undo(&ctx.undo(), QStringLiteral("registration"), QStringLiteral("Best-Fit-Registrierung"));
            for (const auto& kv : d)
                skipped << ctx.registration().applyWorldDelta({kv.first}, toEigen(kv.second));
        }
        R.applied = true;
        QString applied = QStringLiteral("Angewendet auf %1 Scans. Mit Strg+Z in einem Schritt rückgängig zu machen.").arg(movedScans);
        if (R.reused)
            applied += QStringLiteral("\nDas Ergebnis der Vorschau wurde übernommen (nicht neu gerechnet).");
        if (!skipped.isEmpty())
            applied += QStringLiteral("\nNicht verändert (Neigung gesperrt): ") + skipped.join(QStringLiteral(", "));

        // Bericht (PDF) im Projekt ablegen
        size_t k = 0;
        for (const auto& ds : ctx.data().datasets()) {
            const base::Matrix4d M = ctx.registration().effective(ds.datasetId);
            pfreg::ScanPose& p = poses[k];
            p.ax = M(0, 3); p.ay = M(1, 3); p.az = M(2, 3);
            double diff = 0;
            for (int i = 0; i < 4; ++i)
                for (int j = 0; j < 4; ++j)
                    diff = std::max(diff, std::fabs(M(i, j) - before[k](i, j)));
            p.moved = diff > 1e-12;
            ++k;
        }
        pfreg::ReportInput in;
        in.title = QStringLiteral("Registrierungsbericht");
        QStringList methods;
        const bool withSoll = R.hasTarget && R.target.useSoll;
        if (o.targets && R.hasTarget)
            methods << (withSoll ? QStringLiteral("Zielpunkte mit Sollkoordinaten (Georeferenzierung)") : QStringLiteral("Zielpunkte mit gleicher Nummer"));
        if (o.icp)
            methods << QStringLiteral("Punktwolken (ICP)");
        in.method = methods.join(QStringLiteral(" und "));
        in.parameters << QStringLiteral("Bewegliche Scans: %1 von %2, festgehaltene: %3")
                             .arg(o.moving.size()).arg(ctx.data().datasets().size()).arg(ctx.registration().fixedScans().size());
        if (o.targets && R.hasTarget)
            in.parameters << (o.toleranceM > 0 ? QStringLiteral("Ausreißer-Grenze: %1 mm").arg(o.toleranceM * 1000.0, 0, 'f', 1)
                                               : QStringLiteral("Ausreißer-Grenze: aus"));
        if (o.icp)
            in.parameters << QStringLiteral("ICP: Punktabstand %1 cm, Suchradius %2 m bis %3 cm, höchstens %4 Durchläufe, Normalen zum Standpunkt %5")
                                 .arg(o.icpOpt.spacing * 100.0, 0, 'f', 1).arg(o.icpOpt.startRadius, 0, 'f', 2)
                                 .arg(o.icpOpt.endRadius * 100.0, 0, 'f', 1).arg(o.icpOpt.iterations)
                                 .arg(o.icpOpt.orientNormals ? QStringLiteral("ausgerichtet") : QStringLiteral("nicht beachtet"));
        if (R.hasTarget)
            in.target = &R.target;
        in.icpText = R.icpText;
        in.poses = std::move(poses);
        if (!skipped.isEmpty())
            in.remarks << QStringLiteral("Nicht verändert (Neigung gesperrt): ") + skipped.join(QStringLiteral(", "));
        // Schnittbilder vorher/nachher: zeigen, ob die Registrierung gepasst hat
        if (ctx.settings().boolValue(QStringLiteral("registration/reportSections")) && ctx.sections().reportRenderer()
            && !ctx.sections().sections().empty()) {
            core::SectionManager::Transforms tb, ta;
            size_t kk = 0;
            for (const auto& ds : ctx.data().datasets()) {
                tb.emplace_back(ds.datasetId, before[kk]);
                ta.emplace_back(ds.datasetId, ctx.registration().effective(ds.datasetId));
                ++kk;
            }
            QElapsedTimer sectionTimer;
            sectionTimer.start();
            size_t secNo = 0;
            const size_t secTotal = ctx.sections().sections().size();
            for (const core::Section& sec : ctx.sections().sections()) {
                ++secNo;
                if (ctx.windowHost()) {
                    ctx.windowHost()->showStatusMessage(QStringLiteral("Schnittbilder für den Bericht werden berechnet … (%1 von %2: %3)")
                                                            .arg(secNo).arg(secTotal).arg(sec.name));
                    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                }
                pfreg::SectionPicture pic;
                pic.name = sec.name; pic.z = sec.z; pic.width = sec.width;
                pic.vertical = sec.kind == 1; pic.azimuth = sec.azimuth;
                pic.length = sec.u1 - sec.u0; pic.z0 = sec.z0; pic.z1 = sec.z1;
                if (ctx.sections().reportRenderer()(sec.id, tb, ta, 1000, 720, pic.beforePng, pic.afterPng))
                    in.sections.push_back(std::move(pic));
            }
            applied += QStringLiteral("\nSchnittbilder für den Bericht: %1 Seiten in %2 s berechnet.")
                           .arg(in.sections.size()).arg(sectionTimer.elapsed() / 1000.0, 0, 'f', 1);
        }
        const QByteArray pdf = pfreg::buildRegistrationPdf(ctx, in);
        if (!pdf.isEmpty()) {
            const QString name = QStringLiteral("Registrierung %1").arg(QDateTime::currentDateTime().toString(QStringLiteral("dd.MM.yyyy HH:mm")))
                                 + (withSoll ? QStringLiteral(" (Sollkoordinaten)") : QString());
            R.reportId = ctx.reports().add(name, QStringLiteral("registration"), pdf);
            applied += QStringLiteral("\nBericht „%1“ (PDF) liegt im Projektbrowser unter Registrierung > Berichte.").arg(name);
        } else {
            applied += QStringLiteral("\nDer PDF-Bericht konnte nicht erstellt werden.");
        }
        sections << applied;
    } else if (o.preview) {
        sections << QStringLiteral("Vorschau: es wurde nichts verändert.");
    } else {
        sections << QStringLiteral("Es gab nichts anzuwenden.");
    }
    report = sections.join(QStringLiteral("\n\n"));
    return {};
}

// Hinweis, wenn die Tabelle keine Restfehler gegen Sollkoordinaten enthalten kann
QString resultNote(const pfreg::TargetFit& F)
{
    int withResult = 0;
    for (const pfreg::PointRow& r : F.rows)
        withResult += r.computed && r.hasVector;
    if (withResult > 0)
        return {};
    return QStringLiteral("\nKeine Restfehler gegen Sollkoordinaten in der Tabelle: Sollkoordinaten verwenden = %1, Zielpunkte mit Soll als Transformationspunkt: %2, "
                          "nur Passpunkt: %3, Zeilen gesamt: %4.")
        .arg(F.useSoll ? QStringLiteral("ja") : QStringLiteral("nein")).arg(F.sollTransformation).arg(F.sollCheck).arg(F.rows.size());
}

// Kurzfassung der Restfehler fuer die Zeile unter der Passpunkt-Tabelle
QString summaryLine(const pfreg::TargetFit& F)
{
    auto mm = [](double m) { return QString::number(m * 1000.0, 'f', 1); };
    QStringList parts;
    if (F.useSoll && F.statTransformation.observations > 0)
        parts << QStringLiteral("Transformationspunkte: ") + pfreg::formatGroupStats(F.statTransformation);
    if (F.useSoll && F.statCheck.observations > 0)
        parts << QStringLiteral("Passpunkte (Kontrolle): ") + pfreg::formatGroupStats(F.statCheck);
    for (const pfreg::ScanRow& s : F.scans)
        if (!s.fixed && !s.computed && s.observations > 0)
            parts.prepend(QStringLiteral("ACHTUNG: %1 lässt sich nicht berechnen (%2); seine Restfehler gelten für die unveränderte Lage.")
                              .arg(s.label, s.note.isEmpty() ? QStringLiteral("Grund siehe Reiter Ergebnis") : s.note));
    if (F.blockApplied)
        parts.prepend(QStringLiteral("Die Scans lassen sich einzeln nicht berechnen (je Scan zu wenige Zielpunkte); sie werden als starrer Block auf die "
                                     "Sollkoordinaten ausgerichtet (%1 Zielpunkte, Verschiebung %2 m, Drehung %3°).")
                          .arg(F.blockPoints).arg(F.blockShiftM, 0, 'f', 3).arg(F.blockAngleDeg, 0, 'f', 3));
    parts << QStringLiteral("Restfehler der Zielpunkte untereinander: %1 mm").arg(mm(F.rmsM));
    if (F.rejected > 0)
        parts << QStringLiteral("%1 Ausreißer ausgeschlossen").arg(F.rejected);
    return parts.join(QStringLiteral("\n"));
}

// Fenster: Verfahren, Passpunkte und Parameter waehlen, Vorschau mit Restfehlern, anwenden.
void fitDialog(core::ApplicationContext& ctx)
{
    QWidget* parent = ctx.windowHost() ? ctx.windowHost()->dialogParent() : nullptr;
    QSettings st("PointForge", "PointForge");
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("Best-Fit-Registrierung"));
    dlg.setProperty("helpTopic", QStringLiteral("best-fit"));
    dlg.resize(1080, 720);
    auto* lay = new QVBoxLayout(&dlg);
    auto* tabs = new QTabWidget;
    lay->addWidget(tabs, 1);

    // ---- Reiter "Verfahren" ----
    auto* pageMethod = new QWidget;
    auto* lay0 = new QVBoxLayout(pageMethod);
    const int usable = usableTargetPoints(ctx);
    auto* gMethod = new QGroupBox(QStringLiteral("Verfahren"));
    auto* lm = new QVBoxLayout(gMethod);
    auto* cbTargets = new QCheckBox(QStringLiteral("Zielpunkte verwenden"));
    auto* lblTargets = new QLabel;
    lblTargets->setWordWrap(true);
    lblTargets->setStyleSheet(QStringLiteral("color: gray;"));
    if (usable > 0) {
        cbTargets->setChecked(st.value("bestfit/targets", true).toBool());
        lblTargets->setText(QStringLiteral("%1 Zielpunkte, mit denen sich rechnen lässt (gleiche Nummer in mindestens zwei Scans, "
                                           "oder ein Scan mit Sollkoordinaten). Siehe Reiter „Passpunkte“.").arg(usable));
    } else {
        cbTargets->setEnabled(false);
        cbTargets->setChecked(false);
        lblTargets->setText(QStringLiteral("Keine Zielpunkte vorhanden (Ziele mit gleicher Punktnummer in mindestens zwei Scans)."));
    }
    auto* cbIcp = new QCheckBox(QStringLiteral("Punktwolken verwenden (ICP)"));
    cbIcp->setChecked(st.value("bestfit/icp", true).toBool() || usable == 0);
    cbIcp->setToolTip(QStringLiteral("Richtet die Scans über ihre Punkte aufeinander aus. Brauchen eine grobe Startlage und überlappende Bereiche."));
    lm->addWidget(cbTargets);
    lm->addWidget(lblTargets);
    lm->addWidget(cbIcp);
    lay0->addWidget(gMethod);

    auto* gScans = new QGroupBox(QStringLiteral("Scans"));
    auto* ls = new QVBoxLayout(gScans);
    auto* rbAll = new QRadioButton(QStringLiteral("Alle Scans bewegen (festgehaltene bleiben als Referenz)"));
    auto* rbSel = new QRadioButton(QStringLiteral("Nur die gewählten Scans bewegen (alle anderen bleiben als Referenz)"));
    const QStringList selected = selectedScans(ctx);
    rbSel->setEnabled(!selected.isEmpty());
    rbAll->setChecked(true);
    int fixedCount = 0;
    for (const auto& ds : ctx.data().datasets())
        fixedCount += ctx.registration().isFixed(ds.datasetId);
    auto* lblFixed = new QLabel(QStringLiteral("Festgehaltene Scans: %1 von %2. Ohne festgehaltenen Scan wird frei ausgeglichen "
                                               "und der Block bleibt möglichst nah an seiner bisherigen Lage (mit Sollkoordinaten "
                                               "richtet er sich nach diesen).")
                                    .arg(fixedCount).arg(ctx.data().datasets().size()));
    lblFixed->setWordWrap(true);
    lblFixed->setStyleSheet(QStringLiteral("color: gray;"));
    ls->addWidget(rbAll);
    ls->addWidget(rbSel);
    ls->addWidget(lblFixed);
    lay0->addWidget(gScans);

    auto* gTol = new QGroupBox(QStringLiteral("Zielpunkte"));
    auto* ft = new QFormLayout(gTol);
    auto* spTol = new QDoubleSpinBox;
    spTol->setRange(0.0, 10000.0);
    spTol->setDecimals(1);
    spTol->setSuffix(QStringLiteral(" mm"));
    spTol->setSpecialValueText(QStringLiteral("aus"));
    spTol->setValue(st.value("bestfit/tolMm", 0.0).toDouble());
    spTol->setToolTip(QStringLiteral("Beobachtungen mit größerem Restfehler werden als Ausreißer ausgeschlossen (aus = nichts ausschließen)."));
    ft->addRow(QStringLiteral("Ausreißer-Grenze:"), spTol);
    lay0->addWidget(gTol);

    auto* gIcp = new QGroupBox(QStringLiteral("Punktwolken (ICP)"));
    auto* fi = new QFormLayout(gIcp);
    auto* spSpacing = new QDoubleSpinBox;
    spSpacing->setRange(0.5, 100.0);
    spSpacing->setDecimals(1);
    spSpacing->setSuffix(QStringLiteral(" cm"));
    spSpacing->setValue(st.value("bestfit/spacingCm", 5.0).toDouble());
    spSpacing->setToolTip(QStringLiteral("Abstand der verwendeten Punkte. Kleiner = genauer, aber langsamer."));
    auto* spStart = new QDoubleSpinBox;
    spStart->setRange(0.05, 50.0);
    spStart->setDecimals(2);
    spStart->setSuffix(QStringLiteral(" m"));
    spStart->setValue(st.value("bestfit/startM", 1.0).toDouble());
    spStart->setToolTip(QStringLiteral("So weit dürfen die Scans zu Beginn auseinanderliegen. Größer fängt größere Abweichungen auf, kann aber falsch einrasten."));
    auto* spEnd = new QDoubleSpinBox;
    spEnd->setRange(1.0, 500.0);
    spEnd->setDecimals(1);
    spEnd->setSuffix(QStringLiteral(" cm"));
    spEnd->setValue(st.value("bestfit/endCm", 10.0).toDouble());
    spEnd->setToolTip(QStringLiteral("Suchradius am Ende. Mindestens der doppelte Punktabstand ist sinnvoll."));
    auto* spIter = new QSpinBox;
    spIter->setRange(5, 500);
    spIter->setValue(st.value("bestfit/iterations", 40).toInt());
    auto* cbOrient = new QCheckBox(QStringLiteral("Normalen zum Standpunkt ausrichten (Richtung beachten)"));
    cbOrient->setChecked(st.value("bestfit/orient", true).toBool());
    cbOrient->setToolTip(QStringLiteral(
        "Die Normale jeder Fläche zeigt zum Scanner hin. Zwei Stellen aus verschiedenen Scans werden nur einander zugeordnet, "
        "wenn ihre Normalen gleich gerichtet sind, die Flächen also zur selben Seite schauen. So werden gegenüberliegende "
        "Seiten einer Wand (links/rechts) oder einer Decke (oben/unten) nicht übereinandergelegt. "
        "Aus: Es zählt nur die Achse der Normale, nicht ihre Richtung."));
    fi->addRow(QStringLiteral("Punktabstand:"), spSpacing);
    fi->addRow(QStringLiteral("Suchradius am Anfang:"), spStart);
    fi->addRow(QStringLiteral("Suchradius am Ende:"), spEnd);
    fi->addRow(QStringLiteral("Durchläufe (höchstens):"), spIter);
    fi->addRow(cbOrient);
    lay0->addWidget(gIcp);
    lay0->addStretch(1);
    tabs->addTab(pageMethod, QStringLiteral("Verfahren"));

    // ---- Reiter "Passpunkte" ----
    auto* pagePts = new QWidget;
    auto* lay1 = new QVBoxLayout(pagePts);
    auto* cbSoll = new QCheckBox(QStringLiteral("Sollkoordinaten verwenden (auf die bekannten Koordinaten ausrichten)"));
    cbSoll->setChecked(st.value("bestfit/soll", true).toBool());
    cbSoll->setToolTip(QStringLiteral("Zielpunkte mit Sollkoordinaten und der Art „Transformationspunkt“ liegen fest; die Scans werden darauf ausgerichtet. "
                                      "„Nur Passpunkt“ geht nicht in die Berechnung ein, sein Restfehler wird nur gezeigt."));
    auto* lblPts = new QLabel(QStringLiteral(
        "Art und Verwenden lassen sich je Punkt ändern. Nach einer Vorschau stehen die Restfehler (nachher minus Soll) in der Tabelle; "
        "bei jeder Änderung werden sie für die Zielpunkte sofort neu gerechnet. Die Einstellungen gelten für das Projekt."));
    lblPts->setWordWrap(true);
    lblPts->setStyleSheet(QStringLiteral("color: gray;"));
    auto* table = new QTableWidget;
    auto* lblSummary = new QLabel;
    lblSummary->setWordWrap(true);
    std::function<void()> recompute;               // gesetzt weiter unten: Restfehler der Zielpunkte neu rechnen
    pfreg::setupPointTable(table, [&recompute, &dlg] {
        // nicht im Signal der Tabelle selbst neu aufbauen
        QTimer::singleShot(0, &dlg, [&recompute] {
            if (recompute)
                recompute();
        });
    });
    auto* bEditSoll = new QPushButton(QStringLiteral("Sollkoordinaten bearbeiten …"));
    lay1->addWidget(cbSoll);
    lay1->addWidget(lblPts);
    lay1->addWidget(table, 1);
    lay1->addWidget(lblSummary);
    auto* rowPts = new QHBoxLayout;
    rowPts->addWidget(bEditSoll);
    rowPts->addStretch(1);
    lay1->addLayout(rowPts);
    tabs->addTab(pagePts, QStringLiteral("Passpunkte"));

    // ---- Reiter "Ergebnis" ----
    auto* edit = new QPlainTextEdit;
    edit->setReadOnly(true);
    edit->setLineWrapMode(QPlainTextEdit::NoWrap);
    QFont mono = edit->font();
    mono.setStyleHint(QFont::Monospace);
    edit->setFont(mono);
    edit->setPlaceholderText(QStringLiteral("Hier erscheint der Bericht nach „Vorschau“ oder „Anwenden“."));
    tabs->addTab(edit, QStringLiteral("Ergebnis"));

    auto* box = new QDialogButtonBox;
    QPushButton* bPreview = box->addButton(QStringLiteral("Vorschau"), QDialogButtonBox::ActionRole);
    QPushButton* bApply = box->addButton(QStringLiteral("Anwenden"), QDialogButtonBox::ActionRole);
    box->addButton(QStringLiteral("Schließen"), QDialogButtonBox::RejectRole);
    bApply->setToolTip(QStringLiteral("Rechnet, verschiebt die Scans (ein Rückgängig-Schritt) und legt einen PDF-Bericht im Projekt ab."));
    lay->addWidget(box);

    auto reloadTable = [&] { pfreg::fillPointTable(table, pfreg::collectPointRows(ctx)); };
    reloadTable();

    auto refresh = [&] {
        gTol->setEnabled(cbTargets->isChecked());
        gIcp->setEnabled(cbIcp->isChecked());
        cbSoll->setEnabled(cbTargets->isChecked() && ctx.controlPoints().count() > 0);
        const bool any = cbTargets->isChecked() || cbIcp->isChecked();
        bPreview->setEnabled(any);
        bApply->setEnabled(any);
    };
    QObject::connect(cbTargets, &QCheckBox::toggled, &dlg, refresh);
    QObject::connect(cbIcp, &QCheckBox::toggled, &dlg, refresh);
    refresh();

    auto gather = [&](bool preview) {
        FitOptions o;
        o.targets = cbTargets->isEnabled() && cbTargets->isChecked();
        o.soll = cbSoll->isEnabled() && cbSoll->isChecked();
        o.icp = cbIcp->isChecked();
        o.preview = preview;
        o.toleranceM = spTol->value() / 1000.0;
        o.icpOpt.spacing = spSpacing->value() / 100.0;
        o.icpOpt.startRadius = spStart->value();
        o.icpOpt.endRadius = spEnd->value() / 100.0;
        o.icpOpt.iterations = spIter->value();
        o.icpOpt.orientNormals = cbOrient->isChecked();
        if (rbSel->isChecked() && !selected.isEmpty()) {
            o.moving = selected;
        } else {
            for (const auto& ds : ctx.data().datasets())
                o.moving << ds.datasetId;
        }
        return o;
    };
    auto saveSettings = [&] {
        st.setValue("bestfit/targets", cbTargets->isChecked());
        st.setValue("bestfit/soll", cbSoll->isChecked());
        st.setValue("bestfit/icp", cbIcp->isChecked());
        st.setValue("bestfit/tolMm", spTol->value());
        st.setValue("bestfit/spacingCm", spSpacing->value());
        st.setValue("bestfit/startM", spStart->value());
        st.setValue("bestfit/endCm", spEnd->value());
        st.setValue("bestfit/iterations", spIter->value());
        st.setValue("bestfit/orient", cbOrient->isChecked());
    };

    // Kennung aller Eingaben der Rechnung: gleiche Kennung = das gespeicherte Ergebnis der Vorschau gilt noch
    auto signature = [&](const FitOptions& o) {
        QStringList p;
        p << QString::number(o.targets) << QString::number(o.soll) << QString::number(o.icp) << QString::number(o.toleranceM, 'g', 12)
          << o.moving.join(QLatin1Char(','));
        if (o.icp)
            p << QString::number(o.icpOpt.spacing, 'g', 12) << QString::number(o.icpOpt.startRadius, 'g', 12)
              << QString::number(o.icpOpt.endRadius, 'g', 12) << QString::number(o.icpOpt.iterations) << QString::number(o.icpOpt.orientNormals);
        for (const pfreg::PointRow& r : pfreg::collectPointRows(ctx))
            p << QStringLiteral("%1/%2/%3/%4/%5/%6/%7/%8/%9/%10/%11/%12")
                     .arg(r.number).arg(r.use).arg(static_cast<int>(r.role)).arg(r.sigmaMm, 0, 'g', 10).arg(r.hasSoll)
                     .arg(r.sx, 0, 'g', 12).arg(r.sy, 0, 'g', 12).arg(r.sz, 0, 'g', 12).arg(r.scans)
                     .arg(r.mx, 0, 'g', 12).arg(r.my, 0, 'g', 12).arg(r.mz, 0, 'g', 12);
        for (const auto& ds : ctx.data().datasets()) {
            const base::Matrix4d M = ctx.registration().effective(ds.datasetId);
            p << QStringLiteral("%1/%2/%3/%4/%5").arg(ds.datasetId).arg(ctx.registration().isFixed(ds.datasetId))
                     .arg(M(0, 3), 0, 'g', 14).arg(M(1, 3), 0, 'g', 14).arg(M(2, 3), 0, 'g', 14);
        }
        p << QString::number(ctx.targets().targets().size());
        return p.join(QLatin1Char('|'));
    };
    FitOutput cache;                                  // letztes Ergebnis (Vorschau oder Neurechnung der Zielpunkte)

    // Zielpunkte neu rechnen (ohne Punktwolken, ohne etwas zu veraendern), wenn Art, Verwenden oder eine Einstellung geaendert wurde:
    // die Restfehler in der Tabelle stimmen dann sofort wieder.
    recompute = [&] {
        pfreg::commitPointTable(ctx, table);
        const FitOptions o = gather(true);
        if (!o.targets) {
            reloadTable();
            lblSummary->setText(QStringLiteral("Zielpunkte sind nicht gewählt."));
            return;
        }
        const pfreg::TargetFit tf = pfreg::computeTargetFit(ctx, o.moving, o.toleranceM, o.soll, nullptr, !o.icp);
        if (!tf.error.isEmpty()) {
            reloadTable();
            lblSummary->setText(tf.error);
            return;
        }
        pfreg::fillPointTable(table, tf.rows);
        if (!o.icp) {
            cache = FitOutput();
            cache.hasTarget = true;
            cache.target = tf;
            cache.deltas = tf.deltas;
            cache.sig = signature(o);
        }
        lblSummary->setText(summaryLine(tf) + resultNote(tf) + (o.icp ? QStringLiteral("\n(Zielpunkte neu gerechnet; die Punktwolken (ICP) werden erst bei „Vorschau“ gerechnet.)") : QString()));
        if (!o.icp)
            edit->setPlainText(pfreg::formatTargetFit(ctx, tf));
    };
    QObject::connect(cbSoll, &QCheckBox::toggled, &dlg, [&recompute](bool) { if (recompute) recompute(); });
    QObject::connect(spTol, QOverload<double>::of(&QDoubleSpinBox::valueChanged), &dlg, [&recompute](double) { if (recompute) recompute(); });
    QObject::connect(rbAll, &QRadioButton::toggled, &dlg, [&recompute](bool) { if (recompute) recompute(); });
    QObject::connect(cbTargets, &QCheckBox::toggled, &dlg, [&recompute](bool) { if (recompute) recompute(); });

    QString finalText;
    bool applied = false;
    // Rechnen (Vorschau oder Anwenden); das Fenster bleibt bei der Vorschau offen
    auto run = [&](bool preview) {
        pfreg::commitPointTable(ctx, table);                     // Art und Verwenden in den Bestand
        const FitOptions o = gather(preview);
        if (!o.targets && !o.icp)
            return;
        saveSettings();
        QString report;
        FitOutput out;
        QString err;
        const QString sig = signature(o);
        const bool canReuse = !preview && !cache.sig.isEmpty() && cache.sig == sig;
        QApplication::setOverrideCursor(Qt::WaitCursor);
        try {
            err = runFit(ctx, o, report, &out, canReuse ? &cache : nullptr);
        } catch (const std::exception& e) {
            err = QStringLiteral("Die Rechnung ist abgebrochen: %1").arg(QString::fromUtf8(e.what()));
        }
        QApplication::restoreOverrideCursor();
        if (preview && err.isEmpty()) {
            cache = out;
            cache.sig = sig;
        }
        const QString text = err.isEmpty() ? report : err;
        edit->setPlainText(text);
        ctx.log(text);
        if (out.hasTarget) {
            pfreg::fillPointTable(table, out.target.rows);
            QString sum = summaryLine(out.target) + resultNote(out.target);
            if (preview)
                sum = QStringLiteral("Vorschau vom %1 (nichts verändert):\n").arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"))) + sum;
            if (o.icp)
                sum += QStringLiteral("\nDie Restfehler gelten für den Schritt Zielpunkte; die Punktwolken (ICP) verschieben die Scans danach noch (siehe Reiter Ergebnis).");
            if (!err.isEmpty())
                sum = err + QLatin1Char('\n') + sum;
            lblSummary->setText(sum);
        } else {
            reloadTable();
            lblSummary->setText(err.isEmpty() ? QStringLiteral("Keine Zielpunkte in der Rechnung.") : err);
        }
        if (preview || !err.isEmpty()) {
            tabs->setCurrentIndex(out.hasTarget ? 1 : 2);
        } else {
            finalText = text;
            applied = true;
            dlg.accept();
        }
    };
    QObject::connect(bPreview, &QPushButton::clicked, &dlg, [&] { run(true); });
    QObject::connect(bApply, &QPushButton::clicked, &dlg, [&] { run(false); });
    QObject::connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    QObject::connect(bEditSoll, &QPushButton::clicked, &dlg, [&] {
        pfreg::commitPointTable(ctx, table);
        pfreg::editControlPoints(ctx);
        reloadTable();
        cbSoll->setEnabled(cbTargets->isChecked() && ctx.controlPoints().count() > 0);
        recompute();
    });

    dlg.exec();
    if (applied)
        showReport(ctx, QStringLiteral("Best-Fit-Registrierung"), finalText);
}
}  // namespace

bool RegistrationModule::initialize(core::ApplicationContext&)
{
    return true;
}

void RegistrationModule::registerCommands(core::CommandRegistry& reg)
{
    using Enabled = std::function<bool(const core::ApplicationContext&)>;
    auto add = [&reg](const char* id, const char* title, const char* tip, const char* group, int order,
                      std::function<void(core::ApplicationContext&)> run, Enabled enabled,
                      QStringList aliases = {}, std::vector<CommandParam> params = {},
                      std::function<QString(core::ApplicationContext&, const CommandArgs&)> runArgs = {}) {
        core::CommandDescriptor c;
        c.id = QString::fromLatin1(id);
        c.title = QString::fromUtf8(title);
        c.tooltip = QString::fromUtf8(tip);
        c.menuPath = QStringLiteral("Registrieren/") + c.title;
        c.ribbonTab = QStringLiteral("register");
        c.ribbonGroup = QString::fromUtf8(group);
        c.order = order;
        c.aiCallable = static_cast<bool>(runArgs);
        c.execute = std::move(run);
        c.isEnabled = std::move(enabled);
        c.aliases = std::move(aliases);
        c.params = std::move(params);
        c.executeArgs = std::move(runArgs);
        reg.registerCommand(std::move(c));
    };
    const Enabled hasScans = [](const core::ApplicationContext& ctx) { return !ctx.data().datasets().empty(); };
    const Enabled hasGroups = [](const core::ApplicationContext& ctx) { return !ctx.registration().groups().empty(); };
    using T = CommandParam::Type;

    add("register.transform", "Transformation …",
        "Transformationsart und Parameter des gewählten Scans einstellen", "Transformation", 10,
        [](core::ApplicationContext& ctx) {
            const QStringList scans = selectedScans(ctx);
            if (scans.size() != 1) {
                info(ctx, scans.isEmpty() ? QStringLiteral("Bitte einen Scan wählen (Viewer: Auswahl, oder im Projektbrowser).")
                                          : QStringLiteral("Bitte genau einen Scan wählen. Für mehrere Scans eine Registriergruppe anlegen."));
                return;
            }
            ctx.windowHost()->openTransformDialog(scans.first(), false);
        }, hasScans, {QStringLiteral("trafo"), QStringLiteral("tr")}, transformParams(QStringLiteral("scan"), QStringLiteral("Scan: ID (D0001) oder Name; leer = gewählter Scan"), true),
        [](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
            QString err;
            const QString scan = resolveScan(ctx, a.value(QStringLiteral("scan")).toString(), err);
            if (scan.isEmpty())
                return err;
            const core::ScanRegistration* r = ctx.registration().registration(scan);
            const core::TransformSpec current = r ? r->own : ctx.registration().identitySpec(core::RegistrationManager::defaultModelId());
            core::TransformSpec spec;
            err = buildSpec(ctx, current, a, spec);
            if (!err.isEmpty())
                return err;
            if (a.contains(QStringLiteral("keep")))
                ctx.registration().setKeepHorizontal({scan}, a.value(QStringLiteral("keep")).toBool());
            if (ctx.registration().keepsHorizontal(scan)) {        // vorhandene Neigung bleibt, eine Aenderung ist gesperrt
                const auto before = tiltOf(ctx.registration().matrixOf(current));
                const auto after = tiltOf(ctx.registration().matrixOf(spec));
                for (size_t i = 0; i < before.size(); ++i)
                    if (std::abs(before[i] - after[i]) > 1e-9)
                        return QStringLiteral("Der Scan ist auf „Horizontale beibehalten“ gestellt: Neigung (omega, phi) lässt sich nicht ändern. "
                                              "Mit keep=nein aufheben.");
            }
            if (!ctx.registration().setScanTransform(scan, spec))
                return QStringLiteral("Der Scan ist festgehalten (Referenz) und lässt sich nicht ändern. Mit register.unfix aufheben.");
            const base::Vec3d o = ctx.registration().origin(scan);
            ctx.log(QStringLiteral("Transformation gesetzt. Standpunkt: X %1  Y %2  Z %3")
                        .arg(o[0], 0, 'f', 3).arg(o[1], 0, 'f', 3).arg(o[2], 0, 'f', 3));
            return {};
        });

    add("register.coordsystem", "Koordinatensystem automatisch erzeugen …",
        "Erzeugt aus den senkrechten Wänden ein Koordinatensystem: X- und Y-Achse parallel zu den Wänden, Ursprung in der linken unteren Ecke des Grundrisses, "
        "Z = 0 auf dem Boden. Die Punkte behalten ihre internen Koordinaten; das neue System wird aktiviert und gilt für Anzeige, Schnitte und später den Export.",
        "Transformation", 14,
        [](core::ApplicationContext& ctx) {
            QString text;
            const QString err = createCoordinateSystemAuto(ctx, {}, text);
            if (!err.isEmpty()) { info(ctx, err); return; }
            ctx.log(text);
            info(ctx, text);
        },
        hasScans, {QStringLiteral("ks"), QStringLiteral("koordinatensystem")},
        std::vector<CommandParam>{{QStringLiteral("name"), CommandParam::Type::Text, QStringLiteral("Name des neuen Systems (optional)"), false}},
        [](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
            QString text;
            const QString err = createCoordinateSystemAuto(ctx, a.value(QStringLiteral("name")).toString(), text);
            if (!err.isEmpty())
                return err;
            ctx.log(text);
            return {};
        });

    // Verschiebung/Drehung in Projektkoordinaten ZUSATZ zur vorhandenen Lage (bestehende Registrierung bleibt erhalten)
    add("register.delta", "Scans zusätzlich verschieben/drehen (Befehlszeile)",
        "Verschiebt und dreht einen Scan zusätzlich zu seiner jetzigen Lage (um den Punkt cx, cy, cz in Projektkoordinaten, Standard: Projektursprung). "
        "Beispiel: register.delta scan=D0001 tx=0.05 kappa=1 unit=grad cx=10 cy=20 cz=1.5",
        "Transformation", 12,
        [](core::ApplicationContext& ctx) { info(ctx, QStringLiteral("Dieser Befehl wird mit Parametern in der Befehlszeile oder aus Skripten benutzt (register.delta scan=… tx=… kappa=…).")); },
        hasScans, {},
        [] {
            using T = CommandParam::Type;
            return std::vector<CommandParam>{
                {QStringLiteral("scan"), T::Text, QStringLiteral("Scan: ID (D0001) oder Name"), true},
                {QStringLiteral("tx"), T::Number, QStringLiteral("zusätzliche Verschiebung X in m"), false},
                {QStringLiteral("ty"), T::Number, QStringLiteral("zusätzliche Verschiebung Y in m"), false},
                {QStringLiteral("tz"), T::Number, QStringLiteral("zusätzliche Verschiebung Z in m"), false},
                {QStringLiteral("omega"), T::Number, QStringLiteral("Drehung um X"), false},
                {QStringLiteral("phi"), T::Number, QStringLiteral("Drehung um Y"), false},
                {QStringLiteral("kappa"), T::Number, QStringLiteral("Drehung um Z"), false},
                {QStringLiteral("unit"), T::Text, QStringLiteral("Winkeleinheit: gon, grad oder rad (Standard: Einstellung)"), false},
                {QStringLiteral("cx"), T::Number, QStringLiteral("Drehpunkt X (Projektkoordinaten, Standard 0)"), false},
                {QStringLiteral("cy"), T::Number, QStringLiteral("Drehpunkt Y (Projektkoordinaten, Standard 0)"), false},
                {QStringLiteral("cz"), T::Number, QStringLiteral("Drehpunkt Z (Projektkoordinaten, Standard 0)"), false}};
        }(),
        [](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
            QString err;
            const QString scan = resolveScan(ctx, a.value(QStringLiteral("scan")).toString(), err);
            if (scan.isEmpty())
                return err;
            double f = ctx.settings().intValue(QStringLiteral("registration/angleUnit")) == 1 ? kPi / 180.0 : kPi / 200.0;
            if (a.contains(QStringLiteral("unit"))) {
                const QString u = a.value(QStringLiteral("unit")).toString().toLower();
                if (u == QLatin1String("gon"))                              f = kPi / 200.0;
                else if (u == QLatin1String("grad") || u == QLatin1String("deg")) f = kPi / 180.0;
                else if (u == QLatin1String("rad"))                         f = 1.0;
                else return QStringLiteral("Winkeleinheit „%1“ unbekannt (gon, grad, rad).").arg(u);
            }
            auto num = [&a](const char* k) { return a.contains(QString::fromLatin1(k)) ? a.value(QString::fromLatin1(k)).toDouble() : 0.0; };
            const core::ITransformModel* m = ctx.registration().model(QStringLiteral("rigid6"));
            if (!m)
                return QStringLiteral("Transformationsart rigid6 fehlt.");
            const base::Matrix4d R = m->matrix({0.0, 0.0, 0.0, num("omega") * f, num("phi") * f, num("kappa") * f});
            base::Matrix4d toC = base::Matrix4d::Identity(), fromC = base::Matrix4d::Identity();
            toC(0, 3) = -num("cx"); toC(1, 3) = -num("cy"); toC(2, 3) = -num("cz");
            fromC(0, 3) = num("cx") + num("tx"); fromC(1, 3) = num("cy") + num("ty"); fromC(2, 3) = num("cz") + num("tz");
            const base::Matrix4d D = fromC * R * toC;
            const QStringList skipped = ctx.registration().applyWorldDelta({scan}, D);
            if (!skipped.isEmpty())
                return QStringLiteral("Scan %1 nicht verändert (festgehalten, oder „Horizontale beibehalten“ bei Neigung).").arg(scan);
            return {};
        });

    {
        auto toggleGizmo = [](core::ApplicationContext& ctx, const QString& state) -> QString {
            const QString key = QStringLiteral("registration/gizmo");
            const QString t = state.trimmed().toLower();
            bool on = !ctx.settings().boolValue(key);
            if (t == QLatin1String("ein") || t == QLatin1String("an") || t == QLatin1String("on") || t == QLatin1String("ja"))
                on = true;
            else if (t == QLatin1String("aus") || t == QLatin1String("off") || t == QLatin1String("nein"))
                on = false;
            else if (!t.isEmpty() && t != QLatin1String("umschalten") && t != QLatin1String("toggle"))
                return QStringLiteral("Zustand „%1“ unbekannt (ein, aus, umschalten).").arg(state);
            ctx.settings().setValue(key, on);
            ctx.log(on ? QStringLiteral("Gizmo ein: Scan wählen, dann Pfeile (Verschieben) oder Ringe (Drehen) ziehen.")
                       : QStringLiteral("Gizmo aus."));
            return {};
        };
        add("register.gizmo", "Gizmo ein/aus",
            "Verschiebe- und Drehwerkzeug für die gewählten Scans in der Ansicht ein- oder ausschalten", "Transformation", 12,
            [toggleGizmo](core::ApplicationContext& ctx) { toggleGizmo(ctx, {}); }, {}, {QStringLiteral("gizmo")},
            {{QStringLiteral("state"), T::Text, QStringLiteral("ein, aus oder umschalten (Standard)"), false}},
            [toggleGizmo](core::ApplicationContext& ctx, const CommandArgs& a) {
                return toggleGizmo(ctx, a.value(QStringLiteral("state")).toString());
            });
    }

    // Sollkoordinaten der Passpunkte: einlesen, von Hand eingeben, aendern
    pfreg::registerControlPointCommands(reg);

    // Zielvorlagen: Bild einlesen und Angaben eintragen (Erkennung folgt als eigene Funktion)
    add("target.template.import", "Vorlage einlesen …",
        "Bild einer Zielmarke (z. B. Papiertarget) einlesen und Mittelpunkt, Feldgröße und Nummernfeld angeben", "Ziele", 40,
        [](core::ApplicationContext& ctx) {
            if (ctx.windowHost())
                ctx.windowHost()->openTargetTemplateDialog({});
        }, {}, {QStringLiteral("vorlage")});


    // Best-Fit: Scans ueber Zielpunkte (gleiche Nummer) und/oder ueber die Punktwolken (ICP) aufeinander ausrichten
    {
        const std::vector<CommandParam> bfParams = {
            {QStringLiteral("scans"), T::Text, QStringLiteral("Scans, die bewegt werden dürfen: Liste, „all“ (Standard) oder „sel“. Festgehaltene und nicht genannte Scans bleiben als Referenz."), false},
            {QStringLiteral("targets"), T::Bool, QStringLiteral("Zielpunkte verwenden (Standard: ja, wenn es welche gibt und icp nicht gesetzt ist)"), false},
            {QStringLiteral("icp"), T::Bool, QStringLiteral("Punktwolken verwenden (ICP; Standard: ja, wenn es keine Zielpunkte gibt)"), false},
            {QStringLiteral("tol"), T::Number, QStringLiteral("Zielpunkte: Ausreißer-Grenze in mm (Standard 0 = aus)"), false},
            {QStringLiteral("spacing"), T::Number, QStringLiteral("ICP: Punktabstand in cm (Standard 5)"), false},
            {QStringLiteral("start"), T::Number, QStringLiteral("ICP: Suchradius am Anfang in m (Standard 1)"), false},
            {QStringLiteral("end"), T::Number, QStringLiteral("ICP: Suchradius am Ende in cm (Standard 10)"), false},
            {QStringLiteral("iterations"), T::Int, QStringLiteral("ICP: Durchläufe höchstens (Standard 40)"), false},
            {QStringLiteral("orient"), T::Bool, QStringLiteral("ICP: Normalen zum Standpunkt ausrichten, gegenüberliegende Wandseiten nicht zuordnen (Standard ein)"), false},
            {QStringLiteral("soll"), T::Bool, QStringLiteral("Zielpunkte: Sollkoordinaten verwenden, Art je Punkt aus „Zielpunkte und Sollkoordinaten“ (Standard ja)"), false},
            {QStringLiteral("preview"), T::Bool, QStringLiteral("nur rechnen und berichten, nichts verändern (Standard nein)"), false}};
        add("register.bestfit", "Best-Fit …",
            "Scans über Zielpunkte und/oder Punktwolken (ICP) aufeinander ausrichten; festgehaltene Scans bleiben als Referenz",
            "Best-Fit", 50,
            [](core::ApplicationContext& ctx) { fitDialog(ctx); },
            hasScans, {QStringLiteral("bestfit")}, bfParams,
            [](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
                QString err;
                FitOptions o;
                const QString text = a.value(QStringLiteral("scans")).toString().trimmed();
                if (text.isEmpty() || text.compare(QStringLiteral("all"), Qt::CaseInsensitive) == 0 || text.compare(QStringLiteral("alle"), Qt::CaseInsensitive) == 0) {
                    for (const auto& ds : ctx.data().datasets())
                        o.moving << ds.datasetId;
                } else {
                    o.moving = resolveScans(ctx, text, err);
                    if (!err.isEmpty())
                        return err;
                }
                const bool hasT = a.contains(QStringLiteral("targets")), hasI = a.contains(QStringLiteral("icp"));
                o.icp = hasI ? a.value(QStringLiteral("icp")).toBool() : (!hasT && usableTargetPoints(ctx) == 0);
                o.targets = hasT ? a.value(QStringLiteral("targets")).toBool() : !o.icp;
                o.toleranceM = a.value(QStringLiteral("tol")).toDouble() / 1000.0;
                if (a.contains(QStringLiteral("spacing"))) o.icpOpt.spacing = a.value(QStringLiteral("spacing")).toDouble() / 100.0;
                if (a.contains(QStringLiteral("start"))) o.icpOpt.startRadius = a.value(QStringLiteral("start")).toDouble();
                if (a.contains(QStringLiteral("end"))) o.icpOpt.endRadius = a.value(QStringLiteral("end")).toDouble() / 100.0;
                if (a.contains(QStringLiteral("iterations"))) o.icpOpt.iterations = a.value(QStringLiteral("iterations")).toInt();
                if (a.contains(QStringLiteral("orient"))) o.icpOpt.orientNormals = a.value(QStringLiteral("orient")).toBool();
                o.soll = !a.contains(QStringLiteral("soll")) || a.value(QStringLiteral("soll")).toBool();
                o.preview = a.value(QStringLiteral("preview")).toBool();
                if (!o.targets && !o.icp)
                    return QStringLiteral("Bitte targets=ja und/oder icp=ja angeben.");
                QString report;
                err = runFit(ctx, o, report);
                if (!err.isEmpty())
                    return err;
                ctx.log(report);
                return {};
            });
    }

    // Festhalten (Referenz): Scans und Gruppen, die bei der Registrierung an ihrem Platz bleiben
    for (const bool fix : {true, false}) {
        add(fix ? "register.fix" : "register.unfix", fix ? "Festhalten (Referenz)" : "Festhaltung aufheben",
            fix ? "Die gewählten Scans festhalten: sie bleiben bei Gizmo, Transformationsfenster und Registrierung an ihrem Platz"
                : "Die Festhaltung der gewählten Scans aufheben",
            "Referenz", fix ? 30 : 31,
            [fix](core::ApplicationContext& ctx) {
                const QStringList scans = selectedScans(ctx);
                if (scans.isEmpty()) {
                    info(ctx, QStringLiteral("Bitte Scans wählen."));
                    return;
                }
                ctx.registration().setFixed(scans, fix);
            }, hasScans, fix ? QStringList{QStringLiteral("fix"), QStringLiteral("festhalten")} : QStringList{QStringLiteral("unfix")},
            {{QStringLiteral("scans"), T::Text, QStringLiteral("Scans: Liste „D0001,D0002“, „all“ oder „sel“ (Standard: Auswahl)"), false}},
            [fix](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
                QString err;
                const QStringList scans = resolveScans(ctx, a.value(QStringLiteral("scans")).toString(), err);
                if (!err.isEmpty())
                    return err;
                ctx.registration().setFixed(scans, fix);
                ctx.log(fix ? QStringLiteral("%1 Scans festgehalten.").arg(scans.size())
                            : QStringLiteral("Festhaltung für %1 Scans aufgehoben.").arg(scans.size()));
                return {};
            });
    }
    // Neigung: Scans mit ausgefallenem Kompensator duerfen sich bei Gizmo, Transformationsfenster, Best-Fit und ICP
    // auch um X und Y drehen (Schalter "Horizontale beibehalten" aus).
    for (const bool tilt : {true, false}) {
        add(tilt ? "register.tilt" : "register.level", tilt ? "Neigung zulassen" : "Horizontale beibehalten",
            tilt ? "Die gewählten Scans dürfen bei der Registrierung auch um X und Y gekippt werden (z. B. wenn der Kompensator ausgefallen war)"
                 : "Die gewählten Scans bleiben horizontal: bei der Registrierung nur Drehung um Z",
            "Referenz", tilt ? 33 : 34,
            [tilt](core::ApplicationContext& ctx) {
                const QStringList scans = selectedScans(ctx);
                if (scans.isEmpty()) {
                    info(ctx, QStringLiteral("Bitte Scans wählen."));
                    return;
                }
                ctx.registration().setKeepHorizontal(scans, !tilt);
            }, hasScans, tilt ? QStringList{QStringLiteral("tilt"), QStringLiteral("neigung")} : QStringList{QStringLiteral("level")},
            {{QStringLiteral("scans"), T::Text, QStringLiteral("Scans: Liste „D0001,D0002“, „all“ oder „sel“ (Standard: Auswahl)"), false}},
            [tilt](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
                QString err;
                const QStringList scans = resolveScans(ctx, a.value(QStringLiteral("scans")).toString(), err);
                if (!err.isEmpty())
                    return err;
                ctx.registration().setKeepHorizontal(scans, !tilt);
                ctx.log(tilt ? QStringLiteral("Neigung für %1 Scans zugelassen.").arg(scans.size())
                             : QStringLiteral("%1 Scans bleiben horizontal.").arg(scans.size()));
                return {};
            });
    }

    add("register.group.fix", "Gruppe festhalten / freigeben",
        "Die ganze Gruppe festhalten bzw. die Festhaltung aufheben (Parameter state: ein, aus oder umschalten)", "Referenz", 32,
        [](core::ApplicationContext& ctx) {
            QSet<QString> groups;
            for (const QString& id : selectedScans(ctx))
                if (!ctx.registration().groupOf(id).isEmpty())
                    groups.insert(ctx.registration().groupOf(id));
            if (groups.isEmpty()) {
                info(ctx, QStringLiteral("Die gewählten Scans gehören zu keiner Gruppe."));
                return;
            }
            for (const QString& g : groups)
                ctx.registration().setGroupFixed(g, !ctx.registration().isGroupFixed(g));
        }, hasGroups, {},
        {{QStringLiteral("group"), T::Text, QStringLiteral("Gruppe: ID oder Name; leer = Gruppe des gewählten Scans"), false},
         {QStringLiteral("state"), T::Text, QStringLiteral("ein, aus oder umschalten (Standard)"), false}},
        [](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
            QString err;
            const QString group = resolveGroup(ctx, a.value(QStringLiteral("group")).toString(), err);
            if (group.isEmpty())
                return err;
            const QString t = a.value(QStringLiteral("state")).toString().trimmed().toLower();
            const bool on = t.isEmpty() || t == QStringLiteral("umschalten") ? !ctx.registration().isGroupFixed(group)
                                                                               : (t == QStringLiteral("ein") || t == QStringLiteral("ja"));
            ctx.registration().setGroupFixed(group, on);
            ctx.log(on ? QStringLiteral("Gruppe festgehalten.") : QStringLiteral("Festhaltung der Gruppe aufgehoben."));
            return {};
        });

    add("register.reset", "Auf Importlage",
        "Die gewählten Scans auf die Lage beim Import zurücksetzen", "Transformation", 11,
        [](core::ApplicationContext& ctx) {
            const QStringList scans = selectedScans(ctx);
            if (scans.isEmpty()) {
                info(ctx, QStringLiteral("Bitte Scans wählen."));
                return;
            }
            int skipped = 0;
            for (const QString& id : scans)
                skipped += ctx.registration().resetScan(id) ? 0 : 1;
            if (skipped > 0)
                info(ctx, QStringLiteral("%1 festgehaltene(r) Scan(s) wurden nicht zurückgesetzt.").arg(skipped));
        }, hasScans, {QStringLiteral("reset")},
        {{QStringLiteral("scans"), T::Text, QStringLiteral("Scans: Liste „D0001,D0002“, „all“ oder „sel“ (Standard: Auswahl)"), false}},
        [](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
            QString err;
            const QStringList scans = resolveScans(ctx, a.value(QStringLiteral("scans")).toString(), err);
            if (!err.isEmpty())
                return err;
            int skipped = 0;
            for (const QString& id : scans)
                skipped += ctx.registration().resetScan(id) ? 0 : 1;
            ctx.log(QStringLiteral("%1 Scans auf Importlage gesetzt, %2 festgehaltene übersprungen.").arg(scans.size() - skipped).arg(skipped));
            return {};
        });

    add("register.group.new", "Gruppe aus Auswahl",
        "Aus den gewählten Scans eine Registriergruppe bilden", "Gruppen", 20,
        [](core::ApplicationContext& ctx) {
            const QStringList scans = selectedScans(ctx);
            if (scans.isEmpty()) {
                info(ctx, QStringLiteral("Bitte Scans wählen (Viewer: Auswahl, oder im Projektbrowser)."));
                return;
            }
            ctx.registration().createGroup({}, scans);
        }, hasScans, {QStringLiteral("gruppe")},
        {{QStringLiteral("name"), T::Text, QStringLiteral("Name der Gruppe"), false},
         {QStringLiteral("scans"), T::Text, QStringLiteral("Scans: Liste „D0001,D0002“, „all“ oder „sel“ (Standard: Auswahl)"), false}},
        [](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
            QString err;
            const QStringList scans = resolveScans(ctx, a.value(QStringLiteral("scans")).toString(), err);
            if (!err.isEmpty())
                return err;
            const QString id = ctx.registration().createGroup(a.value(QStringLiteral("name")).toString(), scans);
            ctx.log(QStringLiteral("Gruppe %1 mit %2 Scans angelegt.").arg(id).arg(scans.size()));
            return {};
        });

    add("register.group.manage", "Gruppen verwalten …",
        "Gruppen anlegen, Mitglieder ändern, Transformation der Gruppe einstellen", "Gruppen", 21,
        [](core::ApplicationContext& ctx) { ctx.windowHost()->openRegistrationGroups(); }, hasScans);

    add("register.group.transform", "Gruppentransformation …",
        "Transformation der Gruppe des gewählten Scans einstellen; sie wirkt auf alle Mitglieder", "Gruppen", 22,
        [](core::ApplicationContext& ctx) {
            QSet<QString> groups;
            for (const QString& id : selectedScans(ctx))
                if (!ctx.registration().groupOf(id).isEmpty())
                    groups.insert(ctx.registration().groupOf(id));
            if (groups.size() != 1) {
                info(ctx, groups.isEmpty() ? QStringLiteral("Die gewählten Scans gehören zu keiner Gruppe.")
                                           : QStringLiteral("Die gewählten Scans gehören zu mehreren Gruppen. Bitte „Gruppen verwalten“ verwenden."));
                return;
            }
            ctx.windowHost()->openTransformDialog(*groups.begin(), true);
        }, hasGroups, {QStringLiteral("gtrafo")}, transformParams(QStringLiteral("group"), QStringLiteral("Gruppe: ID (R0001) oder Name; leer = Gruppe des gewählten Scans")),
        [](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
            QString err;
            const QString group = resolveGroup(ctx, a.value(QStringLiteral("group")).toString(), err);
            if (group.isEmpty())
                return err;
            const core::RegistrationGroup* g = ctx.registration().group(group);
            core::TransformSpec spec;
            err = buildSpec(ctx, g->transform, a, spec);
            if (!err.isEmpty())
                return err;
            if (!ctx.registration().setGroupTransform(group, spec))
                return QStringLiteral("Die Gruppe oder eines ihrer Mitglieder ist festgehalten (Referenz) und lässt sich nicht ändern.");
            ctx.log(QStringLiteral("Gruppentransformation gesetzt (%1 Mitglieder).").arg(ctx.registration().members(group).size()));
            return {};
        });

    add("register.group.bake", "An Mitglieder übergeben",
        "Die Gruppentransformation in die Registrierung jedes Mitglieds schreiben; die Lage bleibt gleich", "Gruppen", 23,
        [](core::ApplicationContext& ctx) {
            QSet<QString> groups;
            for (const QString& id : selectedScans(ctx))
                if (!ctx.registration().groupOf(id).isEmpty())
                    groups.insert(ctx.registration().groupOf(id));
            if (groups.isEmpty()) {
                info(ctx, QStringLiteral("Die gewählten Scans gehören zu keiner Gruppe."));
                return;
            }
            for (const QString& g : groups)
                ctx.registration().bakeGroup(g);
        }, hasGroups, {QStringLiteral("uebergeben")},
        {{QStringLiteral("group"), T::Text, QStringLiteral("Gruppe: ID oder Name; leer = Gruppe des gewählten Scans"), false}},
        [](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
            QString err;
            const QString group = resolveGroup(ctx, a.value(QStringLiteral("group")).toString(), err);
            if (group.isEmpty())
                return err;
            ctx.registration().bakeGroup(group);
            ctx.log(QStringLiteral("Gruppentransformation an die Mitglieder übergeben."));
            return {};
        });

    // Auswahl per Befehl (fuer Makros): select scans=D0001,D0002 | all | none | add=...
    {
        core::CommandDescriptor c;
        c.id = QStringLiteral("select.scans");
        c.title = QStringLiteral("Scans wählen");
        c.tooltip = QStringLiteral("Wählt Scans per ID oder Name (Liste mit Komma), „all“ oder „none“");
        c.aliases = {QStringLiteral("select"), QStringLiteral("sel"), QStringLiteral("wahl")};
        c.params = {{QStringLiteral("scans"), T::Text, QStringLiteral("Liste „D0001,D0002“ (IDs oder Namen), „all“ oder „none“"), true},
                    {QStringLiteral("add"), T::Bool, QStringLiteral("ja = zur bestehenden Auswahl hinzufügen"), false}};
        c.aiCallable = true;
        c.executeArgs = [](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
            const QString text = a.value(QStringLiteral("scans")).toString().trimmed();
            QSet<QString> stations;
            if (text.compare(QStringLiteral("none"), Qt::CaseInsensitive) != 0 && text.compare(QStringLiteral("keine"), Qt::CaseInsensitive) != 0) {
                QString err;
                const QStringList scans = resolveScans(ctx, text, err);
                if (!err.isEmpty())
                    return err;
                for (const QString& id : scans)
                    if (const core::ScanStation* st = ctx.stations().stationOfScan(id))
                        stations.insert(st->internalId);
            }
            if (a.value(QStringLiteral("add")).toBool())
                ctx.selection().add(stations);
            else
                ctx.selection().set(stations);
            ctx.log(QStringLiteral("%1 Standpunkte gewählt.").arg(ctx.selection().count()));
            return {};
        };
        reg.registerCommand(std::move(c));
    }
}
