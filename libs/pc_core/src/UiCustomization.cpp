#include <pc/core/UiCustomization.h>
#include <algorithm>
#include <cctype>
#include <sstream>

namespace pc::core {
namespace {

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a])))
        ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        --b;
    return s.substr(a, b - a);
}

bool endsWith(const std::string& s, const std::string& suffix)
{
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::vector<std::string> splitTabs(const std::string& line)
{
    std::vector<std::string> f;
    size_t pos = 0;
    while (true) {
        const size_t t = line.find('\t', pos);
        if (t == std::string::npos) {
            f.push_back(line.substr(pos));
            break;
        }
        f.push_back(line.substr(pos, t - pos));
        pos = t + 1;
    }
    return f;
}

std::string join(const std::vector<std::string>& v)
{
    std::string r;
    for (size_t i = 0; i < v.size(); ++i)
        r += (i ? "," : "") + v[i];
    return r;
}

bool plain(const std::string& s)
{
    return s.find('\t') == std::string::npos && s.find('\n') == std::string::npos && s.find('\r') == std::string::npos;
}

}  // namespace

void UiCustomizationData::clear()
{
    commands.clear();
    tabTitles.clear();
    tabOrder.clear();
    menuOrder.clear();
    windowState.clear();
}

std::string UiCustomizationData::checkWorkspaceName(const std::string& nameIn)
{
    const std::string name = trim(nameIn);
    if (name.empty())
        return "Der Name fehlt.";
    if (name.size() > 40)
        return "Der Name ist zu lang (höchstens 40 Zeichen).";
    for (unsigned char ch : name)
        if (ch < 32 || std::string("\\/:*?\"<>|").find(static_cast<char>(ch)) != std::string::npos)
            return "Der Name darf keines der Zeichen \\ / : * ? \" < > | enthalten.";
    std::string low;
    for (char ch : name)
        low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    if (low == "standard")
        return "„Standard“ ist der fest eingebaute Arbeitsbereich; wähle einen anderen Namen.";
    if (name.front() == '.')
        return "Der Name darf nicht mit einem Punkt beginnen.";
    return {};
}

