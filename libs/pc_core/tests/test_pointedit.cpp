#include <pc/core/ClassificationRun.h>
#include <pc/core/PointEdit.h>
#include <cstdio>
#include <filesystem>
#include <random>

using namespace pc::core;

#define CHECK(c) do { if (!(c)) { std::printf("FEHLER Zeile %d: %s\n", __LINE__, #c); return 1; } } while (0)

static std::shared_ptr<OctreeFile> mk(const std::vector<float>& xyz, const char* name)
{
    auto ch = std::make_shared<PointCloudChunk>();
    ch->origin = pc::base::Vec3d(100, 200, 0);
    ch->xyz = xyz;
    ch->stationIdx.assign(ch->pointCount(), 0);
    std::vector<std::shared_ptr<PointCloudChunk>> v{ch};
    OctreeParams prm;
    prm.leafPoints = 5000;
    std::string err;
    const auto f = std::filesystem::temp_directory_path() / name;
    std::filesystem::remove(f);
    std::filesystem::remove(f.string() + ".pfc");
    buildOctree(v, f, prm, nullptr, &err);
    return OctreeFile::open(f, &err);
}

// zaehlt Punkte (Weltkoordinaten) im Volumen und je Klassenbyte (ueber alle Knoten)
static void census(OctreeFile& f, const std::array<double, 16>& m, const std::vector<SelVolume>& vols, uint64_t& inside, uint64_t& trashed, uint64_t& purged, uint64_t& cls7)
{
    inside = trashed = purged = cls7 = 0;
    for (size_t n = 0; n < f.nodes().size(); ++n) {
        if (f.nodes()[n].pointCount == 0) continue;
        const auto c = f.readNode(static_cast<uint32_t>(n), false);
        const auto cl = f.readClasses(static_cast<uint32_t>(n));
        for (size_t k = 0; k < c->pointCount(); ++k) {
            const double x = c->origin[0] + c->xyz[3 * k], y = c->origin[1] + c->xyz[3 * k + 1], z = c->origin[2] + c->xyz[3 * k + 2];
            const double X = m[0] * x + m[1] * y + m[2] * z + m[3], Y = m[4] * x + m[5] * y + m[6] * z + m[7], Z = m[8] * x + m[9] * y + m[10] * z + m[11];
            if (inAnyVolume(vols, X, Y, Z)) ++inside;
            const uint8_t b = cl.empty() ? 0 : cl[k];
            if (isTrashed(b)) ++trashed;
            if (isPurged(b)) ++purged;
            if (!isRemoved(b) && b == 7) ++cls7;
        }
    }
}

