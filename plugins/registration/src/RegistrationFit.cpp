#include "RegistrationFit.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <set>

using namespace pc;

namespace pfreg {

namespace {

using core::bestfit::Mat4;
using core::bestfit::Vec3;

struct Obs {
    int scan = 0;
    int point = 0;
    Vec3 world{};
    double score = 0;
};

Vec3 transformed(const Mat4& m, const Vec3& p) { return core::bestfit::transformPoint(m, p); }

double dist3(const Vec3& a, const Vec3& b)
{
    const double dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

struct Accum {
    int n = 0;
    double sq3 = 0, sqXy = 0, sqZ = 0, mx = 0;
    double sx = 0, sy = 0, sz = 0, sqX = 0, sqY = 0;
    std::set<int> points;
    void add(int point, double dx, double dy, double dz)
    {
        ++n;
        points.insert(point);
        sq3 += dx * dx + dy * dy + dz * dz;
        sqXy += dx * dx + dy * dy;
        sqZ += dz * dz;
        sx += dx; sy += dy; sz += dz;
        sqX += dx * dx; sqY += dy * dy;
        mx = std::max(mx, std::sqrt(dx * dx + dy * dy + dz * dz));
    }
    GroupStats stats() const
    {
        GroupStats g;
        g.points = static_cast<int>(points.size());
        g.observations = n;
        if (n > 0) {
            g.rms3M = std::sqrt(sq3 / n);
            g.rmsXyM = std::sqrt(sqXy / n);
            g.rmsZM = std::sqrt(sqZ / n);
            g.maxM = mx;
            g.rmsXM = std::sqrt(sqX / n);
            g.rmsYM = std::sqrt(sqY / n);
            g.meanXM = sx / n; g.meanYM = sy / n; g.meanZM = sz / n;
            if (n >= 2) {
                // Standardabweichung um den Mittelwert: sqrt((Summe d^2 - Summe^2 / n) / (n - 1))
                const double cnt = static_cast<double>(n);
                const double vx = std::max(0.0, sqX - sx * sx / cnt) / (cnt - 1.0);
                const double vy = std::max(0.0, sqY - sy * sy / cnt) / (cnt - 1.0);
                const double vz = std::max(0.0, sqZ - sz * sz / cnt) / (cnt - 1.0);
                g.sdXM = std::sqrt(vx);
                g.sdYM = std::sqrt(vy);
                g.sdZM = std::sqrt(vz);
                g.sd3M = std::sqrt(vx + vy + vz);
                g.hasSd = true;
            }
        }
        return g;
    }
};

}  // namespace

QString scanLabel(const core::ApplicationContext& ctx, const QString& id)
{
    const core::PointCloudDataset* d = ctx.data().dataset(id);
    return d && !d->displayName.isEmpty() ? QStringLiteral("%1 (%2)").arg(id, d->displayName) : id;
}

std::vector<PointRow> collectPointRows(const core::ApplicationContext& ctx)
{
    const core::RegistrationManager& reg = ctx.registration();
    std::vector<PointRow> rows;
    std::map<QString, size_t> at;
    std::map<QString, std::set<QString>> scansOf;
    std::map<QString, std::array<double, 3>> sum;
    std::map<QString, int> cnt;
    for (const core::DetectedTarget& t : ctx.targets().targets()) {
        const QString number = t.number.trimmed();
        if (number.isEmpty())
            continue;
        const QString key = core::ControlPointManager::key(number);
        auto it = at.find(key);
        if (it == at.end()) {
            PointRow r;
            r.number = number;
            it = at.emplace(key, rows.size()).first;
            rows.push_back(r);
        }
        const base::Matrix4d M = reg.effective(t.scanId);
        auto& s = sum[key];
        for (int i = 0; i < 3; ++i)
            s[static_cast<size_t>(i)] += M(i, 0) * t.local[0] + M(i, 1) * t.local[1] + M(i, 2) * t.local[2] + M(i, 3);
        ++cnt[key];
        scansOf[key].insert(t.scanId);
    }
    for (const auto& kv : at) {
        PointRow& r = rows[kv.second];
        r.scans = static_cast<int>(scansOf[kv.first].size());
        const int n = cnt[kv.first];
        if (n > 0) {
            r.hasMeasured = true;
            r.mx = sum[kv.first][0] / n;
            r.my = sum[kv.first][1] / n;
            r.mz = sum[kv.first][2] / n;
        }
    }
    // Sollkoordinaten: zu vorhandenen Zielpunkten, sonst eigene Zeilen
    for (const core::ControlPoint& c : ctx.controlPoints().points()) {
        const QString key = core::ControlPointManager::key(c.number);
        auto it = at.find(key);
        if (it == at.end()) {
            PointRow r;
            r.number = c.number;
            it = at.emplace(key, rows.size()).first;
            rows.push_back(r);
        }
        PointRow& r = rows[it->second];
        r.hasSoll = true;
        r.sx = c.x; r.sy = c.y; r.sz = c.z;
        r.role = c.role;
        r.use = c.active;
        r.description = c.description;
    }
    for (PointRow& r : rows) {
        if (!r.hasSoll)
            r.use = !ctx.controlPoints().isExcluded(r.number);
        r.sigmaMm = ctx.controlPoints().sigmaMm(r.number);
    }
    std::stable_sort(rows.begin(), rows.end(), [](const PointRow& a, const PointRow& b) {
        bool an = false, bn = false;
        const double x = a.number.toDouble(&an), y = b.number.toDouble(&bn);
        if (an && bn && x != y)
            return x < y;
        if (an != bn)
            return an;
        return QString::compare(a.number, b.number, Qt::CaseInsensitive) < 0;
    });
    return rows;
}

TargetFit computeTargetFit(core::ApplicationContext& ctx, const QStringList& moving, double toleranceM, bool useSoll,
                           const std::map<QString, core::bestfit::Mat4>* post, bool block)
{
    using namespace core::bestfit;
    TargetFit F;
    F.useSoll = useSoll;
    F.toleranceM = toleranceM;

    std::vector<QString> ids;
    std::map<QString, int> index;
    for (const auto& ds : ctx.data().datasets()) {
        index[ds.datasetId] = static_cast<int>(ids.size());
        ids.push_back(ds.datasetId);
    }
    if (ids.empty()) {
        F.error = QStringLiteral("Das Projekt enthält keine Scans.");
        return F;
    }
    const core::RegistrationManager& reg = ctx.registration();
    const core::ControlPointManager& cps = ctx.controlPoints();
    std::vector<ScanInfo> scans(ids.size());
    for (size_t i = 0; i < ids.size(); ++i) {
        scans[i].fixed = reg.isFixed(ids[i]) || !moving.contains(ids[i]);
        scans[i].horizontal = reg.keepsHorizontal(ids[i]);
        (scans[i].fixed ? F.held : F.movable)++;
    }
    if (F.movable == 0) {
        F.error = QStringLiteral("Alle Scans sind festgehalten oder nicht gewählt: es gibt nichts zu berechnen.");
        return F;
    }

    // Beobachtungen: ein Ziel mit Nummer = ein Zielpunkt in diesem Scan (gleiche Nummer = gleicher Punkt, Gross-/Kleinschreibung egal)
    std::map<QString, int> pointOf;
    std::vector<QString> pointNumber;
    std::map<std::pair<int, int>, Obs> chosen;
    for (const core::DetectedTarget& t : ctx.targets().targets()) {
        const QString number = t.number.trimmed();
        if (number.isEmpty()) {
            ++F.unnumbered;
            continue;
        }
        const auto sit = index.find(t.scanId);
        if (sit == index.end())
            continue;
        const QString key = core::ControlPointManager::key(number);
        auto pit = pointOf.find(key);
        if (pit == pointOf.end()) {
            pit = pointOf.emplace(key, static_cast<int>(pointNumber.size())).first;
            pointNumber.push_back(number);
        }
        const base::Matrix4d M = reg.effective(t.scanId);
        Obs o;
        o.scan = sit->second;
        o.point = pit->second;
        o.score = t.score;
        for (int i = 0; i < 3; ++i)
            o.world[static_cast<size_t>(i)] = M(i, 0) * t.local[0] + M(i, 1) * t.local[1] + M(i, 2) * t.local[2] + M(i, 3);
        const auto k = std::make_pair(o.scan, o.point);
        const auto ex = chosen.find(k);
        if (ex != chosen.end()) {
            F.notes << QStringLiteral("Nummer %1 kommt in %2 mehrfach vor; das Ziel mit der besten Güte wird benutzt.")
                           .arg(number, scanLabel(ctx, t.scanId));
            if (t.score <= ex->second.score)
                continue;
        }
        chosen[k] = o;
    }
    if (chosen.empty()) {
        F.error = QStringLiteral("Keine Ziele mit Punktnummer gefunden. Nummern vergeben (Projektbrowser > Zielpunkte) und erneut versuchen.");
        return F;
    }

    // Welche Zielpunkte gehen in die Berechnung ein?
    const size_t np = pointNumber.size();
    std::vector<const core::ControlPoint*> soll(np, nullptr);
    std::vector<char> inSolve(np, 1), absolute(np, 0);
    for (size_t p = 0; p < np; ++p) {
        const core::ControlPoint* c = cps.find(pointNumber[p]);
        if (c && useSoll)
            soll[p] = c;
        if (c) {
            if (!c->active)
                inSolve[p] = 0;                                   // abgewaehlt
            else if (useSoll && c->role == core::ControlRole::Check)
                inSolve[p] = 0;                                   // nur Kontrolle
            else if (useSoll)
                absolute[p] = 1;                                  // Transformationspunkt mit Sollkoordinaten
        } else if (cps.isExcluded(pointNumber[p])) {
            inSolve[p] = 0;
        }
    }

    std::vector<Observation> obs;
    std::vector<int> obsSource;                                   // Index in chosenList
    std::vector<Obs> chosenList;
    for (const auto& kv : chosen)
        chosenList.push_back(kv.second);
    std::vector<int> sollSeen(ids.size(), 0);
    for (size_t k = 0; k < chosenList.size(); ++k) {
        const Obs& o = chosenList[k];
        if (!inSolve[static_cast<size_t>(o.point)])
            continue;
        double sigma = cps.sigmaMm(pointNumber[static_cast<size_t>(o.point)]);
        if (sigma <= 0.0)
            sigma = core::ControlPointManager::kDefaultSigmaMm;
        Observation ob{o.scan, o.point, o.world};
        ob.weight = 1.0 / (sigma * sigma);                       // Gewicht = 1 / Standardabweichung^2
        obs.push_back(ob);
        obsSource.push_back(static_cast<int>(k));
        if (absolute[static_cast<size_t>(o.point)])
            ++sollSeen[static_cast<size_t>(o.scan)];
    }
    // Sollkoordinaten: gedachter festgehaltener Scan mit den bekannten Koordinaten
    std::vector<ScanInfo> solveScans = scans;
    bool anySoll = false;
    {
        ScanInfo virt;
        virt.fixed = true;
        virt.absolute = true;
        solveScans.push_back(virt);
        const int vs = static_cast<int>(solveScans.size()) - 1;
        std::set<int> seenPoint;
        const size_t realCount = obs.size();                      // push_back unten: nicht ueber obs selbst laufen
        for (size_t i = 0; i < realCount; ++i) {
            const int point = obs[i].point;
            if (absolute[static_cast<size_t>(point)] && !seenPoint.count(point)) {
                seenPoint.insert(point);
                const core::ControlPoint* c = soll[static_cast<size_t>(point)];
                obs.push_back({vs, point, {c->x, c->y, c->z}});
                obsSource.push_back(-1);
                anySoll = true;
            }
        }
    }
    if (obs.empty() || (std::none_of(obsSource.begin(), obsSource.end(), [](int s) { return s >= 0; }))) {
        F.error = QStringLiteral("Alle Zielpunkte sind abgewählt oder nur zur Kontrolle gesetzt: es gibt nichts zu berechnen.");
        return F;
    }
    // Ohne Sollpunkt im Spiel den gedachten Scan weglassen (kein Einfluss, aber saubere Berichte)
    if (!anySoll)
        solveScans.pop_back();

    Options opt;
    opt.tolerance = toleranceM;
    const Result res = solve(solveScans, static_cast<int>(np), obs, opt);

    F.iterations = res.iterations;
    F.converged = res.converged;
    F.rejected = res.rejected;
    F.rmsM = res.rms;
    for (bool v : res.pointValid)
        F.usedPoints += v;
    for (size_t j = 0; j < res.observations.size(); ++j)
        if (res.observations[j].used && obsSource[j] >= 0)
            ++F.usedObservations;

    std::vector<Obs> chosenListAll = chosenList;
    std::vector<Mat4> D(ids.size(), identity());
    for (size_t i = 0; i < ids.size(); ++i) {
        const ScanResult& r = res.scans[i];
        ScanRow s;
        s.id = ids[i];
        s.label = scanLabel(ctx, ids[i]);
        s.fixed = scans[i].fixed;
        s.computed = r.computed && !r.fixed;
        s.note = QString::fromStdString(r.note);
        s.points = r.points;
        s.sollPoints = sollSeen[i];
        s.rmsM = r.rms;
        s.shiftM = r.shift;
        s.angleDeg = r.angleDeg;
        for (const Obs& o : chosenListAll)
            s.observations += o.scan == static_cast<int>(i);
        F.scans.push_back(s);
        if (s.computed)
            D[i] = r.delta;
    }
    const bool anyComputed = std::any_of(F.scans.begin(), F.scans.end(), [](const ScanRow& s) { return s.computed; });
    // Zusatzbewegung nach der Rechnung (ICP)
    if (post) {
        for (size_t i = 0; i < ids.size(); ++i) {
            const auto it = post->find(ids[i]);
            if (!scans[i].fixed && it != post->end())
                D[i] = multiply(it->second, D[i]);
        }
    }
    // Block: einzeln nicht berechenbare Scans (je Scan zu wenige Punkte) als starrer Block auf die Sollkoordinaten ausrichten
    if (block && useSoll && anySoll && F.held == 0 && !anyComputed) {
        std::map<int, std::vector<Vec3>> seen;
        for (const Obs& o : chosenList)
            if (inSolve[static_cast<size_t>(o.point)] && absolute[static_cast<size_t>(o.point)])
                seen[o.point].push_back(transformed(D[static_cast<size_t>(o.scan)], o.world));
        bool allHorizontal = true;
        for (size_t i = 0; i < ids.size(); ++i)
            allHorizontal = allHorizontal && scans[i].horizontal;
        std::vector<Vec3> src, dst;
        std::vector<double> w;
        for (const auto& kv : seen) {
            Vec3 mean{0, 0, 0};
            for (const Vec3& v : kv.second)
                for (size_t a = 0; a < 3; ++a)
                    mean[a] += v[a] / static_cast<double>(kv.second.size());
            const core::ControlPoint* c = soll[static_cast<size_t>(kv.first)];
            double sg = cps.sigmaMm(pointNumber[static_cast<size_t>(kv.first)]);
            if (sg <= 0.0)
                sg = core::ControlPointManager::kDefaultSigmaMm;
            src.push_back(mean);
            dst.push_back({c->x, c->y, c->z});
            w.push_back(1.0 / (sg * sg));
        }
        Mat4 G = identity();
        std::string note;
        if (fitRigid(src, dst, allHorizontal, G, &note, &w)) {
            for (size_t i = 0; i < ids.size(); ++i)
                if (!scans[i].fixed)
                    D[i] = multiply(G, D[i]);
            F.blockApplied = true;
            F.blockPoints = static_cast<int>(src.size());
            F.blockShiftM = std::sqrt(G[3] * G[3] + G[7] * G[7] + G[11] * G[11]);
            const double tr = G[0] + G[5] + G[10];
            F.blockAngleDeg = std::acos(std::clamp((tr - 1.0) / 2.0, -1.0, 1.0)) * 180.0 / 3.14159265358979323846;
        } else {
            F.notes << QStringLiteral("Block nicht auf die Sollkoordinaten ausgerichtet: %1 (%2 Zielpunkte mit Sollkoordinaten, nötig: %3).")
                           .arg(QString::fromStdString(note)).arg(src.size()).arg(allHorizontal ? 2 : 3);
        }
    }
    for (size_t i = 0; i < ids.size(); ++i) {
        if (scans[i].fixed || D[i] == identity())
            continue;
        F.deltas[ids[i]] = D[i];
        if (!F.scans[i].computed) {
            F.scans[i].computed = true;                              // als Teil des Blocks bzw. durch die Punktwolken bewegt
            F.scans[i].note = F.blockApplied ? QStringLiteral("als Block auf die Sollkoordinaten ausgerichtet")
                                             : QStringLiteral("durch die Punktwolken (ICP) bewegt");
        }
    }

    // Zeilen je Zielpunkt mit Restfehlern
    F.rows = collectPointRows(ctx);
    std::map<QString, size_t> rowOf;
    for (size_t i = 0; i < F.rows.size(); ++i)
        rowOf[core::ControlPointManager::key(F.rows[i].number)] = i;
    std::vector<std::vector<size_t>> obsOfPoint(np);
    for (size_t k = 0; k < chosenList.size(); ++k)
        obsOfPoint[static_cast<size_t>(chosenList[k].point)].push_back(k);
    std::map<size_t, int> rejectedOfObs;                          // chosenList-Index -> ausgeschlossen
    for (size_t j = 0; j < res.observations.size(); ++j)
        if (obsSource[j] >= 0 && res.observations[j].rejected)
            ++rejectedOfObs[static_cast<size_t>(obsSource[j])];

    Accum accT, accC;
    for (size_t p = 0; p < np; ++p) {
        PointRow& r = F.rows[rowOf[core::ControlPointManager::key(pointNumber[p])]];
        r.computed = true;
        r.inSolve = inSolve[p] != 0;
        std::vector<Vec3> q;
        for (size_t k : obsOfPoint[p]) {
            const size_t sIdx = static_cast<size_t>(chosenList[k].scan);
            if (!F.scans[sIdx].fixed && !F.scans[sIdx].computed)
                r.scanNotComputed = true;
            q.push_back(transformed(D[sIdx], chosenList[k].world));
            r.rejected += rejectedOfObs.count(k) ? 1 : 0;
        }
        if (q.empty())
            continue;
        Vec3 mean{0, 0, 0};
        for (const Vec3& v : q)
            for (size_t i = 0; i < 3; ++i)
                mean[i] += v[i] / static_cast<double>(q.size());
        if (q.size() >= 2) {
            // Standardabweichung der Lage dieses Punkts in den Scans (um das Mittel), je Richtung
            double v[3] = {0, 0, 0};
            for (const Vec3& e : q)
                for (size_t i = 0; i < 3; ++i)
                    v[i] += (e[i] - mean[i]) * (e[i] - mean[i]);
            const double den = static_cast<double>(q.size() - 1);
            r.sdx = std::sqrt(v[0] / den); r.sdy = std::sqrt(v[1] / den); r.sdz = std::sqrt(v[2] / den);
            r.sd3 = std::sqrt((v[0] + v[1] + v[2]) / den);
            r.hasSd = true;
        }
        r.hasAfter = true;
        r.ax = mean[0]; r.ay = mean[1]; r.az = mean[2];
        const core::ControlPoint* c = cps.find(pointNumber[p]);
        const bool sollUsable = useSoll && c && c->active;
        if (sollUsable) {
            const Vec3 target{c->x, c->y, c->z};
            r.hasVector = true;
            r.dx = mean[0] - target[0]; r.dy = mean[1] - target[1]; r.dz = mean[2] - target[2];
            r.hasMax = true;
            const bool check = c->role == core::ControlRole::Check;
            r.asCheck = check;
            r.asTransformation = !check;
            for (size_t i = 0; i < q.size(); ++i) {
                r.maxM = std::max(r.maxM, dist3(q[i], target));
                if (rejectedOfObs.count(obsOfPoint[p][i]))
                    continue;                                     // ausgeschlossene zaehlen nicht in die Statistik
                (check ? accC : accT).add(static_cast<int>(p), q[i][0] - target[0], q[i][1] - target[1], q[i][2] - target[2]);
            }
        } else if (inSolve[p] && q.size() >= 2) {
            r.hasMax = true;
            for (const Vec3& v : q)
                r.maxM = std::max(r.maxM, dist3(v, mean));
        }
    }
    F.statTransformation = accT.stats();
    F.statCheck = accC.stats();
    for (const PointRow& r : F.rows) {
        F.sollTransformation += r.asTransformation;
        F.sollCheck += r.asCheck;
    }

    for (size_t k = 0; k < res.observations.size(); ++k)
        if (obsSource[k] >= 0 && res.observations[k].rejected)
            F.notes << QStringLiteral("Ausgeschlossen: Punkt %1 in %2 (Restfehler über der Grenze von %3 mm).")
                           .arg(pointNumber[static_cast<size_t>(res.observations[k].point)],
                                scanLabel(ctx, ids[static_cast<size_t>(res.observations[k].scan)]))
                           .arg(toleranceM * 1000.0, 0, 'f', 1);
    F.notes.removeDuplicates();
    return F;
}

QString formatGroupStats(const GroupStats& g, bool html)
{
    auto mm = [](double m) { return QString::number(m * 1000.0, 'f', 1); };
    const QString nl = html ? QStringLiteral("<br>") : QStringLiteral("\n");
    QString t = QStringLiteral("RMS %1 mm (X %2, Y %3, Lage %4, Höhe %5), größter %6 mm")
                    .arg(mm(g.rms3M), mm(g.rmsXM), mm(g.rmsYM), mm(g.rmsXyM), mm(g.rmsZM), mm(g.maxM));
    if (g.hasSd)
        t += nl + QStringLiteral("Standardabweichung: gesamt %1 mm (σX %2, σY %3, σZ %4 mm)")
                      .arg(mm(g.sd3M), mm(g.sdXM), mm(g.sdYM), mm(g.sdZM));
    else
        t += nl + QStringLiteral("Standardabweichung: erst ab 2 Beobachtungen berechenbar");
    t += nl + QStringLiteral("Mittlerer Restfehler: dX %1, dY %2, dZ %3 mm").arg(mm(g.meanXM), mm(g.meanYM), mm(g.meanZM));
    return t;
}

QString formatTargetFit(const core::ApplicationContext& ctx, const TargetFit& F)
{
    const bool gon = ctx.settings().intValue(QStringLiteral("registration/angleUnit")) != 1;
    const QString angleUnit = gon ? QStringLiteral("gon") : QStringLiteral("°");
    const double angleFactor = gon ? 200.0 / 180.0 : 1.0;
    auto mm = [](double m) { return QString::number(m * 1000.0, 'f', 1); };

    QStringList lines;
    lines << (F.useSoll ? QStringLiteral("Zielpunkte mit Sollkoordinaten") : QStringLiteral("Zielpunkte"));
    lines << QStringLiteral("Bewegliche Scans: %1, festgehalten oder nicht gewählt: %2").arg(F.movable).arg(F.held);
    lines << QStringLiteral("Zielpunkte: %1, Beobachtungen: %2 (benutzt), %3 ausgeschlossen. Restfehler untereinander: %4 mm")
                 .arg(F.usedPoints).arg(F.usedObservations).arg(F.rejected).arg(mm(F.rmsM));
    if (F.useSoll) {
        lines << QStringLiteral("Sollkoordinaten: %1 Transformationspunkte, %2 nur Passpunkte (Kontrolle).").arg(F.sollTransformation).arg(F.sollCheck);
        if (F.statTransformation.observations > 0)
            lines << QStringLiteral("Transformationspunkte gegen Soll: ") + formatGroupStats(F.statTransformation);
        if (F.statCheck.observations > 0)
            lines << QStringLiteral("Passpunkte (Kontrolle) gegen Soll: ") + formatGroupStats(F.statCheck);
    }
    if (F.blockApplied)
        lines << QStringLiteral("Die Scans lassen sich einzeln nicht berechnen (je Scan zu wenige Zielpunkte). Sie wurden deshalb als starrer Block "
                                "auf die Sollkoordinaten ausgerichtet (%1 Zielpunkte, Verschiebung %2 m, Drehung %3°).")
                     .arg(F.blockPoints).arg(F.blockShiftM, 0, 'f', 3).arg(F.blockAngleDeg, 0, 'f', 3);
    if (!F.converged)
        lines << QStringLiteral("Hinweis: Die Rechnung ist nicht ganz zur Ruhe gekommen (%1 Durchläufe).").arg(F.iterations);
    if (F.unnumbered > 0)
        lines << QStringLiteral("%1 Ziele ohne Punktnummer wurden nicht benutzt.").arg(F.unnumbered);
    lines << QString();
    lines << QStringLiteral("Scan | Punkte | Restfehler | Verschiebung | Drehung");
    for (const ScanRow& s : F.scans) {
        if (s.fixed) {
            if (s.points == 0)
                continue;
            lines << QStringLiteral("%1 | %2 | %3 mm | festgehalten").arg(s.label).arg(s.points).arg(mm(s.rmsM));
        } else if (s.computed) {
            lines << QStringLiteral("%1 | %2 | %3 mm | %4 cm | %5 %6")
                         .arg(s.label).arg(s.points).arg(mm(s.rmsM)).arg(s.shiftM * 100.0, 0, 'f', 1)
                         .arg(s.angleDeg * angleFactor, 0, 'f', 3).arg(angleUnit);
        } else {
            lines << QStringLiteral("%1 | NICHT BERECHNET: %2").arg(s.label, s.note);
        }
    }
    if (F.useSoll) {
        bool header = false;
        for (const PointRow& r : F.rows) {
            if (!r.hasVector)
                continue;
            if (!header) {
                lines << QString() << QStringLiteral("Passpunkte (nachher minus Soll):   Nr | dX | dY | dZ | 3D | Art");
                header = true;
            }
            lines << QStringLiteral("  %1 | %2 | %3 | %4 | %5 mm | %6%7")
                         .arg(r.number, mm(r.dx), mm(r.dy), mm(r.dz), mm(r.dist3()),
                              r.asCheck ? QStringLiteral("nur Passpunkt") : QStringLiteral("Transformationspunkt"),
                              r.rejected > 0 ? QStringLiteral(" (Ausreißer)") : QString());
        }
    } else {
        std::vector<const PointRow*> worst;
        for (const PointRow& r : F.rows)
            if (r.hasMax && r.inSolve)
                worst.push_back(&r);
        std::sort(worst.begin(), worst.end(), [](const PointRow* a, const PointRow* b) { return a->maxM > b->maxM; });
        if (!worst.empty()) {
            lines << QString() << QStringLiteral("Größte Restfehler:");
            for (size_t i = 0; i < std::min<size_t>(5, worst.size()); ++i)
                lines << QStringLiteral("  Punkt %1: %2 mm").arg(worst[i]->number, mm(worst[i]->maxM));
        }
    }
    if (!F.notes.isEmpty())
        lines << QString() << F.notes;
    return lines.join(QLatin1Char('\n'));
}

}  // namespace pfreg