std::vector<std::string> UiCustomizationData::splitList(const std::string& s)
{
    std::vector<std::string> r;
    std::string cur;
    for (char c : s + ",") {
        if (c == ',') {
            const std::string t = trim(cur);
            if (!t.empty())
                r.push_back(t);
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    return r;
}

std::string UiCustomizationData::menuFolder(const std::string& menuPath, const std::string& title)
{
    if (menuPath.empty())
        return {};
    if (!title.empty() && endsWith(menuPath, "/" + title))
        return menuPath.substr(0, menuPath.size() - title.size() - 1);
    const size_t slash = menuPath.rfind('/');
    return slash == std::string::npos ? std::string() : menuPath.substr(0, slash);
}

std::string UiCustomizationData::set(const std::string& id, const std::string& field, const std::string& valueIn)
{
    if (id.empty())
        return "Befehl fehlt.";
    const std::string value = trim(valueIn);
    if (!plain(value))
        return "Der Wert darf keinen Tabulator und keinen Zeilenumbruch enthalten.";
    const bool remove = value == "default" || value == "standard";
    UiCmdEdit& e = commands[id];
    std::string err;
    if (field == "title") {
        if (remove) e.title.reset(); else if (value.empty()) err = "Der Name darf nicht leer sein."; else e.title = value;
    } else if (field == "shortcut") {
        if (remove) e.shortcut.reset(); else e.shortcut = value.empty() ? kUiNone : value;
    } else if (field == "menu") {
        if (remove) e.menu.reset(); else if (value.empty()) err = "Menüordner fehlt (z. B. Ansicht/Farbmodus) oder - für kein Menü."; else e.menu = value;
    } else if (field == "tab") {
        if (remove) e.tab.reset(); else if (value.empty()) err = "Reiter fehlt oder - für kein Ribbon."; else e.tab = value;
    } else if (field == "group") {
        if (remove) e.group.reset(); else if (value.empty()) err = "Gruppenname fehlt."; else e.group = value;
    } else if (field == "order") {
        if (remove) {
            e.order.reset();
        } else {
            try {
                size_t used = 0;
                const int n = std::stoi(value, &used);
                if (used != value.size())
                    err = "Die Reihenfolge muss eine ganze Zahl sein.";
                else
                    e.order = n;
            } catch (...) {
                err = "Die Reihenfolge muss eine ganze Zahl sein.";
            }
        }
    } else {
        err = "Unbekanntes Feld \"" + field + "\" (title, shortcut, menu, tab, group, order).";
    }
    if (commands[id].empty())
        commands.erase(id);
    return err;
}

std::string UiCustomizationData::serialize() const
{
    std::ostringstream o;
    o << "PointForge-UI 1\n# Anpassung der Oberfläche; nur Abweichungen vom Standard. Felder durch Tabulator getrennt.\n";
    for (const auto& [id, e] : commands) {
        if (e.title) o << "cmd\t" << id << "\ttitle\t" << *e.title << "\n";
        if (e.shortcut) o << "cmd\t" << id << "\tshortcut\t" << *e.shortcut << "\n";
        if (e.menu) o << "cmd\t" << id << "\tmenu\t" << *e.menu << "\n";
        if (e.tab) o << "cmd\t" << id << "\ttab\t" << *e.tab << "\n";
        if (e.group) o << "cmd\t" << id << "\tgroup\t" << *e.group << "\n";
        if (e.order) o << "cmd\t" << id << "\torder\t" << *e.order << "\n";
    }
    for (const auto& [tab, title] : tabTitles)
        o << "tabtitle\t" << tab << "\t" << title << "\n";
    if (!tabOrder.empty())
        o << "taborder\t" << join(tabOrder) << "\n";
    if (!menuOrder.empty())
        o << "menuorder\t" << join(menuOrder) << "\n";
    if (!windowState.empty())
        o << "windowstate\t" << windowState << "\n";
    return o.str();
}

UiCustomizationData UiCustomizationData::parse(const std::string& text, std::vector<std::string>* errors)
{
    UiCustomizationData d;
    std::istringstream in(text);
    std::string line;
    int no = 0;
    auto fail = [&](const std::string& m) {
        if (errors)
            errors->push_back("Zeile " + std::to_string(no) + ": " + m);
    };
    bool header = false;
    while (std::getline(in, line)) {
        ++no;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (trim(line).empty() || trim(line)[0] == '#')
            continue;
        if (!header) {
            header = true;
            if (line.rfind("PointForge-UI", 0) != 0) {
                fail("Das ist keine Datei zur Oberflächenanpassung (Kopfzeile fehlt).");
                return d;
            }
            continue;
        }
        const auto f = splitTabs(line);
        if (f[0] == "cmd" && f.size() == 4) {
            const std::string e = d.set(f[1], f[2], f[3]);
            if (!e.empty())
                fail(e);
        } else if (f[0] == "tabtitle" && f.size() == 3) {
            d.tabTitles[f[1]] = f[2];
        } else if (f[0] == "taborder" && f.size() == 2) {
            d.tabOrder = splitList(f[1]);
        } else if (f[0] == "menuorder" && f.size() == 2) {
            d.menuOrder = splitList(f[1]);
        } else if (f[0] == "windowstate" && f.size() == 2) {
            d.windowState = f[1];
        } else {
            fail("Zeile nicht verstanden.");
        }
    }
    if (!header)
        fail("Die Datei ist leer.");
    return d;
}

void UiCustomizationData::apply(UiPlacement& p, const UiCmdEdit& e, bool protectedMenu)
{
    const std::string origTitle = p.title;
    const std::string folder = e.menu ? *e.menu : menuFolder(p.menuPath, origTitle);
    if (e.title)
        p.title = *e.title;
    if (e.menu && *e.menu == kUiNone && !protectedMenu) {
        p.menuPath.clear();
    } else if (!folder.empty() && folder != kUiNone && (e.menu || e.title)) {
        p.menuPath = folder + "/" + p.title;                         // Pfad neu aus Ordner und (neuem) Namen
    }
    if (e.tab)
        p.ribbonTab = *e.tab == kUiNone ? std::string() : *e.tab;
    if (e.group)
        p.ribbonGroup = *e.group;
    if (!p.ribbonTab.empty() && p.ribbonGroup.empty())
        p.ribbonGroup = "Allgemein";
    if (e.shortcut)
        p.shortcut = *e.shortcut == kUiNone ? std::string() : *e.shortcut;
    if (e.order)
        p.order = *e.order;
}

}  // namespace pc::core
