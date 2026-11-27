#include <pc/core/Classification.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>
#include <limits>

namespace pc::core {

// ======================================================================================
// Namen und Farben
// ======================================================================================

std::string classNameUtf8(uint8_t id)
{
    switch (id) {
    case 0:  return "Nicht klassifiziert";
    case 2:  return "Boden";
    case 5:  return "Vegetation";
    case 6:  return "Bauten";
    case 64: return "\xC3\x9C" "berirdisch";   // Ueberirdisch (UTF-8)
    default: return "Klasse " + std::to_string(static_cast<int>(id));
    }
}

std::array<uint8_t, 3> classColor(uint8_t id)
{
    switch (id) {
    case 2:  return {176, 124, 72};     // Boden: braun
    case 5:  return {64, 168, 64};      // Vegetation: gruen
    case 6:  return {216, 72, 60};      // Bauten: rot
    case 64: return {72, 136, 232};     // Ueberirdisch: blau
    default: return {170, 170, 170};    // nicht klassifiziert: grau
    }
}

const std::vector<uint8_t>& standardClasses()
{
    static const std::vector<uint8_t> v = {2, 6, 5, 64, 0};
    return v;
}

namespace {

constexpr uint64_t kEmptyKey = std::numeric_limits<uint64_t>::max();

uint64_t mix(uint64_t k)
{
    k ^= k >> 33;
    k *= 0xff51afd7ed558ccdULL;
    k ^= k >> 33;
    k *= 0xc4ceb9fe1a85ec53ULL;
    k ^= k >> 33;
    return k;
}

// Offene Adressierung; waechst bei 70 % Fuellung. limit > 0: darueber hinaus werden keine neuen Eintraege angelegt (overflow).
template <class V>
struct HashTable {
    std::vector<uint64_t> keys;
    std::vector<V> vals;
    size_t used = 0, mask = 0, limit = 0;
    bool overflow = false;

    void init(size_t cap)
    {
        keys.assign(cap, kEmptyKey);
        vals.assign(cap, V{});
        mask = cap - 1;
        used = 0;
    }
    HashTable() { init(1u << 16); }

