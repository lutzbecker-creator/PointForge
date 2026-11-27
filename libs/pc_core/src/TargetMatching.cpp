#include <pc/core/TargetMatching.h>
#include <algorithm>
#include <cmath>
#include <set>

namespace pc::core {

double thumbSimilarity(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int size)
{
    if (size < 24 || a.size() != static_cast<size_t>(size) * size || b.size() != a.size())
        return -1;
    const int c = size * 5 / 8;                 // Mitte
    const int off = (size - c) / 2;
    const int maxShift = std::max(2, size / 20);
    double best = -1;
    for (int dy = -maxShift; dy <= maxShift; dy += 2)
        for (int dx = -maxShift; dx <= maxShift; dx += 2) {
            double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
            const double n = static_cast<double>(c) * c;
            for (int y = 0; y < c; ++y)
                for (int x = 0; x < c; ++x) {
                    const double va = a[static_cast<size_t>(off + y) * size + (off + x)];
                    const double vb = b[static_cast<size_t>(off + y + dy) * size + (off + x + dx)];
                    sa += va; sb += vb; saa += va * va; sbb += vb * vb; sab += va * vb;
                }
            const double cov = sab - sa * sb / n, va = saa - sa * sa / n, vb = sbb - sb * sb / n;
            if (va < 1e-6 || vb < 1e-6)
                continue;
            best = std::max(best, cov / std::sqrt(va * vb));
        }
    return best < 0 ? (best == -1 ? -1 : 0) : best;
}

std::map<std::string, NumberSuggestion> suggestNumbers(const std::vector<TargetObservation>& obs, double radius)
{
    struct Pending { size_t b; NumberSuggestion s; double score; };
    std::vector<Pending> pending;
    for (size_t b = 0; b < obs.size(); ++b) {
        if (!obs[b].number.empty())
            continue;
        // beste Kandidaten je Nummer
        std::map<std::string, NumberSuggestion> perNumber;
        for (size_t a = 0; a < obs.size(); ++a) {
            if (obs[a].number.empty() || obs[a].scanId == obs[b].scanId)
                continue;
            const double dx = obs[a].world[0] - obs[b].world[0], dy = obs[a].world[1] - obs[b].world[1], dz = obs[a].world[2] - obs[b].world[2];
            const double d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (d > radius)
                continue;
            NumberSuggestion s;
            s.number = obs[a].number; s.fromId = obs[a].id; s.distance = d;
            if (obs[a].thumbSize > 0 && obs[a].thumbSize == obs[b].thumbSize)
                s.similarity = thumbSimilarity(obs[a].thumb, obs[b].thumb, obs[a].thumbSize);
            auto it = perNumber.find(s.number);
            if (it == perNumber.end() || d < it->second.distance)
                perNumber[s.number] = s;
        }
        if (perNumber.empty())
            continue;
        std::vector<NumberSuggestion> c;
        for (auto& kv : perNumber) c.push_back(kv.second);
        std::sort(c.begin(), c.end(), [](const NumberSuggestion& x, const NumberSuggestion& y) { return x.distance < y.distance; });
        if (c.size() > 1) {
            const NumberSuggestion& p = c[0];
            const NumberSuggestion& q = c[1];
            const bool nearer = p.distance < 0.5 * q.distance;
            const bool alike = p.similarity >= 0 && q.similarity >= 0 && p.similarity > q.similarity + 0.2;
            if (!nearer && !alike)
                continue;                              // nicht eindeutig
        }
        if (c[0].similarity >= 0 && c[0].similarity < 0.15 && c.size() > 1)
            continue;
        pending.push_back({b, c[0], c[0].distance});
    }
    // dieselbe Nummer pro Scan nur einmal (das naeheste Ziel gewinnt); bereits vergebene Nummern des Scans zaehlen mit
    std::sort(pending.begin(), pending.end(), [](const Pending& x, const Pending& y) { return x.score < y.score; });
    std::set<std::pair<std::string, std::string>> used;
    for (const auto& o : obs)
        if (!o.number.empty())
            used.insert({o.scanId, o.number});
    std::map<std::string, NumberSuggestion> out;
    for (const Pending& p : pending) {
        const auto key = std::make_pair(obs[p.b].scanId, p.s.number);
        if (used.count(key))
            continue;
        used.insert(key);
        out[obs[p.b].id] = p.s;
    }
    return out;
}

}  // namespace pc::core
