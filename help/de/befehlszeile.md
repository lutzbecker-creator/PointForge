# Befehlszeile und Makros

**Strg+K** springt in die Befehlszeile unten im Fenster (andockbar), ähnlich wie in AutoCAD. Befehl mit Parametern eintippen, **Enter** führt aus. Leere Eingabe wiederholt den letzten Befehl, Pfeil hoch und runter blättert im Verlauf, das erste Wort wird vervollständigt.

## Befehle

- **Name:** vollständige ID (`register.transform`), Kurzname (`trafo`, `undo`, `select`, `save`), das eindeutige letzte Wort (`transform`) oder ein eindeutiger Anfang.
- `help` listet alle Befehle, `help register.transform` zeigt die Parameter. Die [Befehlsübersicht](topic:befehle) zeigt dasselbe in der Hilfe.
- **Parameter:** der Reihe nach (`select D0001,D0002`) oder benannt (`transform scan=D0001 tx=1.5 kappa=0.35 unit=gon`). Werte mit Leerzeichen in Anführungszeichen. Dezimalpunkt oder -komma. Nicht genannte Parameter behalten ihren Wert.
- Ohne Parameter verhält sich ein Befehl wie der Klick im Ribbon, mit Dialog.
- **Scans** nennst du mit ID (`D0001`) oder eindeutigem Namen. Listen mit Komma, außerdem `all` und `sel` (Auswahl).

## Makros

- `macro.record <name>` beginnt die Aufzeichnung, `macro.stop` speichert sie (Ordner `%APPDATA%/PointForge/macros`, Endung `.pfm`, eine Zeile je Befehl, `#` leitet Kommentare ein).
- Aufgezeichnet werden Eingaben der Befehlszeile und die „Anwenden“-Schritte der Transformationsfenster.
- `macro.run <name>` führt aus und bricht beim ersten Fehler mit Zeilennummer ab. `macro.list` zeigt die Makros. Auch im Ribbon unter Werkzeuge > Makro.

## Weiteres

Mit `py` und `py.run` lassen sich [Python-Skripte](topic:python) ausführen.
