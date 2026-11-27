#pragma once
#include <pc/core/CommandRegistry.h>

// Befehle zum Bearbeiten von Punkten (Reiter Punkte): gewaehlte Punkte in den Papierkorb legen, Klasse zuweisen,
// Papierkorb wiederherstellen oder leeren. Die Auswahl (Fenster/Quader) kommt aus ApplicationContext::pointSelection().
void registerPointEditCommands(pc::core::CommandRegistry& reg);

#include <QString>
#include <QStringList>
namespace pf_pointedit {
// "Klassifizierung loeschen" bei Scans mit Papierkorb-Punkten: Klassen auf 0, Markierungen bleiben. handled = true, wenn so
// verfahren wurde (die Zusatzdatei bleibt dann). Rueckgabe: Fehlertext.
QString clearClassesKeepingTrash(pc::core::ApplicationContext& ctx, const QStringList& ids, bool& handled);
}
