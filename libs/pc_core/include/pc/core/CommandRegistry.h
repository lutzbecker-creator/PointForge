#pragma once
#include <pc_core_export.h>
#include <pc/core/UiCustomization.h>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <functional>
#include <vector>

namespace pc::core {

class ApplicationContext;

// Parameter eines Befehls fuer die Befehlszeile ("Befehl wert1 wert2" oder "Befehl name=wert").
struct CommandParam {
    enum class Type { Text, Number, Int, Bool };
    QString name;                     // klein, ohne Leerzeichen, z. B. "scan"
    Type    type = Type::Text;
    QString description;
    bool    required = false;
};

// Wie weit ein Aufrufer gehen darf. Jeder Befehl nennt seine Stufe; ein Aufrufer (z. B. die KI) hat eine hoechste Stufe.
//   Funktionen: Programmfunktionen ausfuehren (Ansicht, Auswahl, Registrierung, Projekt ...)
//   Daten:      Standpunkte, Scan- und Projektdaten lesen (ohne einzelne Punkte)
//   Punkte:     einzelne Punkte lesen oder aendern
//   Skripte:    eigenen Code ausfuehren (Python); schliesst alles andere ein
enum class AccessLevel { Functions = 0, Data = 1, Points = 2, Scripts = 3 };

enum class CommandSource { User, Macro, Script, Ai };

struct CommandCaller {
    CommandSource source = CommandSource::User;
    AccessLevel   maxAccess = AccessLevel::Scripts;
};

using CommandArgs = QMap<QString, QVariant>;     // Schluessel = Parametername (klein), Wert nach Typ umgewandelt

struct CommandResult {
    bool    ok = false;
    QString message;                  // Fehlertext, sonst leer
};

struct CommandDescriptor {
    QString id;                       // "view.color.station"
    QString title;
    QString tooltip;
    QString iconResource;
    QString ribbonTab;                // "view"
    QString ribbonGroup;              // "Farbmodus"
    QString menuPath;                 // "Ansicht/Farbmodus/Scannerstandpunkt"
    QString shortcut;                 // "Ctrl+S"
    int     order = 100;              // Sortierung in Menue und Ribbon; je Zehnerblock eine Gruppe
    bool    quickAccessAllowed = true;
    bool    aiCallable = false;       // darf die KI diesen Befehl aufrufen?
    AccessLevel access = AccessLevel::Functions;   // Stufe, ab der der Befehl erlaubt ist (siehe CommandCaller)
    bool    rawRest = false;          // Befehlszeile: alles nach dem Befehlswort ist ein einziger Text (erster Parameter), z. B. Python-Code
    std::function<bool(const ApplicationContext&)> isEnabled;   // leer = immer aktiv
    std::function<bool(const ApplicationContext&)> isChecked;   // gesetzt = Schalter: Menue und Ribbon zeigen einen Haken, wenn er aktiv ist
    std::function<void(ApplicationContext&)>       execute;

    // Befehlszeile: Kurznamen, Parameter und die Ausfuehrung mit Parametern. executeArgs gibt einen Fehlertext zurueck
    // (leer = in Ordnung). Ohne Parameter in der Zeile wird, falls vorhanden, execute (mit Dialogen) ausgefuehrt.
    QStringList aliases;
    std::vector<CommandParam> params;
    std::function<QString(ApplicationContext&, const CommandArgs&)> executeArgs;
};

// Zentrale Befehlsliste. Schnellzugriff, Menueleiste und Ribbon lesen nur von hier.
class PC_CORE_EXPORT CommandRegistry {
public:
    bool registerCommand(CommandDescriptor cmd);              // false, wenn id schon existiert
    const CommandDescriptor* find(const QString& id) const;
    bool execute(const QString& id, ApplicationContext& ctx) const;
    // Alle Befehle so, wie Menue, Ribbon und Hilfe sie zeigen: mit der Anpassung des Benutzers (Titel, Menueort, Reiter,
    // Gruppe, Kuerzel, Reihenfolge). find() liefert dagegen immer die Standardwerte.
    QList<CommandDescriptor> all() const;

    // ---- Anpassung der Oberflaeche (siehe UiCustomization.h)
    const UiCustomizationData& ui() const { return m_ui; }
    UiCustomizationData& ui() { return m_ui; }
    static QString uiFilePath();                           // <AppData>/PointForge/ui-layout.pfu
    bool loadUi(const QString& path = {}, QString* error = nullptr);     // fehlt die Datei: leere Anpassung, true
    // alwaysWrite false: eine leere Anpassung entfernt die Datei; true: schreibt immer (Arbeitsbereiche, Export)
    bool saveUi(const QString& path = {}, QString* error = nullptr, bool alwaysWrite = false) const;

