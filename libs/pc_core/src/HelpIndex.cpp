#include <pc/core/HelpIndex.h>
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <map>
#include <set>
#include <sstream>

namespace pc::core {
namespace {

// UTF-8: ein Zeichen ab Position i lesen; liefert Codepunkt und Laenge.
unsigned decode(const std::string& s, size_t i, size_t& len)
{
    const unsigned char c = static_cast<unsigned char>(s[i]);
    len = 1;
    if (c < 0x80)
        return c;
    auto cont = [&](size_t k) { return i + k < s.size() && (static_cast<unsigned char>(s[i + k]) & 0xC0) == 0x80; };
    if ((c & 0xE0) == 0xC0 && cont(1)) { len = 2; return ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3Fu); }
    if ((c & 0xF0) == 0xE0 && cont(1) && cont(2)) {
        len = 3;
        return ((c & 0x0Fu) << 12) | ((static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 6) | (static_cast<unsigned char>(s[i + 2]) & 0x3Fu);
    }
    return c;
}

const char* foldChar(unsigned cp, char* buf)
{
    if (cp < 0x80) {
        buf[0] = static_cast<char>(cp >= 'A' && cp <= 'Z' ? cp + 32 : cp);
        buf[1] = 0;
        return buf;
    }
    switch (cp) {
    case 0xE4: case 0xC4: case 0xE0: case 0xE1: case 0xE2: case 0xC0: case 0xC1: case 0xC2: return "a";
    case 0xF6: case 0xD6: case 0xF2: case 0xF3: case 0xF4: case 0xD2: case 0xD3: case 0xD4: return "o";
    case 0xFC: case 0xDC: case 0xF9: case 0xFA: case 0xFB: case 0xD9: case 0xDA: case 0xDB: return "u";
    case 0xE8: case 0xE9: case 0xEA: case 0xC8: case 0xC9: case 0xCA: return "e";
    case 0xDF: return "ss";
    case 0x2013: case 0x2014: return "-";
    default: return nullptr;                 // anderes Zeichen unveraendert uebernehmen
    }
}

std::vector<std::string> words(const std::string& folded)
{
    std::vector<std::string> w;
    std::string cur;
    for (unsigned char c : folded) {
        if (std::isalnum(c) || c >= 0x80) {
            cur.push_back(static_cast<char>(c));
        } else if (!cur.empty()) {
            w.push_back(cur);
            cur.clear();
        }
    }
    if (!cur.empty())
        w.push_back(cur);
    return w;
}

size_t countOccurrences(const std::string& hay, const std::string& needle, size_t cap, size_t* first)
{
    size_t n = 0, pos = 0;
    if (first)
        *first = std::string::npos;
    while ((pos = hay.find(needle, pos)) != std::string::npos) {
        if (n == 0 && first)
            *first = pos;
        if (++n >= cap)
            break;
        pos += needle.size();
    }
    return n;
}

std::string cleanSnippet(const std::string& s)
{
    std::string out;
    bool space = false;
    for (unsigned char c : s) {
        if (c == '#' || c == '*' || c == '`' || c == '|' || c == '>' || c == '_') {
            continue;
        }
        if (c == '\n' || c == '\r' || c == '\t' || c == ' ') {
            if (!space && !out.empty())
                out.push_back(' ');
            space = true;
        } else {
            out.push_back(static_cast<char>(c));
            space = false;
        }
    }
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    return out;
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r'))
        ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r'))
        --b;
    return s.substr(a, b - a);
}

}  // namespace

std::string HelpIndex::fold(const std::string& s, std::vector<unsigned>* pos)
{
    std::string out;
    if (pos)
        pos->clear();
    char buf[2];
    for (size_t i = 0; i < s.size();) {
        size_t len = 1;
        const unsigned cp = decode(s, i, len);
        const char* f = foldChar(cp, buf);
        if (f) {
            for (const char* p = f; *p; ++p) {
                out.push_back(*p);
                if (pos)
                    pos->push_back(static_cast<unsigned>(i));
            }
        } else {
            for (size_t k = 0; k < len; ++k) {
                out.push_back(s[i + k]);
                if (pos)
                    pos->push_back(static_cast<unsigned>(i));
            }
        }
        i += len;
    }
    return out;
}

std::string HelpIndex::parseTitle(const std::string& markdown, const std::string& fallback)
{
    std::istringstream in(markdown);
    std::string line;
    while (std::getline(in, line)) {
        const std::string t = trim(line);
        if (t.empty())
            continue;
        if (t.rfind("# ", 0) == 0)
            return trim(t.substr(2));
        break;
    }
    return fallback;
}

void HelpIndex::addTopic(const std::string& id, const std::string& markdown, const std::string& parent)
{
    HelpTopic t;
    t.id = id;
    t.title = parseTitle(markdown, id);
    t.parent = parent;
    t.text = markdown;
    t.folded = fold(markdown, &t.foldedPos);
    auto it = std::find_if(m_topics.begin(), m_topics.end(), [&](const HelpTopic& x) { return x.id == id; });
    if (it != m_topics.end()) {
        t.parent = parent.empty() ? it->parent : parent;
        *it = std::move(t);
    } else {
        m_topics.push_back(std::move(t));
    }
    sortTopics();
}

void HelpIndex::setToc(const std::string& tocText)
{
    m_tocOrder.clear();
    m_tocParent.clear();
    std::istringstream in(tocText);
    std::string line;
    std::vector<std::string> stack;            // Eltern je Ebene
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const std::string t = trim(line);
        if (t.empty() || t[0] == '#')
            continue;
        size_t ind = 0;
        while (ind < line.size() && line[ind] == ' ')
            ++ind;
        const size_t level = ind / 2;
        stack.resize(std::min(stack.size(), level));
        const std::string parent = stack.empty() ? std::string() : stack.back();
        m_tocOrder.push_back(t);
        m_tocParent.emplace_back(t, parent);
        stack.push_back(t);
    }
    sortTopics();
}