    void grow()
    {
        std::vector<uint64_t> ok = std::move(keys);
        std::vector<V> ov = std::move(vals);
        init(ok.size() * 2);
        for (size_t i = 0; i < ok.size(); ++i) {
            if (ok[i] == kEmptyKey)
                continue;
            size_t h = mix(ok[i]) & mask;
            while (keys[h] != kEmptyKey)
                h = (h + 1) & mask;
            keys[h] = ok[i];
            vals[h] = ov[i];
            ++used;
        }
    }
    V* findOrInsert(uint64_t key)
    {
        size_t h = mix(key) & mask;
        while (keys[h] != kEmptyKey) {
            if (keys[h] == key)
                return &vals[h];
            h = (h + 1) & mask;
        }
        if (limit && used >= limit) {
            overflow = true;
            return nullptr;
        }
        if ((used + 1) * 10 > keys.size() * 7) {
            grow();
            h = mix(key) & mask;
            while (keys[h] != kEmptyKey)
                h = (h + 1) & mask;
        }
        keys[h] = key;
        ++used;
        return &vals[h];
    }
    const V* find(uint64_t key) const
    {
        size_t h = mix(key) & mask;
        while (keys[h] != kEmptyKey) {
            if (keys[h] == key)
                return &vals[h];
            h = (h + 1) & mask;
        }
        return nullptr;
    }
};

struct ZCell { float z = std::numeric_limits<float>::infinity(); };

struct VoxStat {
    uint32_t n = 0;
    uint32_t green = 0;
    float s[3] = {0, 0, 0};            // Summe der Abstaende zur Voxelmitte (in Voxeln)
    float q[6] = {0, 0, 0, 0, 0, 0};   // xx, yy, zz, xy, xz, yz
    uint8_t label = 0;
    uint8_t roof = 0;                  // Dach/Decke (Flaeche ueber dem Boden, keine Wand): Voxel darunter gehoeren zum Gebaeude
};

constexpr uint64_t kVoxBits = 21;
constexpr int64_t  kVoxMax = (1LL << kVoxBits) - 1;

uint64_t voxKey(int64_t ix, int64_t iy, int64_t iz)
{
    return (static_cast<uint64_t>(ix) << (2 * kVoxBits)) | (static_cast<uint64_t>(iy) << kVoxBits) | static_cast<uint64_t>(iz);
}

uint64_t cellKey(int64_t ix, int64_t iy)
{
    constexpr int64_t off = 1LL << 31;
    return (static_cast<uint64_t>(ix + off) << 32) | static_cast<uint64_t>(iy + off);
}

// Gleitendes Minimum/Maximum der Breite 2r+1 ueber eine Zeile (Fenster am Rand beschnitten).
void slidingExtreme(const float* in, float* out, int n, int r, bool isMin)
{
    std::deque<int> dq;
    auto better = [&](float a, float b) { return isMin ? a <= b : a >= b; };
    int next = 0;        // naechster Index, der ins Fenster kommt
    for (int i = 0; i < n; ++i) {
        const int hi = std::min(n - 1, i + r);
        while (next <= hi) {
            while (!dq.empty() && better(in[next], in[dq.back()]))
                dq.pop_back();
            dq.push_back(next);
            ++next;
        }
        while (!dq.empty() && dq.front() < i - r)
            dq.pop_front();
        out[i] = in[dq.front()];
    }
}

// Zweidimensionales Minimum/Maximum mit quadratischem Fenster (getrennt in Zeilen und Spalten).
void filter2D(std::vector<float>& g, int W, int H, int r, bool isMin)
{
    std::vector<float> line(static_cast<size_t>(std::max(W, H))), res(static_cast<size_t>(std::max(W, H)));
    for (int y = 0; y < H; ++y) {
        float* row = &g[static_cast<size_t>(y) * static_cast<size_t>(W)];
        slidingExtreme(row, res.data(), W, r, isMin);
        std::memcpy(row, res.data(), static_cast<size_t>(W) * sizeof(float));
    }
    for (int x = 0; x < W; ++x) {
        for (int y = 0; y < H; ++y)
            line[static_cast<size_t>(y)] = g[static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x)];
        slidingExtreme(line.data(), res.data(), H, r, isMin);
        for (int y = 0; y < H; ++y)
            g[static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x)] = res[static_cast<size_t>(y)];
    }
}

