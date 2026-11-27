# Python-Skripte

Das Plugin „python“ ist optional. Es wird nur gebaut, wenn bei der Einrichtung eine Python-Umgebung (ab 3.9) gefunden wurde. Fehlt Python, fehlt nur diese Funktion. Den Python-Ordner stellst du unter Optionen > Python ein. Der Interpreter startet erst beim ersten Aufruf.

## Befehle

- `py <Code>`: eine Zeile oder ein Ausdruck, zum Beispiel `py 2+3` oder `py pf.run('select all')`. Variablen bleiben zwischen Aufrufen erhalten.
- `py.run <Name oder Pfad>`: Skriptdatei ausführen. Ein Name ohne Pfad wird im Ordner `%APPDATA%/PointForge/scripts` gesucht (`.py` wird ergänzt). Ohne Parameter öffnet sich ein Dateidialog (Werkzeuge > Python).
- `py.list`: listet die Skripte.
- `print(...)` und Fehlermeldungen erscheinen im Protokoll der [Befehlszeile](topic:befehlszeile).

## Modul pf

| Aufruf | Wirkung |
| --- | --- |
| `pf.run("befehl parameter")` | führt eine Zeile aus, wirft `pf.CommandError` bei Fehlern |
| `pf.try_run(zeile)` | wie `run`, liefert aber `(ok, meldung)` |
| `pf.run_many(zeilen)` | mehrere Zeilen nacheinander |
| `pf.scans()` / `pf.stations()` | Scans und Standpunkte als Listen |
| `pf.points(scan, color, intensity, registered)` | Punkte als NumPy-Array (N×3) |
| `pf.targets()` | Ziele (Zielmarken) als Liste von Dicts: `id`, `number`, `station`, `scan`, `template`, `local` (x, y, z im Scan), `world` (x, y, z mit Registrierung), `score`, `by_points`, `by_camera`, `manual`, `visible`, `deviation`, `range` |
| `pf.matrix(scan)` | wirksame 4×4-Matrix der Registrierung |
| `pf.undo_group(text)` | `with`-Block: alle Änderungen darin sind ein Rückgängig-Schritt |
| `pf.catalog()`, `pf.log(...)` | Befehlskatalog, Zeile ins Protokoll |

NumPy wird nur für `points` und `matrix` gebraucht (`pip install numpy`). Octree-Scans liest `points` für die Dauer des Skripts komplett ein; dafür ist Arbeitsspeicher nötig. Jeder Befehl eines Skripts ist wie sonst einzeln rückgängig zu machen. Mit `with pf.undo_group("Text"):` fasst ein Skript viele Änderungen der Registrierung zu **einem** Schritt zusammen (ein Strg+Z macht alles rückgängig). Innerhalb des Blocks werden nur Änderungen der Registrierung aufgezeichnet, Änderungen anderer Bereiche (zum Beispiel Sichtbarkeit) nicht.

## Beispielskript: Zufallsstörung

Die Datei `samples/scripts/zufallsstoerung.py` stört alle Scans zufällig, zum Beispiel um den Best-Fit zu testen. Kopiere sie nach `%APPDATA%/PointForge/scripts` und rufe `py.run zufallsstoerung` auf. Ein Fenster fragt die größte Verschiebung (Standard 10 cm) und die größte Drehung (Standard 5 Grad) ab und zeigt die Scanliste: gestört werden nur die markierten Scans (Standard alle, mehrere mit Strg oder Umschalt), jeder einzeln und unabhängig von den anderen. Jeder markierte Scan bekommt eine zufällige Richtung und einen Betrag zwischen 0 und dem Höchstwert. Die Drehung erfolgt um den Schwerpunkt des jeweiligen Scans (abschaltbar), die Verschiebung gilt für diesen Schwerpunkt. Die ganze Störung lässt sich mit **einem** Strg+Z rückgängig machen. Standardmäßig wird die Störung **zusätzlich zur jetzigen Lage** angebracht (Haken „Zur jetzigen Lage hinzufügen“, Befehl `register.delta`): Registrierung, Georeferenzierung und die Lage der Schnitte bleiben erhalten. Ohne den Haken **ersetzt** das Skript die vorhandene Registrierung (die Scans springen auf die Lage beim Import, danach kann ein Schnitt neben den Punkten liegen). Festgehaltene Scans und Scans mit „Horizontale beibehalten“ (bei Neigung) werden übersprungen. Die verwendeten Werte stehen in einer CSV-Datei im Ordner `scripts`. „Zurücksetzen“ setzt alle Scans auf 0. Ohne tkinter gelten die Einstellungen am Anfang des Skripts.

## Beispielskript: Zielpunkte als CSV

Die Datei `samples/scripts/zielpunkte_csv.py` schreibt die Koordinaten aller Ziele des Projekts in eine CSV-Datei. Kopiere sie nach `%APPDATA%/PointForge/scripts` und rufe `py.run zielpunkte_csv` auf. Das Fenster fragt ab: Ausgabe (je Ziel eine Zeile oder **gemittelt**: je Punktnummer eine Zeile mit Punktnummer, X, Y, Z aus dem Mittel aller Ziele dieser Nummer; Ziele ohne Punktnummer fehlen dann), Koordinaten (Welt mit Registrierung, Scankoordinaten oder beide), nur Ziele mit Punktnummer, Trennzeichen (Semikolon, Komma, Tabulator), Dezimalzeichen (Komma oder Punkt), Nachkommastellen und die Zieldatei. Spalten: Punktnummer, Ziel-ID, X, Y, Z (Welt), X_Scan, Y_Scan, Z_Scan, Scan, Standpunkt, Vorlage, Entfernung, Eindeutigkeit, Verfahren, Abweichung in mm. Sortiert wird nach Punktnummer. Die Datei hat eine UTF-8-Kennung, damit Excel die Umlaute richtig zeigt. Die Weltkoordinaten gelten für die Registrierung zum Zeitpunkt des Aufrufs; nach einer Registrierung also neu schreiben.

## Zugriffsstufen

Jeder Befehl hat eine Stufe: Funktionen, Daten (Standpunkte), Punkte, Skripte. Die KI-Steuerung darf nur Befehle bis zu der Stufe aufrufen, die unter Optionen > KI-Assistent > Zugriffsstufe steht (Standard: Funktionen). Python-Befehle haben die Stufe „Skripte“. Makros und Skripte erben den Aufrufer und können die Stufe nicht umgehen.


Die Datei `samples/scripts/scans_nummerieren.py` benennt alle oder die gewählten Scans mit Präfix und laufender Nummer um (z. B. `Scan_001`, `Scan_002`). Kopiere sie nach `%APPDATA%/PointForge/scripts` und rufe `py.run scans_nummerieren` auf. Das Fenster fragt Präfix, Startnummer, Stellen (führende Nullen), Schrittweite und Suffix ab, ob nur die gewählten oder alle Scans nummeriert werden, und die Reihenfolge (wie im Projekt, nach bisherigem Namen mit natürlicher Sortierung, nach Standpunkt). Eine Vorschau zeigt alt → neu. Die Namen erscheinen sofort im Projektbrowser und in allen Fenstern; das Umbenennen lässt sich nicht mit Strg+Z zurücknehmen, das Protokoll listet alt → neu. Die Skriptfunktion `pf.scans()` liefert dafür jetzt auch `selected` (Scan ist gewählt), und der Befehl `scan.rename id=D0001 name="Scan 001"` benennt einen Scan um.
