# Oberfläche anpassen

Menü, Ribbon und Tastenkürzel lassen sich anpassen, ähnlich wie die CUI in AutoCAD. Die Anpassung wird in der Datei `ui-layout.pfu` im Benutzerordner (`%APPDATA%/PointForge`) gespeichert. Sie enthält nur die **Abweichungen vom Standard**. Neue Befehle, die spätere Versionen mitbringen, erscheinen deshalb trotzdem an ihrem Standardplatz.

Im Moment geht das über die [Befehlszeile](topic:befehlszeile) (Strg+K); ein Bearbeitungsfenster zum Ziehen und Ablegen folgt. Menü und Ribbon bauen sich nach jedem Befehl sofort neu auf; die Anordnung der Fenster bleibt.

## Arbeitsbereiche

Wie in AutoCAD kannst du mehrere Oberflächen unter einem Namen speichern und wechseln. Ein **Arbeitsbereich** enthält die Anpassung von Menü, Ribbon und Kürzeln und, wenn du ihn speicherst, auch die Anordnung der Fenster (Projektbrowser, Befehlszeile).

- **Auswählen:** Unten rechts in der Statusleiste steht das Feld „Arbeitsbereich“. Ein Klick wechselt sofort. Alternativ `ui.workspace <Name>` in der Befehlszeile; ohne Namen zeigt der Befehl die Liste (Stern = aktiv).
- **Standard:** Der Arbeitsbereich „Standard“ ist fest eingebaut. Er enthält keine Anpassung und lässt sich weder ändern noch löschen.
- **Ändern:** Alle `ui.*`-Befehle ändern den aktiven Arbeitsbereich und speichern ihn sofort. Änderst du am Standard etwas, legt PointForge automatisch einen neuen Arbeitsbereich „Eigenes Layout“ an (bei Bedarf „Eigenes Layout 2“ usw.) und macht ihn aktiv. Der Standard bleibt unverändert.
- **Speichern unter:** Menü Werkzeuge > Arbeitsbereich speichern unter … oder der Knopf „…“ neben dem Feld in der Statusleiste, in der Befehlszeile `ui.workspace.save <Name> [overwrite=ja]`. Dabei wird auch die aktuelle Fensteranordnung gespeichert; der neue Arbeitsbereich ist danach aktiv. So gibst du „Eigenes Layout“ einen richtigen Namen.
- **Fensteranordnung übernehmen:** Hast du die Fenster neu angeordnet, speichert der Knopf „…“ > „Fensteranordnung in diesen Arbeitsbereich übernehmen“ sie im aktiven Arbeitsbereich.
- **Löschen:** Menü Werkzeuge > Arbeitsbereich löschen … oder `ui.workspace.delete <Name>`. Ist er aktiv, wird danach der Standard aktiv.
- **Wechseln und Fenster:** Beim Wechseln wird die gespeicherte Fensteranordnung des Arbeitsbereichs hergestellt. Beim Programmstart gilt weiter die zuletzt benutzte Anordnung und der zuletzt benutzte Arbeitsbereich.
- **Namen:** höchstens 40 Zeichen, ohne \ / : * ? " < > |, nicht „Standard“.
- **Dateien:** `%APPDATA%/PointForge/workspaces/<Name>.pfu`. Eine frühere Einzeldatei `ui-layout.pfu` wird beim ersten Start als Arbeitsbereich „Mein Layout“ übernommen (die alte Datei heißt danach `ui-layout.pfu.alt`).

## Befehle finden

- `ui.list` zeigt die Reiter-IDs. `ui.list <Teil>` listet Befehle, deren ID oder Name den Teil enthält, mit Menüort, Reiter/Gruppe, Kürzel und Reihenfolge. Ein Stern markiert angepasste Befehle.
- Die [Befehlsübersicht](topic:befehle) zeigt dieselben Angaben in der Hilfe.

## Einen Befehl ändern

`ui.set <Befehl> <Feld> <Wert>` mit diesen Feldern:

| Feld | Bedeutung | Beispiel |
| --- | --- | --- |
| `title` | Anzeigename in Menü und Ribbon | `ui.set view.color.rgb title Echtfarben` |
| `shortcut` | Tastenkürzel (`-` = keines) | `ui.set view.color.rgb shortcut Ctrl+Shift+R` |
| `menu` | Menüordner ohne den Befehlsnamen (`-` = kein Menüeintrag) | `ui.set view.color.rgb menu Werkzeuge/Farben` |
| `tab` | Ribbon-Reiter (`-` = nicht im Ribbon) | `ui.set view.color.rgb tab register` |
| `group` | Ribbon-Gruppe | `ui.set view.color.rgb group Farben` |
| `order` | Reihenfolge; je Zehnerblock (10, 20 …) eine Gruppe, zwischen Blöcken steht im Menü eine Trennlinie | `ui.set view.color.rgb order 15` |

Der Wert `default` entfernt die Anpassung dieses Felds. Ein Kürzel, das schon ein anderer Befehl hat, wird abgelehnt. Wer einen Befehl in den Ribbon holt, ohne eine Gruppe zu nennen, findet ihn in der Gruppe „Allgemein“.

## Ausblenden und zurückholen

- `ui.hide <Befehl> [menu|ribbon|all]` blendet einen Befehl aus (Standard: Menü und Ribbon).
- `ui.show <Befehl>` holt ihn an seinen Standardplatz zurück.
- Der Befehl bleibt in der Befehlszeile immer benutzbar.
- Zwei Menüeinträge lassen sich nicht ausblenden, damit man sich nicht aussperrt: „Hilfe anzeigen“ und „Oberfläche zurücksetzen“.

## Reiter und Menüs

- `ui.tabtitle <Reiter> <Name>` benennt einen Ribbon-Reiter um (`default` = Standardname).
- `ui.taborder register,home,view` legt die Reihenfolge der Reiter fest (`default` = Standard); nicht genannte Reiter folgen.
- `ui.menuorder Datei,Ansicht,Registrieren` legt die Reihenfolge der obersten Menüs fest; nicht genannte folgen.
- Ein neuer Menüordner entsteht einfach, indem man ihn bei `menu` nennt, ebenso ein neuer Reiter bei `tab`.

## Zurücksetzen, sichern, weitergeben

- Menü Werkzeuge > Oberfläche zurücksetzen (nach Rückfrage) oder `ui.reset` setzt den aktiven Arbeitsbereich zurück; `ui.reset <Befehl>` nur einen Befehl. Der Arbeitsbereich bleibt erhalten.
- `ui.export <Datei.pfu>` sichert den aktiven Arbeitsbereich in eine beliebige Datei (zum Weitergeben), `ui.import <Datei.pfu>` ersetzt damit die Anpassung des aktiven Arbeitsbereichs. Eine fehlerhafte Datei ändert nichts. Um einen Arbeitsbereich eines Kollegen dauerhaft zu übernehmen, kopierst du dessen `.pfu`-Datei in den Ordner `workspaces`.
- Die Datei ist ein Textfile (Felder durch Tabulator getrennt) und lässt sich auch von Hand ansehen.

## Grenzen

- Es gibt noch kein Fenster zum Ziehen und Ablegen. Eigene Symbolleisten und Symbole folgen später.
- Arbeitsbereiche lassen sich noch nicht umbenennen: speichere unter neuem Namen und lösche den alten.
- Die Auswahlleiste über dem Ribbon selbst bleibt fest, ihre Funktionen sind aber Befehle (`select.pick`, `select.window`, `select.target`, `select.clear`) und lassen sich wie alle anderen in Menü und Ribbon legen oder mit Kürzel belegen. Mit `view.selectionbar` blendest du die Leiste aus.
- „Beenden“ (`app.quit`, Strg+Q) und „Projektbrowser“ (`view.projectbrowser`) sind jetzt ebenfalls Befehle. Der Eintrag Projektbrowser zeigt keinen Haken mehr.


## Seitenleisten für Andockfenster