    // ---- Arbeitsbereiche: benannte Anpassungen als Dateien <AppData>/PointForge/workspaces/<Name>.pfu. "Standard" ist
    // fest eingebaut (leere Anpassung, ohne Datei). Welcher aktiv ist, merkt sich das Hauptfenster.
    static QString standardWorkspace() { return QStringLiteral("Standard"); }
    static QString workspaceDir();
    static QString workspaceFile(const QString& name);
    QStringList workspaceNames() const;                        // gespeicherte Arbeitsbereiche, sortiert (ohne Standard)
    bool loadWorkspace(const QString& name, QString* error = nullptr);       // "Standard": leere Anpassung
    bool saveWorkspace(const QString& name, QString* error = nullptr) const; // schreibt die aktuelle Anpassung samt Fensteranordnung
    bool deleteWorkspace(const QString& name, QString* error = nullptr) const;
    // Frueher gab es eine einzige Datei ui-layout.pfu: sie wird einmalig als Arbeitsbereich "Mein Layout" uebernommen
    // (die alte Datei bekommt die Endung .alt). Liefert den Namen oder leer.
    QString migrateOldUi() const;
    bool uiProtected(const QString& id) const;             // Befehle, die im Menue bleiben muessen (Hilfe, Anpassung zuruecksetzen)

    // ---- Befehlszeile
    // Fuehrt eine Zeile aus: Befehl (ID, Kurzname, eindeutiges letztes Wort oder eindeutiger Anfang), danach Parameter
    // als Werte in der Reihenfolge der Parameter oder als name=wert; Anfuehrungszeichen fuer Leerzeichen.
    // caller: wer ruft auf? Ohne Angabe gilt der Aufrufer der aeusseren Ausfuehrung (Makros und Skripte erben ihn),
    // sonst der Benutzer. Die KI ruft mit core::ApplicationContext::aiCaller() auf.
    CommandResult run(const QString& line, ApplicationContext& ctx, const CommandCaller* caller = nullptr);
    CommandCaller currentCaller() const { return m_caller; }
    static QString accessTitle(AccessLevel a);
    // Sucht einen Befehl zu einem getippten Wort. nullptr: unbekannt oder mehrdeutig (dann error gefuellt).
    const CommandDescriptor* resolve(const QString& word, QString* error = nullptr) const;
    static QStringList tokenize(const QString& line, QString* error = nullptr);
    static QString quote(const QString& value);        // fuer Werte mit Leerzeichen
    static QString usage(const CommandDescriptor& c);  // "register.transform scan model tx ..."
    QStringList completions() const;                   // alle IDs und Kurznamen (klein), sortiert
    // Hilfetext: ohne word alle Befehle, sonst Einzelheiten. catalog() ist die Liste der KI-tauglichen Befehle mit
    // Parametern (als Grundlage fuer eine Steuerung durch die KI).
    QString help(const QString& word = {}) const;
    QString catalog(AccessLevel maxAccess = AccessLevel::Scripts) const;

    // ---- Makros: aufgezeichnet werden Zeilen der Befehlszeile (und Eingaben, die Dialoge als Zeile melden)
    bool startRecording(const QString& name);
    QStringList stopRecording();                        // beendet die Aufzeichnung, liefert die Zeilen
    bool isRecording() const { return m_recording; }
    QString recordingName() const { return m_recName; }
    void record(const QString& line);
    // Waehrend ein Skript laeuft, werden dessen Befehle nicht mitgeschrieben (aufgezeichnet wird der Skriptaufruf selbst).
    void enterScript() { ++m_scriptDepth; }
    void leaveScript() { if (m_scriptDepth > 0) --m_scriptDepth; }                   // haengt die Zeile an, wenn aufgezeichnet wird
    CommandResult runMacro(const QStringList& lines, ApplicationContext& ctx, const CommandCaller* caller = nullptr);
    static QString userDataDir();                       // <AppData>/PointForge (Makros, Skripte)
    static QString macroDir();                          // <AppData>/PointForge/macros
    static QString macroPath(const QString& nameOrPath);   // Name -> macroDir/name.pfm, sonst der Pfad selbst
    static QStringList macroNames();
    static bool writeMacro(const QString& path, const QString& name, const QStringList& lines, QString* error = nullptr);
    static QStringList readMacro(const QString& path, QString* error = nullptr);

private:
    CommandResult runLine(const QString& line, ApplicationContext& ctx);
    QMap<QString, CommandDescriptor> m_commands;
    UiCustomizationData m_ui;
    bool m_recording = false;
    bool m_playing = false;
    int  m_macroDepth = 0;
    int  m_scriptDepth = 0;
    CommandCaller m_caller;
    QString m_recName;
    QStringList m_recorded;
};

}  // namespace pc::core
