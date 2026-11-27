#include <pc/core/Panorama.h>
#include <algorithm>
#include <cmath>

namespace pc::core {

namespace {
constexpr double kPi = 3.14159265358979323846;
}

PanoramaBuilder::PanoramaBuilder(int width, int height)
    : m_w(std::max(2, width)), m_h(std::max(2, height)),
      m_depth(static_cast<size_t>(m_w) * static_cast<size_t>(m_h), -1.f),
      m_rgb(static_cast<size_t>(m_w) * static_cast<size_t>(m_h) * 3, 0),
      m_int(static_cast<size_t>(m_w) * static_cast<size_t>(m_h), std::numeric_limits<float>::quiet_NaN())
{
}

void PanoramaBuilder::add(double dx, double dy, double dz, uint8_t r, uint8_t g, uint8_t b, float intensity)
{
    const double range = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (range < 1e-6)
        return;
    const double az = std::atan2(dy, dx);                                   // -pi..pi, +Y = links
    const double el = std::asin(std::clamp(dz / range, -1.0, 1.0));         // -pi/2..pi/2
    int u = static_cast<int>(std::floor((0.5 - az / (2.0 * kPi)) * m_w));
    int v = static_cast<int>(std::floor((0.5 - el / kPi) * m_h));
    u = ((u % m_w) + m_w) % m_w;
    v = std::clamp(v, 0, m_h - 1);
    const size_t i = static_cast<size_t>(v) * static_cast<size_t>(m_w) + static_cast<size_t>(u);
    if (m_depth[i] >= 0.f && m_depth[i] <= static_cast<float>(range))
        return;
    m_depth[i] = static_cast<float>(range);
    m_rgb[3 * i] = r;
    m_rgb[3 * i + 1] = g;
    m_rgb[3 * i + 2] = b;
    m_int[i] = intensity;
    ++m_added;
}

void PanoramaBuilder::fillGaps(int fillIterations)
{
    // Luecken aus den Nachbarn fuellen (nahester Nachbar gewinnt); waagerecht umlaufend.
    std::vector<float> d2(m_depth.size());
    std::vector<uint8_t> c2(m_rgb.size());
    std::vector<float> i2(m_int.size());
    for (int it = 0; it < fillIterations; ++it) {
        d2 = m_depth;
        c2 = m_rgb;
        i2 = m_int;
        bool any = false;
        for (int y = 0; y < m_h; ++y) {
            for (int x = 0; x < m_w; ++x) {
                const size_t i = static_cast<size_t>(y) * static_cast<size_t>(m_w) + static_cast<size_t>(x);
                if (m_depth[i] >= 0.f)
                    continue;
                float best = -1.f;
                size_t bi = 0;
                for (int dy = -1; dy <= 1; ++dy) {
                    const int yy = y + dy;
                    if (yy < 0 || yy >= m_h)
                        continue;
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0)
                            continue;
                        const int xx = (x + dx + m_w) % m_w;
                        const size_t j = static_cast<size_t>(yy) * static_cast<size_t>(m_w) + static_cast<size_t>(xx);
                        if (m_depth[j] >= 0.f && (best < 0.f || m_depth[j] < best)) {
                            best = m_depth[j];
                            bi = j;
                        }
                    }
                }
                if (best >= 0.f) {
                    d2[i] = best;
                    c2[3 * i] = m_rgb[3 * bi];
                    c2[3 * i + 1] = m_rgb[3 * bi + 1];
                    c2[3 * i + 2] = m_rgb[3 * bi + 2];
                    i2[i] = m_int[bi];
                    any = true;
                }
            }
        }
        m_depth.swap(d2);
        m_rgb.swap(c2);
        m_int.swap(i2);
        if (!any)
            break;
    }
}

PanoramaImage PanoramaBuilder::finish(int fillIterations, uint8_t bgR, uint8_t bgG, uint8_t bgB)
{
    fillGaps(fillIterations);
    PanoramaImage img;
    img.width = m_w;
    img.height = m_h;
    img.rgb = std::move(m_rgb);
    for (size_t i = 0; i < m_depth.size(); ++i)
        if (m_depth[i] < 0.f) {
            img.rgb[3 * i] = bgR;
            img.rgb[3 * i + 1] = bgG;
            img.rgb[3 * i + 2] = bgB;
        }
    return img;
}

namespace {
// Unteres/oberes Perzentil (0..1) der gueltigen Werte, aus einer Stichprobe.
void percentileRange(const std::vector<float>& v, double pLo, double pHi, float& lo, float& hi)
{
    std::vector<float> s;
    const size_t step = std::max<size_t>(1, v.size() / 400000);
    for (size_t i = 0; i < v.size(); i += step)
        if (std::isfinite(v[i]))
            s.push_back(v[i]);
    lo = 0.f;
    hi = 1.f;
    if (s.empty())
        return;
    auto at = [&](double p) {
        const size_t k = std::min(s.size() - 1, static_cast<size_t>(p * static_cast<double>(s.size() - 1)));
        std::nth_element(s.begin(), s.begin() + static_cast<std::ptrdiff_t>(k), s.end());
        return s[k];
    };
    lo = at(pLo);
    hi = at(pHi);
    if (!(hi > lo))
        hi = lo + 1e-6f;
}
}  // namespace