// Eigenwerte (absteigend) und Normale (Eigenvektor zum kleinsten Eigenwert) einer symmetrischen 3x3-Matrix.
// a = xx, yy, zz, xy, xz, yz.
void eigen3(const double a[6], double ev[3], double normal[3])
{
    const double xx = a[0], yy = a[1], zz = a[2], xy = a[3], xz = a[4], yz = a[5];
    const double p1 = xy * xy + xz * xz + yz * yz;
    normal[0] = 0; normal[1] = 0; normal[2] = 1;
    if (p1 < 1e-30) {
        double d[3] = {xx, yy, zz};
        int mi = 0;
        for (int i = 1; i < 3; ++i)
            if (d[i] < d[mi]) mi = i;
        std::sort(d, d + 3, [](double l, double r) { return l > r; });
        ev[0] = d[0]; ev[1] = d[1]; ev[2] = d[2];
        normal[0] = normal[1] = normal[2] = 0;
        normal[mi] = 1;
        return;
    }
    const double q = (xx + yy + zz) / 3.0;
    const double p2 = (xx - q) * (xx - q) + (yy - q) * (yy - q) + (zz - q) * (zz - q) + 2.0 * p1;
    const double p = std::sqrt(p2 / 6.0);
    const double b00 = (xx - q) / p, b11 = (yy - q) / p, b22 = (zz - q) / p;
    const double b01 = xy / p, b02 = xz / p, b12 = yz / p;
    const double det = b00 * (b11 * b22 - b12 * b12) - b01 * (b01 * b22 - b12 * b02) + b02 * (b01 * b12 - b11 * b02);
    const double r = std::clamp(det / 2.0, -1.0, 1.0);
    const double phi = std::acos(r) / 3.0;
    const double pi = 3.14159265358979323846;
    const double e1 = q + 2.0 * p * std::cos(phi);
    const double e3 = q + 2.0 * p * std::cos(phi + 2.0 * pi / 3.0);
    const double e2 = 3.0 * q - e1 - e3;
    ev[0] = e1; ev[1] = e2; ev[2] = e3;
    // Eigenvektor zu e3: groesstes Kreuzprodukt zweier Zeilen von (A - e3 I)
    const double r0[3] = {xx - e3, xy, xz}, r1[3] = {xy, yy - e3, yz}, r2[3] = {xz, yz, zz - e3};
    auto cross = [](const double* u, const double* v, double* o) {
        o[0] = u[1] * v[2] - u[2] * v[1];
        o[1] = u[2] * v[0] - u[0] * v[2];
        o[2] = u[0] * v[1] - u[1] * v[0];
    };
    double c[3][3];
    cross(r0, r1, c[0]); cross(r0, r2, c[1]); cross(r1, r2, c[2]);
    int best = 0;
    double bn = -1;
    for (int i = 0; i < 3; ++i) {
        const double nn = c[i][0] * c[i][0] + c[i][1] * c[i][1] + c[i][2] * c[i][2];
        if (nn > bn) { bn = nn; best = i; }
    }
    if (bn > 1e-30) {
        const double inv = 1.0 / std::sqrt(bn);
        for (int k = 0; k < 3; ++k) normal[k] = c[best][k] * inv;
    }
}

}  // namespace

// ======================================================================================
// Implementierung
// ======================================================================================

struct Classifier::Impl {
    ClassifyParams prm;

    // Durchlauf 1
    HashTable<ZCell> cells;
    bool anyPoint = false;
    double zBase = 0;
    int64_t minIx = 0, maxIx = 0, minIy = 0, maxIy = 0;
    double zMin = 0;
    bool tooFar = false;

    // Bodenmodell
    int W = 0, H = 0;
    double gx0 = 0, gy0 = 0, cell = 1;
    std::vector<float> ground;     // Hoehe (relativ zu zBase)

    // Durchlauf 2
    HashTable<VoxStat> vox;
    HashTable<float> roofTop;       // je Spalte (x, y): hoechster Dach-Voxelindex + 1 (0 = kein Dach)
    double v = 0.5;

    bool isGround(double X, double Y, double Z) const
    {
        if (W == 0)
            return false;
        const double u = (X - gx0) / cell - 0.5, w = (Y - gy0) / cell - 0.5;
        const int i0 = static_cast<int>(std::floor(u)), j0 = static_cast<int>(std::floor(w));
        const double fu = u - i0, fw = w - j0;
        auto at = [&](int i, int j) {
            i = std::clamp(i, 0, W - 1);
            j = std::clamp(j, 0, H - 1);
            return static_cast<double>(ground[static_cast<size_t>(j) * static_cast<size_t>(W) + static_cast<size_t>(i)]);
        };
        const double g00 = at(i0, j0), g10 = at(i0 + 1, j0), g01 = at(i0, j0 + 1), g11 = at(i0 + 1, j0 + 1);
        const double g = (g00 * (1 - fu) + g10 * fu) * (1 - fw) + (g01 * (1 - fu) + g11 * fu) * fw;
        const double hi = std::max({g00, g10, g01, g11}), lo = std::min({g00, g10, g01, g11});
        const double tol = prm.groundTol + 0.5 * (hi - lo);
        return (Z - zBase) - g <= tol;
    }
    double heightAboveGround(double X, double Y, double Z) const
    {
        const double u = (X - gx0) / cell - 0.5, w = (Y - gy0) / cell - 0.5;
        const int i = std::clamp(static_cast<int>(std::lround(u)), 0, W - 1);
        const int j = std::clamp(static_cast<int>(std::lround(w)), 0, H - 1);
        return (Z - zBase) - static_cast<double>(ground[static_cast<size_t>(j) * static_cast<size_t>(W) + static_cast<size_t>(i)]);
    }

