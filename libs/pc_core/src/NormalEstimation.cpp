#include <pc/core/NormalEstimation.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <unordered_map>
#include <unordered_set>

namespace pc::core {
namespace {

struct Stat {
    uint32_t n = 0;
    float s[3] = {0, 0, 0};       // Summe der Abstaende zur Zellmitte
    float q[6] = {0, 0, 0, 0, 0, 0};   // xx, yy, zz, xy, xz, yz
};

constexpr uint64_t kEmpty = std::numeric_limits<uint64_t>::max();

uint64_t mix(uint64_t k)
{
    k ^= k >> 33;
    k *= 0xff51afd7ed558ccdULL;
    k ^= k >> 33;
    k *= 0xc4ceb9fe1a85ec53ULL;
    k ^= k >> 33;
    return k;
}

struct Table {
    std::vector<uint64_t> keys;
    std::vector<Stat> stats;
    size_t used = 0;
    size_t mask = 0;

    explicit Table(size_t capPow2) { init(capPow2); }
    void init(size_t cap)
    {
        keys.assign(cap, kEmpty);
        stats.assign(cap, Stat{});
        mask = cap - 1;
        used = 0;
    }
    size_t find(uint64_t k) const
    {
        size_t i = mix(k) & mask;
        while (keys[i] != kEmpty && keys[i] != k)
            i = (i + 1) & mask;
        return i;
    }
    Stat& at(uint64_t k)
    {
        if ((used + 1) * 10 > keys.size() * 7)
            grow();
        const size_t i = find(k);
        if (keys[i] == kEmpty) {
            keys[i] = k;
            ++used;
        }
        return stats[i];
    }
    void grow()
    {
        std::vector<uint64_t> ok = std::move(keys);
        std::vector<Stat> os = std::move(stats);
        init(ok.size() * 2);
        for (size_t i = 0; i < ok.size(); ++i)
            if (ok[i] != kEmpty) {
                const size_t j = find(ok[i]);
                keys[j] = ok[i];
                stats[j] = os[i];
                ++used;
            }
    }
};

// Kleinster Eigenvektor einer symmetrischen 3x3-Matrix (Jacobi-Verfahren). Rueckgabe: Verhaeltnis kleinster Eigenwert / Summe.
double smallestEigenvector(double a[3][3], double v[3])
{
    double e[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int sweep = 0; sweep < 24; ++sweep) {
        const double off = std::fabs(a[0][1]) + std::fabs(a[0][2]) + std::fabs(a[1][2]);
        if (off < 1e-18)
            break;
        for (int p = 0; p < 2; ++p)
            for (int q = p + 1; q < 3; ++q) {
                if (std::fabs(a[p][q]) < 1e-30)
                    continue;
                const double theta = (a[q][q] - a[p][p]) / (2.0 * a[p][q]);
                const double t = (theta >= 0 ? 1.0 : -1.0) / (std::fabs(theta) + std::sqrt(theta * theta + 1.0));
                const double c = 1.0 / std::sqrt(t * t + 1.0), s = t * c;
                for (int k = 0; k < 3; ++k) {
                    const double akp = a[k][p], akq = a[k][q];
                    a[k][p] = c * akp - s * akq;
                    a[k][q] = s * akp + c * akq;
                }
                for (int k = 0; k < 3; ++k) {
                    const double apk = a[p][k], aqk = a[q][k];
                    a[p][k] = c * apk - s * aqk;
                    a[q][k] = s * apk + c * aqk;
                }
                for (int k = 0; k < 3; ++k) {
                    const double ekp = e[k][p], ekq = e[k][q];
                    e[k][p] = c * ekp - s * ekq;
                    e[k][q] = s * ekp + c * ekq;
                }
            }
    }
    int m = 0;
    for (int i = 1; i < 3; ++i)
        if (a[i][i] < a[m][m])
            m = i;
    for (int k = 0; k < 3; ++k)
        v[k] = e[k][m];
    const double sum = a[0][0] + a[1][1] + a[2][2];
    return sum > 0 ? a[m][m] / sum : 1.0;
}

// Normalenfeld: Voxelraster, je Zelle die Normale (Hauptkomponentenanalyse) und die Ebenheit.
struct Field {
    float lo[3] = {0, 0, 0};
    double h = 1.0;
    std::unique_ptr<Table> table;
    std::vector<float> normal;       // 3 Werte je Zelle (Slot der Tabelle), gueltig nur wenn valid
    std::vector<float> flatness;     // kleinster Eigenwert / Summe (0 = perfekt eben)
    std::vector<uint8_t> valid;
    bool ok = false;