int main()
{
    std::mt19937 g(5);
    std::uniform_real_distribution<float> u(0.f, 1.f);
    std::vector<float> a;
    for (int i = 0; i < 200000; ++i) a.insert(a.end(), {u(g) * 20, u(g) * 20, u(g) * 5});
    auto F = mk(a, "pe_a.pfo");
    std::string err;
    auto rd = F->openReader(&err);
    CHECK(rd);
    std::array<double, 16> T{1, 0, 0, 5, 0, 1, 0, -3, 0, 0, 1, 0, 0, 0, 0, 1};   // Datei -> Welt: Welt = Datei + (5, -3, 0)
    ClassifyInput in;
    in.reader = rd.get(); in.target = F.get(); in.toWorld = T;

    // Quader in Weltkoordinaten (Datei-Ursprung 100,200 wirkt mit): x 110..115, y 195..205 (Datei-y 5..15 + 200 - 3 = 202..212 -> teilweise), z 1..3
    ClipRegion r;
    r.box = {100 + 5 + 3, 100 + 5 + 9, 200 - 3 + 2, 200 - 3 + 12, 1.0, 3.0};
    r.yaw = 0.3;
    EditParams ep;
    ep.op = EditOp::Trash;
    ep.volumes = {volumeFromBox(r)};
    uint64_t inside, tr, pu, c7;
    census(*F, T, ep.volumes, inside, tr, pu, c7);
    CHECK(inside > 1000);
    std::vector<EditStats> st;
    CHECK(editOctrees({in}, ep, nullptr, &st, &err));
    CHECK(st[0].changed == inside);
    rd = F->openReader(&err);
    in.reader = rd.get();
    census(*F, T, ep.volumes, inside, tr, pu, c7);
    CHECK(tr == st[0].changed && pu == 0);
    uint64_t t2, p2;
    F->classByteCounts(t2, p2);
    CHECK(t2 == tr && p2 == 0);
    std::printf("Papierkorb: %llu Punkte\n", static_cast<unsigned long long>(tr));

    // nochmal in den Papierkorb: nichts aendert sich
    CHECK(editOctrees({in}, ep, nullptr, &st, &err));
    CHECK(st[0].changed == 0 && st[0].selected >= tr);

    // Klasse aendern: Papierkorb-Punkte bleiben unberuehrt
    EditParams sc;
    sc.op = EditOp::SetClass; sc.classId = 7;
    ClipRegion r2; r2.box = {100 + 5, 100 + 5 + 20, 200 - 3, 200 - 3 + 20, 0.0, 2.0};
    sc.volumes = {volumeFromBox(r2)};
    CHECK(editOctrees({in}, sc, nullptr, &st, &err));
    rd = F->openReader(&err); in.reader = rd.get();
    uint64_t in2, tr2, pu2, c72;
    census(*F, T, sc.volumes, in2, tr2, pu2, c72);
    CHECK(tr2 == tr);
    CHECK(c72 > 0 && c72 + tr >= in2 - 1000);
    std::printf("Klasse 7: %llu\n", static_cast<unsigned long long>(c72));

    // Klassifizierung bewahrt die Papierkorb-Markierung und zaehlt die Punkte nicht mit
    std::vector<ClassifyStats> cs;
    ClassifyParams cp; cp.separate = false;
    CHECK(classifyOctrees({in}, cp, nullptr, &cs, &err));
    rd = F->openReader(&err); in.reader = rd.get();
    census(*F, T, ep.volumes, inside, tr2, pu2, c72);
    CHECK(tr2 == tr);
    CHECK(cs[0].total + tr == static_cast<uint64_t>(F->pointCount()));

    // Wiederherstellen eines Teils, dann alles
    EditParams rs;
    rs.op = EditOp::Restore;
    ClipRegion r3; r3.box = {100 + 5 + 3, 100 + 5 + 6, 200 - 3, 200 - 3 + 30, 0.0, 10.0}; r3.yaw = 0.0;
    rs.volumes = {volumeFromBox(r3)};
    CHECK(editOctrees({in}, rs, nullptr, &st, &err));
    rd = F->openReader(&err); in.reader = rd.get();
    census(*F, T, ep.volumes, inside, tr2, pu2, c72);
    CHECK(tr2 < tr && tr2 > 0);
    rs.volumes.clear();
    CHECK(editOctrees({in}, rs, nullptr, &st, &err));
    rd = F->openReader(&err); in.reader = rd.get();
    census(*F, T, ep.volumes, inside, tr2, pu2, c72);
    CHECK(tr2 == 0);

    // Loeschvorgaenge einzeln wiederherstellen: A = ep, B ueberlappt A; B zurueck (lokale Volumina, A ausgenommen) -> nur A bleibt
    {
        CHECK(editOctrees({in}, ep, nullptr, &st, &err));                 // Vorgang A
        const uint64_t nA = st[0].changed;
        EditParams eb;
        eb.op = EditOp::Trash;
        ClipRegion rb; rb.box = {100 + 5 + 6, 100 + 5 + 14, 200 - 3, 200 - 3 + 30, 0.0, 10.0};
        eb.volumes = {volumeFromBox(rb)};
        rd = F->openReader(&err); in.reader = rd.get();
        CHECK(editOctrees({in}, eb, nullptr, &st, &err));                 // Vorgang B
        const uint64_t nB = st[0].changed;
        CHECK(nA > 0 && nB > 0);
        EditParams rl;
        rl.op = EditOp::Restore;
        rl.volumesAreLocal = true;
        rl.volumes = {volumeToLocal(eb.volumes[0], T)};
        rl.exclude = {volumeToLocal(ep.volumes[0], T)};
        rd = F->openReader(&err); in.reader = rd.get();
        CHECK(editOctrees({in}, rl, nullptr, &st, &err));
        CHECK(st[0].changed == nB);
        rd = F->openReader(&err); in.reader = rd.get();
        census(*F, T, ep.volumes, inside, tr2, pu2, c72);
        uint64_t t3, p3;
        F->classByteCounts(t3, p3);
        CHECK(t3 == nA);
        rs.volumes.clear();
        CHECK(editOctrees({in}, rs, nullptr, &st, &err));
        rd = F->openReader(&err); in.reader = rd.get();
    }

    // Papierkorb fuellen, endgueltig loeschen: nicht mehr wiederherstellbar
    CHECK(editOctrees({in}, ep, nullptr, &st, &err));
    rd = F->openReader(&err); in.reader = rd.get();
    EditParams pg; pg.op = EditOp::Purge;
    CHECK(editOctrees({in}, pg, nullptr, &st, &err));
    rd = F->openReader(&err); in.reader = rd.get();
    census(*F, T, ep.volumes, inside, tr2, pu2, c72);
    CHECK(tr2 == 0 && pu2 > 0);
    F->classByteCounts(t2, p2);
    CHECK(t2 == 0 && p2 == pu2);
    CHECK(editOctrees({in}, rs, nullptr, &st, &err));
    CHECK(st[0].changed == 0);
    // Klassen loeschen: Klasse 7 weg, geloeschte Punkte bleiben geloescht
    sc.op = EditOp::SetClass;
    CHECK(editOctrees({in}, sc, nullptr, &st, &err));
    rd = F->openReader(&err); in.reader = rd.get();
    census(*F, T, sc.volumes, in2, tr2, pu2, c72);
    CHECK(c72 > 0);
    EditParams cc; cc.op = EditOp::ClearClasses;
    CHECK(editOctrees({in}, cc, nullptr, &st, &err));
    rd = F->openReader(&err); in.reader = rd.get();
    uint64_t pu3;
    census(*F, T, sc.volumes, in2, tr2, pu3, c72);
    CHECK(c72 == 0 && pu3 == pu2);
    // Papierkorb wirklich leeren: neuer Octree ohne die Punkte, Klassen bleiben
    {
        EditParams tp = ep;
        tp.op = EditOp::Trash;
        CHECK(editOctrees({in}, tp, nullptr, &st, &err));              // Papierkorb fuellen
        EditParams c7p; c7p.op = EditOp::SetClass; c7p.classId = 7; c7p.volumes = sc.volumes;
        rd = F->openReader(&err); in.reader = rd.get();
        CHECK(editOctrees({in}, c7p, nullptr, &st, &err));
        rd = F->openReader(&err); in.reader = rd.get();
        uint64_t before7, bi, bt, bp;
        census(*F, T, sc.volumes, bi, bt, bp, before7);
        const auto outFile = std::filesystem::temp_directory_path() / "pe_compact.pfo";
        uint64_t gone = 0;
        auto NF = compactOctree(*rd, outFile, OctreeParams{}, nullptr, &gone, &err);
        CHECK(NF);
        CHECK(gone == bt + bp);
        CHECK(NF->pointCount() == F->pointCount() - static_cast<int64_t>(gone));
        CHECK(NF->hasClasses());
        uint64_t ai, at, ap, a7;
        census(*NF, T, sc.volumes, ai, at, ap, a7);
        CHECK(at == 0 && ap == 0);
        CHECK(a7 == before7);          // Klasse 7 ist erhalten
        // Geloeschte Punkte aus dem Original wieder ergaenzen: vorhandene behalten ihre Klasse
        {
            auto orig = std::make_shared<PointCloudChunk>();
            orig->origin = pc::base::Vec3d(100, 200, 0);
            orig->xyz = a;
            orig->stationIdx.assign(orig->pointCount(), 0);
            auto nrd = NF->openReader(&err);
            CHECK(nrd);
            const auto mf = std::filesystem::temp_directory_path() / "pe_merge.pfo";
            uint64_t add = 0;
            auto MF = mergeMissingPoints(*nrd, {orig}, mf, OctreeParams{}, nullptr, &add, &err);
            CHECK(MF);
            CHECK(add == gone);
            CHECK(MF->pointCount() == F->pointCount());
            uint64_t mi, mt, mp, m7;
            census(*MF, T, sc.volumes, mi, mt, mp, m7);
            CHECK(m7 == a7);           // Klasse 7 der vorhandenen Punkte bleibt
            CHECK(mt == 0 && mp == 0);
            // nichts fehlt: nichts wird gebaut
            auto nrd2 = MF->openReader(&err);
            uint64_t add2 = 99;
            std::string e2;
            CHECK(!mergeMissingPoints(*nrd2, {orig}, std::filesystem::temp_directory_path() / "pe_merge2.pfo", OctreeParams{}, nullptr, &add2, &e2));
            CHECK(add2 == 0 && e2.empty());
            std::printf("ergaenzt: %llu Punkte, Klasse 7 unveraendert: %llu\n", static_cast<unsigned long long>(add), static_cast<unsigned long long>(m7));
        }
        std::printf("kompaktiert: %llu Punkte entfernt, Klasse 7: %llu\n", static_cast<unsigned long long>(gone), static_cast<unsigned long long>(a7));
    }
    std::printf("endgueltig geloescht: %llu\nOK\n", static_cast<unsigned long long>(pu2));
    return 0;
}