    int64_t voxIndex(double c, double base) const { return static_cast<int64_t>(std::floor((c - base) / v)); }
};

Classifier::Classifier(const ClassifyParams& params) : m(std::make_unique<Impl>())
{
    m->prm = params;
    m->prm.voxel = std::max(0.05, params.voxel);
    m->prm.groundCell = std::max(0.05, params.groundCell);
    m->prm.maxBuilding = std::max(2.0, params.maxBuilding);
    m->prm.maxSlopeDeg = std::clamp(params.maxSlopeDeg, 1.0, 80.0);
    m->prm.groundTol = std::max(0.01, params.groundTol);
    m->cell = m->prm.groundCell;
    m->v = m->prm.voxel;
    m->vox.limit = params.maxVoxels;
}

Classifier::~Classifier() = default;

void Classifier::addForGround(const double* origin, const float* xyz, size_t n)
{
    Impl& s = *m;
    for (size_t i = 0; i < n; ++i) {
        const double X = origin[0] + xyz[3 * i], Y = origin[1] + xyz[3 * i + 1], Z = origin[2] + xyz[3 * i + 2];
        if (!std::isfinite(X) || !std::isfinite(Y) || !std::isfinite(Z))
            continue;
        const double fx = std::floor(X / s.cell), fy = std::floor(Y / s.cell);
        if (std::fabs(fx) > 2.0e9 || std::fabs(fy) > 2.0e9) {
            s.tooFar = true;
            continue;
        }
        const int64_t ix = static_cast<int64_t>(fx), iy = static_cast<int64_t>(fy);
        if (!s.anyPoint) {
            s.anyPoint = true;
            s.zBase = Z;
            s.minIx = s.maxIx = ix;
            s.minIy = s.maxIy = iy;
            s.zMin = Z;
        }
        s.minIx = std::min(s.minIx, ix); s.maxIx = std::max(s.maxIx, ix);
        s.minIy = std::min(s.minIy, iy); s.maxIy = std::max(s.maxIy, iy);
        s.zMin = std::min(s.zMin, Z);
        ZCell* c = s.cells.findOrInsert(cellKey(ix, iy));
        const float zr = static_cast<float>(Z - s.zBase);
        if (zr < c->z)
            c->z = zr;
    }
}

