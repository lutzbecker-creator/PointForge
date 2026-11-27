#pragma once
#include <pc_core_export.h>
#include <QObject>
#include <QString>
#include <any>
#include <functional>
#include <memory>
#include <vector>

namespace pc::core {

// Gemeinsamer Verlauf fuer Rueckgaengig/Wiederherstellen. Jedes Teilsystem (Registrierung, Projektbaum, Teilansichten,
// Sichtbarkeit) meldet sich mit zwei Funktionen an: Zustand als Schnappschuss lesen und wieder einsetzen. Aenderungen
// werden in einem Scope eingefasst; der Scope merkt sich den Zustand davor und danach. Schnappschuesse sind klein, die
// Punktdaten selbst sind nie Teil davon. Ein Import oder Loeschen von Scans leert den Verlauf.
class PC_CORE_EXPORT UndoStack : public QObject {
    Q_OBJECT
public:
    explicit UndoStack(QObject* parent = nullptr) : QObject(parent) {}

    // T braucht operator==; unveraenderte Zustaende (nichts geaendert) werden nicht aufgezeichnet.
    template <class T>
    void registerState(const QString& name, std::function<T()> get, std::function<void(const T&)> set)
    {
        registerSubsystem(name, [get] { return std::any(get()); },
                          [set](const std::any& a) { set(std::any_cast<const T&>(a)); },
                          [](const std::any& a, const std::any& b) { return std::any_cast<const T&>(a) == std::any_cast<const T&>(b); });
    }
    void registerSubsystem(const QString& name, std::function<std::any()> capture, std::function<void(const std::any&)> restore,
                           std::function<bool(const std::any&, const std::any&)> same = {});

    // Fasst eine Aenderung ein. Verschachtelte Scopes zaehlen als eine Aenderung (nur der aeusserste schreibt).
    // key: gleiche Schluessel kurz hintereinander (z. B. Ziehen eines Quaders, Tippen in ein Feld) werden zu einem Schritt.
    class PC_CORE_EXPORT Scope {
    public:
        Scope(UndoStack* stack, const QString& subsystem, const QString& text, const QString& key = {});
        ~Scope();
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
    private:
        UndoStack* m_stack = nullptr;       // nullptr = nichts aufzeichnen
        QString m_subsystem, m_text, m_key;
        std::any m_before;
        bool m_merge = false;
    };

    // Fasst viele Aenderungen eines Teilsystems zu EINEM Schritt zusammen (z. B. ein Skript, das viele Scans aendert):
    // zwischen beginBlock und endBlock schreiben alle Aenderungen nichts einzeln auf, endBlock legt einen Schritt an.
    // Aenderungen anderer Teilsysteme werden in dieser Zeit nicht aufgezeichnet. false: es laeuft schon ein Block
    // oder das Teilsystem ist unbekannt. endBlock ohne Block tut nichts.
    bool beginBlock(const QString& subsystem, const QString& text);
    void endBlock();
    bool blockActive() const { return m_block != nullptr; }

    bool canUndo() const { return m_pos > 0; }
    bool canRedo() const { return m_pos < m_entries.size(); }
    QString undoText() const { return canUndo() ? m_entries[m_pos - 1].text : QString(); }
    QString redoText() const { return canRedo() ? m_entries[m_pos].text : QString(); }
    bool undo();
    bool redo();
    void clear();
    bool busy() const { return m_depth > 0 || m_restoring; }

signals:
    void changed();     // Verlauf geaendert (Befehle ein-/ausschalten)

private:
    struct Subsystem {
        QString name;
        std::function<std::any()> capture;
        std::function<void(const std::any&)> restore;
        std::function<bool(const std::any&, const std::any&)> same;
    };
    struct Entry {
        QString subsystem, text, key;
        std::any before, after;
        qint64 timeMs = 0;
    };
    const Subsystem* find(const QString& name) const;
    bool canMerge(const QString& subsystem, const QString& key) const;
    void commit(const QString& subsystem, const QString& text, const QString& key, std::any before, std::any after, bool merge);

    std::vector<Subsystem> m_subsystems;
    std::vector<Entry> m_entries;
    std::unique_ptr<Scope> m_block;
    size_t m_pos = 0;                 // Eintraege [0, m_pos) sind ausgefuehrt
    int m_depth = 0;
    bool m_restoring = false;
    static constexpr size_t kLimit = 200;
};

}  // namespace pc::core
