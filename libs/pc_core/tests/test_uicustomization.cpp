// Anpassung der Oberflaeche (Qt-frei).
#include <pc/core/UiCustomization.h>
#include <cstdio>

using namespace pc::core;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main()
{
    CHECK(UiCustomizationData::menuFolder("Ansicht/Farbmodus/RGB", "RGB") == "Ansicht/Farbmodus");
    CHECK(UiCustomizationData::menuFolder("Werkzeuge/Gizmo ein/aus", "Gizmo ein/aus") == "Werkzeuge");
    CHECK(UiCustomizationData::menuFolder("", "x").empty());
    CHECK(UiCustomizationData::splitList(" a, b ,,c ").size() == 3);

    UiCustomizationData d;
    CHECK(d.empty());
    CHECK(d.set("view.color.rgb", "title", "Echtfarben").empty());
    CHECK(d.set("view.color.rgb", "shortcut", "Ctrl+Shift+R").empty());
    CHECK(d.set("view.color.rgb", "menu", "Werkzeuge/Farben").empty());
    CHECK(d.set("view.color.rgb", "tab", "-").empty());
    CHECK(d.set("view.color.rgb", "order", "25").empty());
    CHECK(!d.set("view.color.rgb", "order", "abc").empty());
    CHECK(!d.set("view.color.rgb", "unsinn", "x").empty());
    CHECK(!d.set("view.color.rgb", "title", "a\tb").empty());
    CHECK(!d.set("", "title", "x").empty());
    d.tabTitles["view"] = "Ansichten";
    d.tabOrder = {"register", "home"};
    d.menuOrder = {"Ansicht", "Datei"};
    d.windowState = "AAECAwQ=";

    // Hin und zurueck
    const std::string text = d.serialize();
    std::vector<std::string> err;
    const UiCustomizationData r = UiCustomizationData::parse(text, &err);
    CHECK(err.empty());
    CHECK(r.serialize() == text);
    CHECK(r.commands.at("view.color.rgb").title == std::string("Echtfarben"));
    CHECK(r.tabOrder.size() == 2 && r.menuOrder[0] == "Ansicht" && r.tabTitles.at("view") == "Ansichten");
    CHECK(r.windowState == "AAECAwQ=" && !r.empty());
    UiCustomizationData onlyWin;
    onlyWin.windowState = "xyz";
    CHECK(onlyWin.empty());                                  // Fensteranordnung allein ist keine Anpassung von Befehlen
    onlyWin.clear();
    CHECK(onlyWin.windowState.empty());

    // Namen von Arbeitsbereichen
    CHECK(UiCustomizationData::checkWorkspaceName("Registrierung").empty());
    CHECK(UiCustomizationData::checkWorkspaceName("Auswertung März").empty());
    CHECK(!UiCustomizationData::checkWorkspaceName("").empty());
    CHECK(!UiCustomizationData::checkWorkspaceName("   ").empty());
    CHECK(!UiCustomizationData::checkWorkspaceName("standard").empty());
    CHECK(!UiCustomizationData::checkWorkspaceName("a/b").empty());
    CHECK(!UiCustomizationData::checkWorkspaceName("a:b").empty());
    CHECK(!UiCustomizationData::checkWorkspaceName(".versteckt").empty());
    CHECK(!UiCustomizationData::checkWorkspaceName(std::string(41, 'x')).empty());

    // Wirkung auf die Platzierung
    UiPlacement p;
    p.title = "RGB"; p.menuPath = "Ansicht/Farbmodus/RGB"; p.ribbonTab = "view"; p.ribbonGroup = "Farbmodus"; p.shortcut = "Ctrl+R"; p.order = 10;
    UiCustomizationData::apply(p, d.commands.at("view.color.rgb"));
    CHECK(p.title == "Echtfarben" && p.menuPath == "Werkzeuge/Farben/Echtfarben");
    CHECK(p.ribbonTab.empty() && p.shortcut == "Ctrl+Shift+R" && p.order == 25);

    // Nur Umbenennen: Menuepfad folgt dem neuen Namen
    UiCustomizationData n;
    n.set("a", "title", "Neu");
    UiPlacement q;
    q.title = "Alt"; q.menuPath = "Datei/Alt"; q.ribbonTab = "home"; q.ribbonGroup = "Projekt";
    UiCustomizationData::apply(q, n.commands.at("a"));
    CHECK(q.menuPath == "Datei/Neu" && q.ribbonTab == "home" && q.ribbonGroup == "Projekt");

    // Ausblenden im Menue, geschuetzt: bleibt
    UiCustomizationData h;
    h.set("b", "menu", "-");
    UiPlacement s;
    s.title = "B"; s.menuPath = "Werkzeuge/B";
    UiPlacement s2 = s;
    UiCustomizationData::apply(s, h.commands.at("b"));
    CHECK(s.menuPath.empty());
    UiCustomizationData::apply(s2, h.commands.at("b"), true);
    CHECK(s2.menuPath == "Werkzeuge/B");

    // In den Ribbon holen, ohne Gruppe -> "Allgemein"
    UiCustomizationData t;
    t.set("c", "tab", "tools");
    UiPlacement u;
    u.title = "C";
    UiCustomizationData::apply(u, t.commands.at("c"));
    CHECK(u.ribbonTab == "tools" && u.ribbonGroup == "Allgemein");

    // Anpassung entfernen
    CHECK(d.set("view.color.rgb", "title", "default").empty());
    d.resetCommand("view.color.rgb");
    CHECK(d.commands.empty());
    CHECK(d.set("x", "shortcut", "default").empty() && d.commands.empty());     // leerer Eintrag wird nicht angelegt

    // Fehlerhafte Datei
    std::vector<std::string> e2;
    UiCustomizationData::parse("irgendwas\n", &e2);
    CHECK(e2.size() == 1);
    std::vector<std::string> e3;
    UiCustomizationData::parse("PointForge-UI 1\ncmd\tx\torder\tzwei\nkaputt\n", &e3);
    CHECK(e3.size() == 2);

    if (g_fail == 0)
        std::printf("test_uicustomization OK\n");
    return g_fail;
}