bool Classifier::finishGround(std::string* error)
{
    Impl& s = *m;
    auto fail = [&](const char* t) {
        if (error) *error = t;
        return false;
    };
    if (!s.anyPoint)
        return fail("Keine Punkte.");
    if (s.tooFar)
        return fail("Koordinaten zu gross fuer das Raster.");
    const int64_t Wl = s.maxIx - s.minIx + 1, Hl = s.maxIy - s.minIy + 1;
    if (Wl <= 0 || Hl <= 0 || static_cast<double>(Wl) * static_cast<double>(Hl) > static_cast<double>(s.prm.maxGridCells))
        return fail("Das Gebiet ist fuer die Bodenkarte zu gross: bitte die Rasterweite des Bodens erhoehen.");
    s.W = static_cast<int>(Wl);
    s.H = static_cast<int>(Hl);
    s.gx0 = static_cast<double>(s.minIx) * s.cell;
    s.gy0 = static_cast<double>(s.minIy) * s.cell;
    const size_t N = static_cast<size_t>(s.W) * static_cast<size_t>(s.H);
    const float inf = std::numeric_limits<float>::infinity();

    std::vector<float> z0(N, inf);
    for (size_t k = 0; k < s.cells.keys.size(); ++k) {
        const uint64_t key = s.cells.keys[k];
        if (key == kEmptyKey)
            continue;
        const int64_t ix = static_cast<int64_t>(key >> 32) - (1LL << 31);
        const int64_t iy = static_cast<int64_t>(key & 0xffffffffu) - (1LL << 31);
        z0[static_cast<size_t>(iy - s.minIy) * static_cast<size_t>(s.W) + static_cast<size_t>(ix - s.minIx)] = s.cells.vals[k].z;
    }
    s.cells = HashTable<ZCell>();       // Speicher freigeben (Neuzuweisung statt Zuruecksetzen)

    // Leere Zellen mit dem Wert der naechsten belegten fuellen (Abstandstransformation in zwei Durchlaeufen).
    std::vector<float> dist(N, 1e30f);
    for (size_t i = 0; i < N; ++i)
        if (z0[i] != inf)
            dist[i] = 0.f;
    const int W = s.W, H = s.H;
    auto relax = [&](int x, int y, int nx, int ny, float step) {
        if (nx < 0 || ny < 0 || nx >= W || ny >= H)
            return;
        const size_t c = static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x);
        const size_t n = static_cast<size_t>(ny) * static_cast<size_t>(W) + static_cast<size_t>(nx);
        if (dist[n] + step < dist[c]) {
            dist[c] = dist[n] + step;
            z0[c] = z0[n];
        }
    };
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            relax(x, y, x - 1, y, 1.f); relax(x, y, x, y - 1, 1.f);
            relax(x, y, x - 1, y - 1, 1.414f); relax(x, y, x + 1, y - 1, 1.414f);
        }
    for (int y = H - 1; y >= 0; --y)
        for (int x = W - 1; x >= 0; --x) {
            relax(x, y, x + 1, y, 1.f); relax(x, y, x, y + 1, 1.f);
            relax(x, y, x + 1, y + 1, 1.414f); relax(x, y, x - 1, y + 1, 1.414f);
        }
    dist.clear();
    dist.shrink_to_fit();

    // Progressiver morphologischer Filter: Oeffnen mit wachsendem Fenster. Zellen, die dabei um mehr als die
    // Hoehenschwelle sinken, sind Objekte (Gebaeude, Baeume, Fahrzeuge) und erhalten die geoeffnete Hoehe.
    std::vector<float> cur = z0, opened;
    std::vector<uint8_t> flagged(N, 0);
    const int rMax = std::max(1, static_cast<int>(std::ceil(s.prm.maxBuilding * 0.5 / s.cell)));
    std::vector<int> radii;
    for (int r = 1; r < rMax; r *= 2)
        radii.push_back(r);
    radii.push_back(rMax);
    const double tanSlope = std::tan(s.prm.maxSlopeDeg * 3.14159265358979323846 / 180.0);
    const double dhMax = 3.0;
    int prevR = 0;
    for (int r : radii) {
        opened = cur;
        filter2D(opened, W, H, r, /*isMin=*/true);
        filter2D(opened, W, H, r, /*isMin=*/false);
        const double dh = std::min(dhMax, tanSlope * (r - prevR) * s.cell + s.prm.groundTol);
        for (size_t i = 0; i < N; ++i) {
            if (static_cast<double>(cur[i]) - static_cast<double>(opened[i]) > dh)
                flagged[i] = 1;
            cur[i] = opened[i];
        }
        prevR = r;
    }
    s.ground.assign(N, 0.f);
    for (size_t i = 0; i < N; ++i)
        s.ground[i] = flagged[i] ? cur[i] : z0[i];
    return true;
}

