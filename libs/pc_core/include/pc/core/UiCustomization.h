#pragma once
#include <pc_core_export.h>
#include <map>
#include <optional>
#include <string>
#include <vector>

// Anpassung der Oberflaeche (wie die CUI in AutoCAD), Qt-frei und mit Tests. Menue und Ribbon werden aus den Befehlen der
// CommandRegistry aufgebaut; hier steht, was der Benutzer daran geaendert hat. Die Standardwerte bleiben im Programm, die
// Datei (ui-layout.pfu im Benutzerordner) enthaelt nur die Abweichungen. Dadurch gilt eine Anpassung auch fuer spaeter
// hinzugekommene Befehle, und "zuruecksetzen" heisst einfach: Eintrag loeschen.
namespace pc::core {

// Wert "-" bei menu, tab oder shortcut heisst: nicht vorhanden (Befehl ausgeblendet bzw. ohne Kuerzel).
inline constexpr const char* kUiNone = "-";

struct UiCmdEdit {
    std::optional<std::string> title;       // Anzeigename in Menue und Ribbon (die ID bleibt)
    std::optional<std::string> shortcut;    // "Ctrl+Shift+K" oder "-"
    std::optional<std::string> menu;        // Menueordner ohne den Befehlsnamen: "Ansicht/Farbmodus", oder "-" (kein Menueeintrag)
    std::optional<std::string> tab;         // Ribbon-Reiter-ID ("view") oder "-" (nicht im Ribbon)
    std::optional<std::string> group;       // Ribbon-Gruppe
    std::optional<int> order;               // Reihenfolge (je Zehnerblock eine Gruppe)
    bool empty() const { return !title && !shortcut && !menu && !tab && !group && !order; }
};

// Platzierung eines Befehls (die Felder des CommandDescriptor, die die Oberflaeche braucht).
struct UiPlacement {
    std::string title, menuPath, ribbonTab, ribbonGroup, shortcut;
    int order = 100;
};

class PC_CORE_EXPORT UiCustomizationData {
public:
    std::map<std::string, UiCmdEdit> commands;               // je Befehls-ID
    std::map<std::string, std::string> tabTitles;            // Reiter-ID -> Anzeigename
    std::vector<std::string> tabOrder;                       // Reiter-IDs in gewuenschter Reihenfolge (Rest folgt)
    std::vector<std::string> menuOrder;                      // oberste Menues in gewuenschter Reihenfolge (Rest folgt)

    std::string windowState;                                 // Fensteranordnung (QMainWindow::saveState, Base64), leer = keine

    // Keine Anpassung von Befehlen, Reitern oder Menues (die Fensteranordnung zaehlt nicht mit).
    bool empty() const { return commands.empty() && tabTitles.empty() && tabOrder.empty() && menuOrder.empty(); }
    void clear();                                            // loescht alles, auch die Fensteranordnung
    void resetCommand(const std::string& id) { commands.erase(id); }

    // Setzt ein Feld eines Befehls: title, shortcut, menu, tab, group, order. value "default" (oder "standard") entfernt
    // die Anpassung des Felds. Liefert einen Fehlertext, leer = in Ordnung.
    std::string set(const std::string& id, const std::string& field, const std::string& value);

    // Datei: erste Zeile "PointForge-UI 1", danach je Zeile Felder getrennt durch Tabulator:
    //   cmd <id> <feld> <wert> | tabtitle <reiter> <name> | taborder <a,b,c> | menuorder <a,b,c> ; "#" = Kommentar
    std::string serialize() const;
    static UiCustomizationData parse(const std::string& text, std::vector<std::string>* errors = nullptr);

    // Wendet die Anpassung eines Befehls auf seine Platzierung an. protectedMenu: der Menueeintrag darf nicht ausgeblendet
    // werden (damit man sich nicht aussperrt).
    static void apply(UiPlacement& p, const UiCmdEdit& e, bool protectedMenu = false);
    // Ordner des Menuepfads ohne den Befehlsnamen am Ende ("Ansicht/Farbmodus/RGB" -> "Ansicht/Farbmodus").
    static std::string menuFolder(const std::string& menuPath, const std::string& title);
    static std::vector<std::string> splitList(const std::string& s);       // "a, b,c" -> {a,b,c}

    // Arbeitsbereiche (wie in AutoCAD): benannte Anpassungen. "Standard" ist fest eingebaut (keine Anpassung, keine Datei).
    // Liefert einen Fehlertext, leer = der Name ist erlaubt (nicht leer, hoechstens 40 Zeichen, keine Sonderzeichen \ / : * ? " < > |,
    // nicht "Standard").
    static std::string checkWorkspaceName(const std::string& name);
};

}  // namespace pc::core
