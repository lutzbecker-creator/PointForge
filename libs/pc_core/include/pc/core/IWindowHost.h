#pragma once
#include <pc/core/ProgressSink.h>
#include <QString>
#include <QtGlobal>
#include <functional>
#include <memory>

class QWidget;

namespace pc::core {

// Wird vom Hauptfenster (pc_gui) implementiert. Plugins nutzen nur diese Schnittstelle.
// Ein Fortschrittsdialog, der ueber mehrere Arbeitsschritte (z. B. Dateien) offen bleibt.
// Zwei Balken: der aktuelle Schritt und die Gesamtfolge. Der Dialog schliesst, wenn das Objekt zerstoert wird.
class IProgressSession {
public:
    virtual ~IProgressSession() = default;
    // Beginnt Schritt index (0-basiert) von itemCount; label steht ueber dem oberen Balken.
    virtual void beginItem(int index, const QString& label) = 0;
    // Aendert den Text des aktuellen Schritts (z. B. "Uebernehme Daten ..."), ohne den Balken zu bewegen.
    virtual void setItemStatus(const QString& text) = 0;
    // Fuehrt job im Hintergrundthread aus (der Dialog bleibt bedienbar, Abbrechen funktioniert).
    // false = der Benutzer hat abgebrochen. Die Prozentangaben des Jobs gelten fuer den aktuellen Schritt.
    virtual bool run(const std::function<void(ProgressSink&)>& job) = 0;
    virtual bool isCancelled() const = 0;
};

class IWindowHost {
public:
    virtual ~IWindowHost() = default;
    virtual void setCentralWidget(QWidget* w) = 0;          // Besitz geht an das Fenster
    // Packt content in ein andockbares Fenster (QDockWidget, Besitz geht an das Dock) und gibt das Dock zurueck; nullptr =
    // nicht moeglich (dann bleibt content ein eigenes Fenster). objectName speichert die Anordnung mit dem Fensterzustand.
    // floating: zuerst als freies Fenster zeigen, sonst am rechten Rand.
    virtual QWidget* createDock(const QString& objectName, const QString& title, QWidget* content, bool floating)
    {
        Q_UNUSED(objectName); Q_UNUSED(title); Q_UNUSED(content); Q_UNUSED(floating);
        return nullptr;
    }
    virtual QWidget* dialogParent() = 0;                    // Elternfenster fuer Dialoge
    virtual void showStatusMessage(const QString& text) = 0;
    // Haengt ein Bedienelement rechts in die Statusleiste (Besitz geht an das Fenster).
    virtual void addStatusWidget(QWidget* w) = 0;

    // Fenstertitel "PointForge - <name>"; leerer Name = nur "PointForge".
    virtual void setProjectTitle(const QString& name) = 0;

    // Fuehrt job in einem Hintergrundthread aus und zeigt einen Fortschrittsdialog mit Abbrechen.
    // Kehrt erst nach dem Ende von job zurueck. false = der Benutzer hat abgebrochen.
    // job muss ProgressSink::isCancelled() regelmaessig pruefen und Ausnahmen selbst abfangen.
    virtual bool runWithProgress(const QString& title,
                                 const std::function<void(ProgressSink&)>& job) = 0;

    // Oeffnet einen Fortschrittsdialog mit zwei Balken fuer itemCount Arbeitsschritte.
    virtual std::unique_ptr<IProgressSession> beginProgress(const QString& title, int itemCount) = 0;

    // Registrierung: Auswahlfenster fuer die Transformation eines Scans (scanId = Datensatz) oder einer Registriergruppe
    // bzw. die Gruppenverwaltung oeffnen. Plugins duerfen pc_gui nicht kennen, daher hier ueber die Schnittstelle.
    virtual void openTransformDialog(const QString& id, bool isGroup) { Q_UNUSED(id); Q_UNUSED(isGroup); }
    virtual void openRegistrationGroups() {}
    // Zielvorlagen: Bild einlesen und Angaben eintragen (id leer = neue Vorlage, sonst die Vorlage bearbeiten).
    virtual void openTargetTemplateDialog(const QString& id) { Q_UNUSED(id); }

    // Wird beim Schliessen des Fensters gefragt. Gibt die Funktion false zurueck, bleibt das Fenster offen.
    virtual void setCloseGuard(std::function<bool()> guard) = 0;
};

}  // namespace pc::core
