// Inhaltsverzeichnis und Suche der Hilfe (Qt-frei) und Pruefung der mitgelieferten Hilfetexte.
#include <pc/core/HelpIndex.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace pc::core;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

static std::string readFile(const std::filesystem::path& p)
{
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

int main()
{
    // Umlaute und Gross-/Kleinschreibung
    CHECK(HelpIndex::fold("Schärfen ÜBER Straße") == "scharfen uber strasse");
    CHECK(HelpIndex::parseTitle("\n# Ein Titel\ntext", "x") == "Ein Titel");
    CHECK(HelpIndex::parseTitle("kein Titel", "x") == "x");

    HelpIndex h;
    h.addTopic("start", "# Willkommen\n\nPointForge zeigt Punktwolken. Siehe [Import](topic:import) und [Ziele](topic:ziele).");
    h.addTopic("import", "# Punktwolke importieren\n\nDatei > Punktwolke importieren liest E57, PLY und ASCII-Dateien ein.");
    h.addTopic("ziele", "# Zielmarken\n\nZielmarken (Schachbrettmuster) werden im 360°-Bild gefunden. Das Kamerabild kann geschärft werden.");
    h.addTopic("lose", "# Lose\n\nNicht in der Gliederung enthaltenes Thema mit genug Text.");
    h.setToc("# Kommentar\nstart\n  import\n  ziele\n");
    CHECK(h.children("").size() == 2);                     // start und das lose Thema
    CHECK(h.children("start").size() == 2 && h.children("start")[0] == "import" && h.children("start")[1] == "ziele");
    CHECK(h.find("ziele") && h.find("ziele")->parent == "start");
    CHECK(h.validate().empty());

    auto r = h.search("scharfen");                         // findet "geschärft"? nein: "geschärft" enthaelt "scharft", nicht "scharfen"
    CHECK(r.empty());
    r = h.search("Kamerabild geschärft");
    CHECK(r.size() == 1 && r[0].id == "ziele");
    CHECK(r[0].snippet.find("Kamerabild") != std::string::npos);
    r = h.search("punktwolke");                            // Titel zaehlt mehr als Text
    CHECK(r.size() >= 2 && r[0].id == "import");
    r = h.search("e57 ply");
    CHECK(r.size() == 1 && r[0].id == "import");
    CHECK(h.search("gibtesnicht").empty());
    CHECK(h.search("   ").empty());
    r = h.search("360°-Bild");
    CHECK(!r.empty() && r[0].id == "ziele");

    // Pruefung erkennt Fehler
    HelpIndex bad;
    bad.addTopic("a", "# A\n\nVerweis auf [nix](topic:fehlt) mit genug Text hier drin.");
    bad.setToc("a\nb\n");
    CHECK(bad.validate().size() == 2);

    // Mitgelieferte Hilfe: alle Themen, Gliederung und Verweise stimmen
#ifdef PF_HELP_DIR
    {
        namespace fs = std::filesystem;
        const fs::path dir = fs::path(PF_HELP_DIR) / "de";
        HelpIndex real;
        int n = 0;
        for (const auto& e : fs::directory_iterator(dir)) {
            if (e.path().extension() != ".md")
                continue;
            real.addTopic(e.path().stem().string(), readFile(e.path()));
            ++n;
        }
        real.addTopic("befehle", "# Befehlsübersicht\n\nDieses Thema wird zur Laufzeit aus der Befehlsliste erzeugt.");
        real.setToc(readFile(dir / "toc.txt"));
        std::printf("Hilfe: %d Themen\n", n);
        CHECK(n >= 10);
        for (const auto& s : real.validate())
            std::printf("  Hilfe-Fehler: %s\n", s.c_str());
        CHECK(real.validate().empty());
        CHECK(!real.search("schärfen").empty());
        CHECK(!real.search("zielmarken").empty());
    }
#endif
    if (g_fail == 0)
        std::printf("test_helpindex OK\n");
    return g_fail;
}
