# Sollkoordinaten

Sollkoordinaten sind die bekannten Koordinaten von Passpunkten, zum Beispiel aus einer Vermessung. Sie stehen im Projekt und gehören zur Punktnummer: dieselbe Nummer wie bei den [Zielpunkten](topic:zielpunkte). Das Fenster **Registrieren > Sollkoordinaten …** zeigt alle Punkte in einer Tabelle (Nr, X, Y, Z, Beschreibung, Aktiv).

## Art und Verwenden

Jeder Sollpunkt hat eine **Art**:

- **Transformationspunkt:** geht in die Berechnung der Registrierung ein. Die Scans werden auf seine Sollkoordinaten ausgerichtet.
- **Nur Passpunkt:** geht nicht in die Berechnung ein. Nach der Registrierung wird sein Restfehler gegen die Sollkoordinaten gezeigt (Kontrolle, unabhängige Prüfung).

Mit dem Haken **Verwenden** (in der Tabelle der Sollkoordinaten „Aktiv“) bleibt ein Punkt in der Rechnung oder außen vor. Auch Zielpunkte ohne Sollkoordinaten lassen sich so abwählen.

## Standardabweichung (Gewichtung)

In der Tabelle „Zielpunkte und Sollkoordinaten“ (und im Reiter „Passpunkte“ des Best-Fit-Fensters) lässt sich je Zielpunkt eine **Standardabweichung σ in mm** eingeben (Doppelklick auf die Zelle, Komma oder Punkt). Sie bestimmt das **Gewicht** des Punkts bei der Ausgleichung: Gewicht = 1 / σ². Ein Punkt mit σ = 5 mm zählt also 25-mal weniger als einer mit σ = 1 mm. Leer heißt Standardwert (1 mm); es zählt nur das Verhältnis der Werte, nicht der Absolutwert. Das gilt für alle Zielpunkte, auch ohne Sollkoordinaten.

Sinnvoll für Punkte, die schlechter bestimmt sind (weit entfernt, schräg gesehen, von Hand gesetzt). Die Restfehler (dX, dY, dZ) bleiben ungewichtet in Millimetern. Der Bericht führt σ je Punkt auf. Befehlszeile: `control.sigma 12 3.5` (0 = Standardwert).

## Zielpunkte und Sollkoordinaten

**Registrieren > Zielpunkte und Sollkoordinaten …** zeigt alle Zielpunkte des Projekts mit Messung (Mittel der Lage in den Scans), Sollkoordinaten, Art und Verwenden, auch die Zielpunkte, für die es keine Sollkoordinaten gibt (Art „ohne Sollkoordinaten“, nur Verwenden lässt sich ändern). Sollpunkte ohne Ziel stehen ebenfalls darin („Sollpunkt ohne Ziel“). Die gleiche Tabelle steht im Reiter „Passpunkte“ des [Best-Fit-Fensters](topic:best-fit); dort zeigt sie nach einer Vorschau die Restfehler.

## Von Hand eingeben und ändern

- **Hinzufügen** legt eine neue Zeile mit der nächsten freien Nummer an; Koordinaten und Beschreibung direkt in die Zellen eintippen (Komma oder Punkt als Dezimalzeichen).
- Zellen lassen sich mit Doppelklick oder F2 ändern, auch die Nummer. Der Haken **Aktiv** schaltet einen Punkt ab, ohne ihn zu löschen.
- **Löschen** entfernt die markierten Zeilen. Zeilen mit fehlender oder doppelter Nummer und Zellen ohne Zahl werden rot markiert; erst wenn alles stimmt, übernimmt **Übernehmen** die Tabelle ins Projekt.
- Die Koordinaten werden mit voller Genauigkeit gespeichert; angezeigt werden vier Nachkommastellen. Solange du eine Zelle nicht änderst, bleibt ihr genauer Wert erhalten.

## Aus einer Datei einlesen

**Registrieren > Koordinaten einlesen …** (oder **Einlesen …** im Fenster) liest eine Textdatei mit einem Punkt je Zeile: Punktnummer, X, Y, Z und optional eine Beschreibung. Trennzeichen (Semikolon, Tabulator, Komma, Leerzeichen), Dezimalzeichen, Kopfzeile und Spaltenreihenfolge werden erkannt. Das Fenster zeigt eine Vorschau und lässt alles korrigieren:

- **Spalten:** Jede Spalte lässt sich Nummer, X, Y, Z oder Beschreibung zuordnen. Landeskoordinaten mit Y als Rechtswert und X als Hochwert werden nicht getauscht; wähle dann bei X die Spalte „Y“ und bei Y die Spalte „X“.
- **Kopfzeile:** Namen wie Nr, Punkt, Name, X, Y, Z, E, N, H, Rechts, Hoch, Höhe, Code, Beschreibung werden erkannt. Ohne Kopfzeile gilt: Text und danach drei Zahlen = Nr X Y Z; drei Zahlen = X Y Z (die Punkte heißen dann 1, 2, 3 …); ganzzahlige erste Spalte und danach drei Zahlen = Nr X Y Z.
- Leere Zeilen und Zeilen mit # oder // am Anfang werden übersprungen. Zeilen mit Fehlern (zu wenige Spalten, keine Zahl) werden übersprungen und unter der Vorschau gemeldet; gleiche Nummern in der Datei werden gemeldet.
- **Vorhandene Punkte:** ergänzen und gleiche Nummern überschreiben (Standard), nur neue Nummern ergänzen oder alle ersetzen. Nummern werden ohne Rücksicht auf Groß- und Kleinschreibung verglichen.
- Dateien in UTF-8 oder Windows-1252 (Umlaute) werden gelesen.

## Ausgeben

**Registrieren > Sollkoordinaten ausgeben …** (oder **Ausgeben …** im Fenster) schreibt die Punkte als CSV (Semikolon, Dezimalkomma, UTF-8 mit Kennung, damit Excel die Umlaute zeigt).

## Befehlszeile

| Befehl | Wirkung |
| --- | --- |
| `control.import file=C:\pfad\punkte.csv mode=neue` | liest ohne Fenster ein; `mode`: ergaenzen (Standard), neue, ersetzen; weitere: `delimiter`, `decimal`, `header` |
| `control.add 12 5400100.125 5600200.5 312.75` | legt Punkt 12 an oder ändert seine Koordinaten (Nummer, X, Y, Z, optional `description=`) |
| `control.remove 12` / `control.remove alle` | löscht einen Punkt bzw. alle |
| `control.list` | schreibt die Punkte ins Protokoll |
| `control.points` | öffnet das Fenster „Zielpunkte und Sollkoordinaten“ |
| `control.export file=C:\pfad\soll.csv` | schreibt eine CSV-Datei |

## Verwendung bei der Registrierung

Im [Best-Fit](topic:best-fit) richten die Transformationspunkte die Scans auf die Sollkoordinaten aus (Georeferenzierung). Ein Zielpunkt mit Sollkoordinaten zählt schon, wenn ihn nur **ein** Scan sieht; er liegt dann fest auf den Sollkoordinaten. Die Restfehler (nachher minus Soll) stehen in der Tabelle des Fensters und im [Bericht](topic:berichte).

Die Sollkoordinaten und ihre Einstellungen werden im Projekt gespeichert.

Siehe auch: [Zielmarken](topic:zielmarken), [Best-Fit](topic:best-fit).