void Classifier::addForFeatures(const double* origin, const float* xyz, const uint8_t* rgb, size_t n)
{
    Impl& s = *m;
    if (s.W == 0)
        return;
    const double zBaseVox = s.zMin;
    for (size_t i = 0; i < n; ++i) {
        const double X = origin[0] + xyz[3 * i], Y = origin[1] + xyz[3 * i + 1], Z = origin[2] + xyz[3 * i + 2];
        if (!std::isfinite(X) || !std::isfinite(Y) || !std::isfinite(Z))
            continue;
        if (s.isGround(X, Y, Z))
            continue;
        const int64_t ix = s.voxIndex(X, s.gx0), iy = s.voxIndex(Y, s.gy0), iz = s.voxIndex(Z, zBaseVox);
        if (ix < 0 || iy < 0 || iz < 0 || ix > kVoxMax || iy > kVoxMax || iz > kVoxMax)
            continue;
        VoxStat* vs = s.vox.findOrInsert(voxKey(ix, iy, iz));
        if (!vs)
            continue;
        const float ox = static_cast<float>((X - s.gx0) / s.v - (static_cast<double>(ix) + 0.5));
        const float oy = static_cast<float>((Y - s.gy0) / s.v - (static_cast<double>(iy) + 0.5));
        const float oz = static_cast<float>((Z - zBaseVox) / s.v - (static_cast<double>(iz) + 0.5));
        ++vs->n;
        vs->s[0] += ox; vs->s[1] += oy; vs->s[2] += oz;
        vs->q[0] += ox * ox; vs->q[1] += oy * oy; vs->q[2] += oz * oz;
        vs->q[3] += ox * oy; vs->q[4] += ox * oz; vs->q[5] += oy * oz;
        if (rgb) {
            const int r = rgb[3 * i], g = rgb[3 * i + 1], b = rgb[3 * i + 2];
            if (2 * g - r - b > 24 && g >= r && g >= b)
                ++vs->green;
        }
    }
}