Am linken und rechten Fensterrand liegt je eine schmale Leiste. Zieht man ein Fenster an der Titelleiste auf die Leiste (sie wird beim Darüberfahren blau) und lässt es dort los, bekommt es einen **Eintrag** (Symbol) in der Leiste und wird angedockt. Mit anderen sichtbaren Fenstern derselben Seite wird es als Reiter gestapelt, die Ansicht wird nicht geteilt. Die Einträge einer Leiste **schalten um** (wie Reiter): ein Klick auf ein Symbol zeigt dessen Fenster und blendet die anderen Einträge dieser Seite aus; das Fenster bleibt sichtbar, bis man einen anderen Eintrag wählt oder es schließt. Der Eintrag bleibt, bis man das Fenster wieder aus dem Rand herauszieht.

Legt man ein Fenster auf einem Fenster ab, das schon in der Leiste steht, gehört es zu **dessen Eintrag**: die Leiste zeigt weiter nur ein Symbol, und beim Einblenden stehen die Fenster übereinander (zum Beispiel ein waagerechter und ein senkrechter Schnitt). Ob oben oder unten, entscheidet die Hälfte des Fensters, auf der man ablegt. Die Zuordnung wird gemerkt. Die Symbole zeigen vorerst die Anfangsbuchstaben des Fensternamens.

Die **Reihenfolge der Einträge** ändert man durch Ziehen: Symbol mit der linken Maustaste anfassen und nach oben oder unten ziehen; eine gelbe Marke zeigt, wo es eingefügt wird. Beim Loslassen steht es dort (ein einfacher Klick schaltet weiterhin um). Die Reihenfolge wird gemerkt und gehört zum Arbeitsbereich.

## Mehrere Projektfenster

Der **Projektbrowser** mit dem ganzen Baum ist immer vorhanden. Unter Optionen > Oberfläche > Projektfenster lassen sich weitere Projektfenster anlegen: je Zeile ein **Name** und die **Basisknoten** (Wurzeln, Ordner oder Sammelpunkte wie Ausschnitte, Registrierung, Schnitte). Ein Klick auf das Feld der Basisknoten öffnet eine Liste mit Haken: es sind **mehrere Knoten** wählbar, ohne Haken zeigt das Fenster alles. Ein solches Fenster zeigt nur die Teilbäume ab diesen Knoten, zum Beispiel einen Ordner mit den Scans einer Halle zusammen mit den Ausschnitten. Die Fenster entstehen beim Übernehmen, stehen als eigene Fenster unter dem Projektbrowser und lassen sich wie alle Andockfenster verschieben oder schweben lassen. Die Auswahl in jedem Projektfenster zeigt das Fenster Eigenschaften an.


## Fenster per Rechtsklick wählen

Ein Rechtsklick auf das Ribbon, eine Seitenleiste oder die Titelleiste eines Fensters öffnet eine Liste aller Fenster mit Haken zum Ein- und Ausblenden, die Arbeitsbereiche zum Wechseln und den Eintrag „Oberfläche anpassen …“.

## Oberfläche anpassen (Dialog)

Werkzeuge > **Oberfläche anpassen …** (Befehl `cui`, auch im Menü „…“ neben dem Arbeitsbereich unten rechts) öffnet den Dialog, ähnlich der CUI in AutoCAD. Oben steht der **Arbeitsbereich**: wechseln, *Speichern unter …*, *Fensteranordnung übernehmen* und *Löschen …*. Die Registerkarten:

- **Fenster:** alle Andockfenster mit **Sichtbar**, **Position** (Links, Rechts, Oben, Unten, Schwebend) und **In Leiste** (Nein, Linke Leiste, Rechte Leiste). Änderungen wirken sofort.
- **Ribbon, Menü und Kürzel:** alle Befehle mit Name, Ribbon-Reiter, Gruppe, Menüordner und Kürzel zum Bearbeiten (Wert `-` = nicht vorhanden), mit Filter und „Gewählten Befehl zurücksetzen“.

Die Auswahl des Arbeitsbereichs steht auch unten rechts in der Statusleiste als Klappliste. Ein Arbeitsbereich enthält Menü, Ribbon, Kürzel, die Fensteranordnung und die Einträge der Seitenleisten. Änderungen am Standard legen automatisch den Arbeitsbereich „Eigenes Layout“ an.