void HelpIndex::sortTopics()
{
    std::map<std::string, int> pos;
    for (size_t i = 0; i < m_tocOrder.size(); ++i)
        pos[m_tocOrder[i]] = static_cast<int>(i);
    std::map<std::string, std::string> par(m_tocParent.begin(), m_tocParent.end());
    int extra = static_cast<int>(m_tocOrder.size());
    for (auto& t : m_topics) {
        auto p = pos.find(t.id);
        t.order = p != pos.end() ? p->second : extra++;
        auto q = par.find(t.id);
        if (q != par.end())
            t.parent = q->second;                 // die Gliederung bestimmt die Ebene
    }
    std::stable_sort(m_topics.begin(), m_topics.end(), [](const HelpTopic& a, const HelpTopic& b) { return a.order < b.order; });
}

const HelpTopic* HelpIndex::find(const std::string& id) const
{
    for (const auto& t : m_topics)
        if (t.id == id)
            return &t;
    return nullptr;
}

std::vector<std::string> HelpIndex::children(const std::string& parent) const
{
    std::vector<std::string> r;
    for (const auto& t : m_topics)
        if (t.parent == parent)
            r.push_back(t.id);
    return r;
}

std::vector<HelpHit> HelpIndex::search(const std::string& query, size_t maxHits) const
{
    std::vector<HelpHit> hits;
    const std::vector<std::string> q = words(fold(query));
    if (q.empty())
        return hits;
    for (const auto& t : m_topics) {
        const std::string title = fold(t.title);
        double score = 0;
        size_t firstPos = std::string::npos;
        bool all = true;
        for (const auto& w : q) {
            size_t first = 0;
            const size_t n = countOccurrences(t.folded, w, 8, &first);
            const bool inTitle = title.find(w) != std::string::npos;
            const bool inId = t.id.find(w) != std::string::npos;
            if (n == 0 && !inTitle && !inId) {
                all = false;
                break;
            }
            score += static_cast<double>(n) + (inTitle ? 12.0 : 0.0) + (inId ? 4.0 : 0.0);
            if (title.rfind(w, 0) == 0)
                score += 4.0;
            if (n > 0 && (firstPos == std::string::npos || first < firstPos))
                firstPos = first;
        }
        if (!all)
            continue;
        HelpHit h;
        h.id = t.id;
        h.score = score;
        if (firstPos != std::string::npos && firstPos < t.foldedPos.size()) {
            size_t start = t.foldedPos[firstPos];
            size_t a = start > 50 ? start - 50 : 0;
            size_t b = std::min(t.text.size(), start + 110);
            while (a > 0 && (static_cast<unsigned char>(t.text[a]) & 0xC0) == 0x80)
                --a;
            while (b < t.text.size() && (static_cast<unsigned char>(t.text[b]) & 0xC0) == 0x80)
                ++b;
            h.snippet = (a > 0 ? "… " : "") + cleanSnippet(t.text.substr(a, b - a)) + (b < t.text.size() ? " …" : "");
        } else {
            h.snippet = cleanSnippet(t.text.substr(0, 120));
        }
        hits.push_back(std::move(h));
    }
    std::stable_sort(hits.begin(), hits.end(), [](const HelpHit& a, const HelpHit& b) { return a.score > b.score; });
    if (hits.size() > maxHits)
        hits.resize(maxHits);
    return hits;
}

std::vector<std::string> HelpIndex::links(const std::string& id) const
{
    std::vector<std::string> r;
    const HelpTopic* t = find(id);
    if (!t)
        return r;
    const std::string key = "](topic:";
    size_t pos = 0;
    while ((pos = t->text.find(key, pos)) != std::string::npos) {
        const size_t a = pos + key.size();
        const size_t b = t->text.find(')', a);
        if (b == std::string::npos)
            break;
        r.push_back(t->text.substr(a, b - a));
        pos = b;
    }
    return r;
}

std::vector<std::string> HelpIndex::validate() const
{
    std::vector<std::string> err;
    std::set<std::string> ids;
    for (const auto& t : m_topics)
        ids.insert(t.id);
    for (const auto& id : m_tocOrder)
        if (!ids.count(id))
            err.push_back("Gliederung nennt \"" + id + "\", es gibt dazu kein Thema");
    for (const auto& t : m_topics) {
        if (t.text.size() < 20)
            err.push_back("Thema \"" + t.id + "\" hat (fast) keinen Text");
        if (t.title == t.id)
            err.push_back("Thema \"" + t.id + "\" hat keine Ueberschrift \"# Titel\"");
        for (const auto& l : links(t.id))
            if (!ids.count(l))
                err.push_back("Thema \"" + t.id + "\" verweist auf \"" + l + "\", das es nicht gibt");
    }
    return err;
}

}  // namespace pc::core