bool Classifier::finishFeatures(std::string* error)
{
    Impl& s = *m;
    if (s.vox.overflow) {
        if (error)
            *error = "Zu viele Voxel fuer den Speicher: bitte die Voxelgroesse erhoehen.";
        return false;
    }
    const uint8_t kVeg = static_cast<uint8_t>(PointClass::Vegetation), kBld = static_cast<uint8_t>(PointClass::Building),
                  kEle = static_cast<uint8_t>(PointClass::Elevated);
    const double zBaseVox = s.zMin;
    const size_t cap = s.vox.keys.size();
    constexpr uint32_t kMinPts = 6;

    for (size_t k = 0; k < cap; ++k) {
        if (s.vox.keys[k] == kEmptyKey)
            continue;
        VoxStat& vs = s.vox.vals[k];
        vs.label = kEle;
        if (vs.n < kMinPts)
            continue;
        const double inv = 1.0 / vs.n;
        const double mx = vs.s[0] * inv, my = vs.s[1] * inv, mz = vs.s[2] * inv;
        const double cov[6] = {vs.q[0] * inv - mx * mx, vs.q[1] * inv - my * my, vs.q[2] * inv - mz * mz,
                               vs.q[3] * inv - mx * my, vs.q[4] * inv - mx * mz, vs.q[5] * inv - my * mz};
        double ev[3], nrm[3];
        eigen3(cov, ev, nrm);
        const double s1 = std::sqrt(std::max(ev[0], 0.0)), s2 = std::sqrt(std::max(ev[1], 0.0)), s3 = std::sqrt(std::max(ev[2], 0.0));
        if (s1 < 1e-6)
            continue;
        const double scatter = s3 / s1, planar = (s2 - s3) / s1;
        const double greenFrac = static_cast<double>(vs.green) * inv;
        if (scatter >= 0.25 || (greenFrac >= 0.6 && scatter >= 0.1 && planar < 0.4)) {
            vs.label = kVeg;
            continue;
        }
        if (planar >= 0.35 && scatter < 0.25) {
            const double nz = std::fabs(nrm[2]);
            if (nz < 0.3) {
                vs.label = kBld;                       // Wand
            } else {
                const uint64_t key = s.vox.keys[k];
                const int64_t ix = static_cast<int64_t>(key >> (2 * kVoxBits));
                const int64_t iy = static_cast<int64_t>((key >> kVoxBits) & kVoxMax);
                const int64_t iz = static_cast<int64_t>(key & kVoxMax);
                const double X = s.gx0 + (static_cast<double>(ix) + 0.5) * s.v;
                const double Y = s.gy0 + (static_cast<double>(iy) + 0.5) * s.v;
                const double Z = zBaseVox + (static_cast<double>(iz) + 0.5) * s.v;
                const double h = s.heightAboveGround(X, Y, Z);
                // Waagerechte Flaechen erst ab 2,5 m (Dach, Decke; darunter Tische, Fahrzeuge); schraege Flaechen
                // (Pult-/Satteldach, Boeschung ueber der Geländekante) schon ab 1 m.
                if ((nz >= 0.85 && h >= 2.5) || (nz < 0.85 && h >= 1.0)) {
                    vs.label = kBld;
                    vs.roof = 1;
                }
            }
        }
    }

    // Alles unter einem Dach gehoert zum Gebaeude (Dachstuhl, Balken, Inneneinrichtung wirken wie Streupunkte und
    // waeren sonst Vegetation): je Spalte (x, y) die hoechste Dachlage merken.
    {
        HashTable<float>& roofTop = s.roofTop;
        for (size_t k = 0; k < cap; ++k) {
            if (s.vox.keys[k] == kEmptyKey || !s.vox.vals[k].roof)
                continue;
            const uint64_t key = s.vox.keys[k];
            const int64_t ix = static_cast<int64_t>(key >> (2 * kVoxBits));
            const int64_t iy = static_cast<int64_t>((key >> kVoxBits) & kVoxMax);
            const float iz = static_cast<float>(key & kVoxMax);
            float* top = roofTop.findOrInsert(voxKey(ix, iy, 0));
            if (top && (*top == 0.f || iz > *top))
                *top = iz + 1.f;                          // +1: 0 bedeutet "kein Dach"
        }
        for (size_t k = 0; k < cap; ++k) {
            if (s.vox.keys[k] == kEmptyKey)
                continue;
            VoxStat& vs = s.vox.vals[k];
            if (vs.label != kVeg && vs.label != kEle)
                continue;
            const uint64_t key = s.vox.keys[k];
            const int64_t ix = static_cast<int64_t>(key >> (2 * kVoxBits));
            const int64_t iy = static_cast<int64_t>((key >> kVoxBits) & kVoxMax);
            const float iz = static_cast<float>(key & kVoxMax);
            if (const float* top = roofTop.find(voxKey(ix, iy, 0)))
                if (*top - 1.f - iz >= 2.f)               // mindestens zwei Voxel (1 m) ueber dem Voxel liegt ein Dach
                    vs.label = kBld;
        }
    }

    // Glaettung (zweimal): Ausreisser mit der Nachbarschaft (26 Voxel) abgleichen. Auf einer Kopie der Marken, damit die
    // Reihenfolge keine Rolle spielt.
    std::vector<uint8_t> next(cap, 0);
    for (int pass = 0; pass < 2; ++pass) {
    for (size_t k = 0; k < cap; ++k) {
        if (s.vox.keys[k] == kEmptyKey)
            continue;
        const uint64_t key = s.vox.keys[k];
        const int64_t ix = static_cast<int64_t>(key >> (2 * kVoxBits));
        const int64_t iy = static_cast<int64_t>((key >> kVoxBits) & kVoxMax);
        const int64_t iz = static_cast<int64_t>(key & kVoxMax);
        int nb = 0, nv = 0;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dy && !dz)
                        continue;
                    const int64_t jx = ix + dx, jy = iy + dy, jz = iz + dz;
                    if (jx < 0 || jy < 0 || jz < 0 || jx > kVoxMax || jy > kVoxMax || jz > kVoxMax)
                        continue;
                    const VoxStat* o = s.vox.find(voxKey(jx, jy, jz));
                    if (!o)
                        continue;
                    if (o->label == kBld) ++nb;
                    else if (o->label == kVeg) ++nv;
                }
        uint8_t l = s.vox.vals[k].label;
        if (l == kEle) {
            if (nb >= 3 && nb >= 2 * nv) l = kBld;
            else if (nv >= 3 && nv >= 2 * nb) l = kVeg;
        } else if (l == kVeg) {
            if (nb >= 6 && nb >= 2 * (nv + 1)) l = kBld;
        } else if (l == kBld) {
            if (nv >= 10 && nv >= 4 * (nb + 1)) l = kVeg;
        }
        next[k] = l;
    }
    for (size_t k = 0; k < cap; ++k)
        if (s.vox.keys[k] != kEmptyKey)
            s.vox.vals[k].label = next[k];
    }
    return true;
}