    uint64_t keyOf(const std::vector<float>& xyz, size_t i, int64_t c[3]) const
    {
        for (int k = 0; k < 3; ++k) {
            const int64_t ci = static_cast<int64_t>(std::floor((xyz[3 * i + static_cast<size_t>(k)] - lo[k]) / h));
            c[k] = std::clamp<int64_t>(ci, 0, (1 << 21) - 1);
        }
        return (static_cast<uint64_t>(c[0]) << 42) | (static_cast<uint64_t>(c[1]) << 21) | static_cast<uint64_t>(c[2]);
    }
    size_t slotOf(const std::vector<float>& xyz, size_t i) const
    {
        int64_t c[3];
        return table->find(keyOf(xyz, i, c));
    }
};

void buildField(const std::vector<float>& xyz, Field& f)
{
    const size_t n = xyz.size() / 3;
    if (n < 8)
        return;
    float hi[3] = {-1e30f, -1e30f, -1e30f};
    for (int k = 0; k < 3; ++k)
        f.lo[k] = 1e30f;
    for (size_t i = 0; i < n; ++i)
        for (int k = 0; k < 3; ++k) {
            const float v = xyz[3 * i + static_cast<size_t>(k)];
            f.lo[k] = std::min(f.lo[k], v);
            hi[k] = std::max(hi[k], v);
        }
    const double extent = std::max({double(hi[0] - f.lo[0]), double(hi[1] - f.lo[1]), double(hi[2] - f.lo[2]), 1e-6});

    // Zellgroesse: an einer Stichprobe so waehlen, dass je Zelle (hochgerechnet auf alle Punkte) etwa 20 Punkte liegen
    const size_t m = std::min<size_t>(n, 200000);
    const size_t step = std::max<size_t>(1, n / m);
    const double target = std::max(1.5, 20.0 * static_cast<double>(m) / static_cast<double>(n));
    double hLo = extent / double(1 << 20), hHi = extent;
    for (int it = 0; it < 16; ++it) {
        f.h = std::sqrt(hLo * hHi);
        std::unordered_set<uint64_t> cells;
        cells.reserve(m);
        int64_t c[3];
        size_t cnt = 0;
        for (size_t i = 0; i < n; i += step, ++cnt)
            cells.insert(f.keyOf(xyz, i, c));
        const double perCell = static_cast<double>(cnt) / static_cast<double>(std::max<size_t>(1, cells.size()));
        if (perCell < target)
            hLo = f.h;                // zu kleine Zellen
        else
            hHi = f.h;
    }
    f.h = std::sqrt(hLo * hHi);

    size_t cap = 4096;
    while (cap < n / 6)
        cap <<= 1;
    f.table = std::make_unique<Table>(cap);
    Table& table = *f.table;
    int64_t c[3];
    for (size_t i = 0; i < n; ++i) {
        const uint64_t key = f.keyOf(xyz, i, c);
        Stat& st = table.at(key);
        ++st.n;
        float d[3];
        for (int k = 0; k < 3; ++k)
            d[k] = static_cast<float>(xyz[3 * i + static_cast<size_t>(k)] - (f.lo[k] + (static_cast<double>(c[k]) + 0.5) * f.h));
        for (int k = 0; k < 3; ++k)
            st.s[k] += d[k];
        st.q[0] += d[0] * d[0]; st.q[1] += d[1] * d[1]; st.q[2] += d[2] * d[2];
        st.q[3] += d[0] * d[1]; st.q[4] += d[0] * d[2]; st.q[5] += d[1] * d[2];
    }

    const size_t slots = table.keys.size();
    f.normal.assign(slots * 3, 0.f);
    f.flatness.assign(slots, 1.f);
    f.valid.assign(slots, 0);
    for (size_t i = 0; i < slots; ++i) {
        if (table.keys[i] == kEmpty)
            continue;
        const Stat& st = table.stats[i];
        if (st.n < 5)
            continue;
        const double inv = 1.0 / st.n;
        double mean[3] = {st.s[0] * inv, st.s[1] * inv, st.s[2] * inv};
        double a[3][3];
        a[0][0] = st.q[0] * inv - mean[0] * mean[0];
        a[1][1] = st.q[1] * inv - mean[1] * mean[1];
        a[2][2] = st.q[2] * inv - mean[2] * mean[2];
        a[0][1] = a[1][0] = st.q[3] * inv - mean[0] * mean[1];
        a[0][2] = a[2][0] = st.q[4] * inv - mean[0] * mean[2];
        a[1][2] = a[2][1] = st.q[5] * inv - mean[1] * mean[2];
        double v[3];
        const double ratio = smallestEigenvector(a, v);
        for (int k = 0; k < 3; ++k)
            f.normal[3 * i + static_cast<size_t>(k)] = static_cast<float>(v[k]);
        f.flatness[i] = static_cast<float>(ratio);
        f.valid[i] = 1;
    }
    f.ok = true;
}

}  // namespace

void estimateNormalColors(const std::vector<float>& xyz, std::vector<uint8_t>& rgb)
{
    const size_t n = xyz.size() / 3;
    rgb.assign(n * 3, 160);
    Field f;
    buildField(xyz, f);
    if (!f.ok)
        return;
    std::vector<uint8_t> cellRgb(f.table->keys.size() * 3, 160);
    for (size_t i = 0; i < f.valid.size(); ++i)
        if (f.valid[i])
            for (int k = 0; k < 3; ++k)
                cellRgb[3 * i + static_cast<size_t>(k)] =
                    static_cast<uint8_t>(40.0 + 215.0 * std::min(1.0, std::fabs(static_cast<double>(f.normal[3 * i + static_cast<size_t>(k)]))));
    for (size_t i = 0; i < n; ++i) {
        const size_t slot = f.slotOf(xyz, i);
        std::copy_n(&cellRgb[3 * slot], 3, &rgb[3 * i]);
    }
}

void estimateNormalColors(const std::vector<float>& xyz, const std::vector<uint32_t>& stationIdx,
                          const NormalColorOptions& opt, std::vector<uint8_t>& rgb)
{
    const size_t n = xyz.size() / 3;
    rgb.assign(n * 3, 160);
    Field f;
    buildField(xyz, f);
    if (!f.ok)
        return;
    const bool haveIdx = stationIdx.size() == n;
    for (size_t i = 0; i < n; ++i) {
        const size_t slot = f.slotOf(xyz, i);
        if (!f.valid[slot])
            continue;
        double nv[3] = {f.normal[3 * slot], f.normal[3 * slot + 1], f.normal[3 * slot + 2]};
        bool oriented = false;
        if (haveIdx && stationIdx[i] < opt.stationPos.size()) {
            const auto& sp = opt.stationPos[stationIdx[i]];
            if (std::isfinite(sp[0]) && std::isfinite(sp[1]) && std::isfinite(sp[2])) {
                const double d = nv[0] * (sp[0] - xyz[3 * i]) + nv[1] * (sp[1] - xyz[3 * i + 1]) + nv[2] * (sp[2] - xyz[3 * i + 2]);
                if (d < 0)
                    for (double& c : nv)
                        c = -c;
                oriented = true;
            }
        }
        if (!oriented) {
            int big = 0;
            for (int k = 1; k < 3; ++k)
                if (std::fabs(nv[k]) > std::fabs(nv[big]))
                    big = k;
            if (nv[big] < 0)
                for (double& c : nv)
                    c = -c;
        }
        double w[6];
        for (int k = 0; k < 3; ++k) {
            w[2 * k] = std::max(0.0, nv[k]) * std::max(0.0, nv[k]);
            w[2 * k + 1] = std::max(0.0, -nv[k]) * std::max(0.0, -nv[k]);
        }
        const double sum = w[0] + w[1] + w[2] + w[3] + w[4] + w[5];
        if (sum <= 0)
            continue;
        for (int c = 0; c < 3; ++c) {
            double v = 0;
            for (int k = 0; k < 6; ++k)
                v += w[k] * opt.colors[static_cast<size_t>(k)][static_cast<size_t>(c)];
            rgb[3 * i + static_cast<size_t>(c)] = static_cast<uint8_t>(std::clamp(v / sum + 0.5, 0.0, 255.0));
        }
    }
}

size_t estimateHidden(const std::vector<float>& xyz, bool hideHorizontal, double maxAngleDeg, bool hideNoNormal,
                      std::vector<uint8_t>& hidden)
{
    const size_t n = xyz.size() / 3;
    hidden.assign(n, 0);
    if (!hideHorizontal && !hideNoNormal)
        return 0;
    Field f;
    buildField(xyz, f);
    if (!f.ok)
        return 0;                                  // zu wenige Punkte: nichts ausblenden
    const double minNz = std::cos(std::clamp(maxAngleDeg, 0.0, 89.0) * 3.14159265358979323846 / 180.0);
    constexpr double kMaxFlatness = 0.05;          // nur wirklich ebene Zellen: Kanten, Ecken und Bewuchs bleiben stehen
    std::vector<uint8_t> cellHidden(f.valid.size(), 0);
    for (size_t i = 0; i < f.valid.size(); ++i) {
        if (!f.valid[i]) {
            cellHidden[i] = 1;                     // wird unten nur fuer belegte Zellen ausgewertet
            continue;
        }
        cellHidden[i] = hideHorizontal && f.flatness[i] <= kMaxFlatness &&
                        std::fabs(static_cast<double>(f.normal[3 * i + 2])) >= minNz;
    }
    // Punkte ohne Normale nur ausblenden, wenn sie auch in der groeberen Umgebung (Zelle 2-, 4-, 8-fach) vereinzelt sind.
    // Eine duenn besetzte Flaeche (weit entfernte Wand, ausgeduenntes LOD) hat in der feinen Zelle wenige Punkte, in der
    // groeberen aber genug: Sie bleibt sichtbar. Wirkliche Streupunkte bleiben auch dort allein.
    std::vector<uint8_t> sparseSurface(n, 0);
    if (hideNoNormal) {
        std::vector<size_t> open;
        for (size_t i = 0; i < n; ++i)
            if (!f.valid[f.slotOf(xyz, i)])
                open.push_back(i);
        for (int level = 1; level <= 3 && !open.empty(); ++level) {
            std::unordered_map<uint64_t, uint32_t> cnt;
            cnt.reserve(n / 4 + 16);
            auto coarseKey = [&](size_t i) {
                int64_t c[3];
                f.keyOf(xyz, i, c);
                return (static_cast<uint64_t>(c[0] >> level) << 42) | (static_cast<uint64_t>(c[1] >> level) << 21) |
                       static_cast<uint64_t>(c[2] >> level);
            };
            for (size_t i = 0; i < n; ++i)
                ++cnt[coarseKey(i)];
            std::vector<size_t> still;
            for (size_t i : open) {
                if (cnt[coarseKey(i)] >= 5)
                    sparseSurface[i] = 1;
                else
                    still.push_back(i);
            }
            open.swap(still);
        }
    }
    size_t count = 0;
    for (size_t i = 0; i < n; ++i) {
        const size_t slot = f.slotOf(xyz, i);
        const bool noNormal = !f.valid[slot];
        if (noNormal && sparseSurface[i])
            continue;                                      // duenne Flaeche: sichtbar lassen
        if (noNormal ? hideNoNormal : cellHidden[slot]) {
            hidden[i] = 1;
            ++count;
        }
    }
    return count;
}

size_t estimateHorizontal(const std::vector<float>& xyz, double maxAngleDeg, std::vector<uint8_t>& horizontal)
{
    return estimateHidden(xyz, true, maxAngleDeg, false, horizontal);
}

}  // namespace pc::core