PanoramaLayers PanoramaBuilder::finishLayers(int fillIterations, uint8_t bgR, uint8_t bgG, uint8_t bgB)
{
    fillGaps(fillIterations);
    const size_t N = m_depth.size();
    const size_t W = static_cast<size_t>(m_w), H = static_cast<size_t>(m_h);
    PanoramaLayers L;
    L.depth = m_depth;
    for (PanoramaImage* im : {&L.rgb, &L.normal, &L.intensity, &L.reflectance}) {
        im->width = m_w;
        im->height = m_h;
        im->rgb.assign(N * 3, 0);
    }
    auto setBg = [&](PanoramaImage& im, size_t i) { im.rgb[3 * i] = bgR; im.rgb[3 * i + 1] = bgG; im.rgb[3 * i + 2] = bgB; };

    // Richtung je Pixel (Einheitsvektor) vorab: Zeilenweise nur von der Zeile abhaengig
    std::vector<double> cosEl(H), sinEl(H), cosAz(W), sinAz(W);
    for (size_t y = 0; y < H; ++y) {
        const double el = (0.5 - (static_cast<double>(y) + 0.5) / static_cast<double>(H)) * kPi;
        cosEl[y] = std::cos(el);
        sinEl[y] = std::sin(el);
    }
    for (size_t x = 0; x < W; ++x) {
        const double az = (0.5 - (static_cast<double>(x) + 0.5) / static_cast<double>(W)) * 2.0 * kPi;
        cosAz[x] = std::cos(az);
        sinAz[x] = std::sin(az);
    }
    auto pos = [&](size_t x, size_t y, double* p) {
        const double r = m_depth[y * W + x];
        p[0] = r * cosEl[y] * cosAz[x];
        p[1] = r * cosEl[y] * sinAz[x];
        p[2] = r * sinEl[y];
    };

    // Intensitaet und Reflektivitaet (Intensitaet x Entfernung^2: gleiches Material ergibt in jeder Entfernung gleiche Werte)
    std::vector<float> refl(N, std::numeric_limits<float>::quiet_NaN());
    bool any = false;
    for (size_t i = 0; i < N; ++i)
        if (m_depth[i] >= 0.f && std::isfinite(m_int[i])) {
            refl[i] = m_int[i] * m_depth[i] * m_depth[i];
            any = true;
        }
    L.hasIntensity = any;
    float iLo = 0, iHi = 1, rLo = 0, rHi = 1;
    if (any) {
        percentileRange(m_int, 0.01, 0.99, iLo, iHi);
        percentileRange(refl, 0.02, 0.995, rLo, rHi);
    }

    for (size_t y = 0; y < H; ++y) {
        for (size_t x = 0; x < W; ++x) {
            const size_t i = y * W + x;
            if (m_depth[i] < 0.f) {
                for (PanoramaImage* im : {&L.rgb, &L.normal, &L.intensity, &L.reflectance})
                    setBg(*im, i);
                continue;
            }
            std::copy_n(&m_rgb[3 * i], 3, &L.rgb.rgb[3 * i]);

            // Normale aus den Nachbarn (je 2 Pixel weit) im Entfernungsbild, zum Scanner hin ausgerichtet
            uint8_t nr = 160, ng = 160, nb = 160;
            {
                const size_t xl = (x + W - 2) % W, xr = (x + 2) % W;
                const size_t yu = y >= 2 ? y - 2 : 0, yd = std::min(H - 1, y + 2);
                if (m_depth[y * W + xl] >= 0.f && m_depth[y * W + xr] >= 0.f && m_depth[yu * W + x] >= 0.f && m_depth[yd * W + x] >= 0.f
                    && yd > yu) {
                    double a[3], b[3], c[3], d[3], p[3];
                    pos(xl, y, a);
                    pos(xr, y, b);
                    pos(x, yu, c);
                    pos(x, yd, d);
                    pos(x, y, p);
                    const double tx[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
                    const double ty[3] = {d[0] - c[0], d[1] - c[1], d[2] - c[2]};
                    double n[3] = {tx[1] * ty[2] - tx[2] * ty[1], tx[2] * ty[0] - tx[0] * ty[2], tx[0] * ty[1] - tx[1] * ty[0]};
                    const double len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                    if (len > 1e-12) {
                        for (double& v : n)
                            v /= len;
                        nr = static_cast<uint8_t>(40.0 + 215.0 * std::min(1.0, std::fabs(n[0])));
                        ng = static_cast<uint8_t>(40.0 + 215.0 * std::min(1.0, std::fabs(n[1])));
                        nb = static_cast<uint8_t>(40.0 + 215.0 * std::min(1.0, std::fabs(n[2])));
                    }
                }
            }
            L.normal.rgb[3 * i] = nr;
            L.normal.rgb[3 * i + 1] = ng;
            L.normal.rgb[3 * i + 2] = nb;

            if (std::isfinite(m_int[i])) {
                const float t = std::clamp((m_int[i] - iLo) / (iHi - iLo), 0.f, 1.f);
                const auto g = static_cast<uint8_t>(255.f * t);
                L.intensity.rgb[3 * i] = L.intensity.rgb[3 * i + 1] = L.intensity.rgb[3 * i + 2] = g;
                const float tr = std::clamp((refl[i] - rLo) / (rHi - rLo), 0.f, 1.f);
                const auto gr = static_cast<uint8_t>(255.f * tr);
                L.reflectance.rgb[3 * i] = L.reflectance.rgb[3 * i + 1] = L.reflectance.rgb[3 * i + 2] = gr;
            } else {
                setBg(L.intensity, i);
                setBg(L.reflectance, i);
            }
        }
    }
    return L;
}

}  // namespace pc::core