void Classifier::label(const double* origin, const float* xyz, size_t n, std::vector<uint8_t>& out, ClassifyStats* stats) const
{
    const Impl& s = *m;
    out.assign(n, static_cast<uint8_t>(PointClass::Unclassified));
    const double zBaseVox = s.zMin;
    for (size_t i = 0; i < n; ++i) {
        const double X = origin[0] + xyz[3 * i], Y = origin[1] + xyz[3 * i + 1], Z = origin[2] + xyz[3 * i + 2];
        uint8_t c = static_cast<uint8_t>(PointClass::Unclassified);
        if (std::isfinite(X) && std::isfinite(Y) && std::isfinite(Z)) {
            if (s.isGround(X, Y, Z)) {
                c = static_cast<uint8_t>(PointClass::Ground);
                // Boden unter einem Dach (Erdgeschoss, Garage) gehoert zum Gebaeude: mindestens 2 m bis zum Dach
                if (s.prm.separate && s.roofTop.used > 0) {
                    const int64_t ix = s.voxIndex(X, s.gx0), iy = s.voxIndex(Y, s.gy0), iz = s.voxIndex(Z, zBaseVox);
                    if (ix >= 0 && iy >= 0 && iz >= 0 && ix <= kVoxMax && iy <= kVoxMax)
                        if (const float* top = s.roofTop.find(voxKey(ix, iy, 0)))
                            if ((*top - 1.f) - static_cast<float>(iz) >= static_cast<float>(2.0 / s.v))
                                c = static_cast<uint8_t>(PointClass::Building);
                }
            } else {
                c = static_cast<uint8_t>(PointClass::Elevated);
                if (s.prm.separate) {
                    const int64_t ix = s.voxIndex(X, s.gx0), iy = s.voxIndex(Y, s.gy0), iz = s.voxIndex(Z, zBaseVox);
                    if (ix >= 0 && iy >= 0 && iz >= 0 && ix <= kVoxMax && iy <= kVoxMax && iz <= kVoxMax)
                        if (const VoxStat* v = s.vox.find(voxKey(ix, iy, iz)))
                            c = v->label;
                }
            }
        }
        out[i] = c;
        if (stats) {
            ++stats->counts[c];
            ++stats->total;
        }
    }
}

double Classifier::groundHeightAt(double x, double y) const
{
    const Impl& s = *m;
    if (s.W == 0)
        return std::numeric_limits<double>::quiet_NaN();
    const int i = static_cast<int>(std::floor((x - s.gx0) / s.cell)), j = static_cast<int>(std::floor((y - s.gy0) / s.cell));
    if (i < 0 || j < 0 || i >= s.W || j >= s.H)
        return std::numeric_limits<double>::quiet_NaN();
    return s.zBase + static_cast<double>(s.ground[static_cast<size_t>(j) * static_cast<size_t>(s.W) + static_cast<size_t>(i)]);
}

}  // namespace pc::core
