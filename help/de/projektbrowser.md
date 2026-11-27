# Projektbrowser

Der Projektbrowser (Ansicht > Projektbrowser) zeigt den Inhalt des Projekts als Baum. Feste Wurzeln:

- **Punktwolken:** jeder Datensatz erscheint automatisch; die Spalte rechts zeigt die Punktzahl (bei Ordnern die Summe).
- **CAD (Objekte)** und **BIM (Objekte)**: noch leer, bis es Importer dafür gibt.
- **Ausschnitte:** „Gesamt“ und gespeicherte Ausschnitte, siehe [Ansicht begrenzen](topic:ansicht-begrenzen).
- **Registrierung:** Referenzscans, Gruppen, Vorlagen und Ziele, siehe [Registrierung](topic:registrierung).

Die Eigenschaften des gewählten Eintrags zeigt das Fenster [Eigenschaften](topic:eigenschaften) (Strg+1).

## Ordnen

- **Unterordner:** Rechtsklick auf eine Wurzel oder einen Ordner > Neuer Unterordner. Beliebig tief verschachtelbar.
- **Verschieben:** Auf das Symbol vor dem Namen drücken und auf einen Ordner ziehen. Drücken auf dem Namen markiert nur. Einträge bleiben in ihrem Bereich (eine Punktwolke lässt sich nicht nach CAD ziehen).
- **Gruppieren:** Mit Strg oder Umschalt mehrere Einträge markieren, dann „Gruppieren“ im Kontextmenü.
- **Farbfeld:** Vor jedem Scan steht seine Scanfarbe (Farbmodus „Scannerstandpunkt“); ein Doppelklick auf das Farbfeld ändert sie. Der Knoten **Klassen** zeigt die Klassen der Klassifizierung mit Farbfeld und Haken (siehe Klassifizierung).
- **Umbenennen:** F2 oder Doppelklick auf den Namen. **Ordner auflösen:** Rechtsklick; der Inhalt rutscht eine Ebene nach oben, Daten gehen nicht verloren. Der neue Name erscheint sofort auch in den Fenstern (Zielpunkte, Registrierungsgruppen, Best-Fit, Berichte, Skripte).

## Haken

Jeder Eintrag hat zwei Haken: **Objekt** blendet die Punktwolke ein oder aus, **Standpunkt** die Kugel des Scanners. Bei Ordnern gelten sie für alle Inhalte; ein Teilhaken zeigt einen gemischten Zustand. Die Sichtbarkeit wird im Projekt gespeichert.

## Weiteres

- Markierte Scans sind auch in der 3D-Ansicht orange markiert (und umgekehrt).
- Spaltenbreiten lassen sich an den Trennlinien ziehen, die Spalten per Ziehen der Überschrift umsortieren; beides wird gemerkt.
- **Scans löschen:** Entf oder Rechtsklick; nach Rückfrage verschwinden Scan, Registrierung und Transformation. Das ist nicht rückgängig zu machen.
- Unter jedem Scan steht das **360°-Bild**, siehe [360°-Ansicht](topic:ansicht-360).

## Rotes Ausrufezeichen bei Scans

Ein Scan mit **rotem Ausrufezeichen** hat die vertikale Drehung (Neigung) eingeschaltet: „Horizontale beibehalten“ ist für ihn aus, er darf bei der Registrierung auch um X und Y gekippt werden (z. B. wenn der Kompensator ausgefallen war). Die Zeile „Registrierung“ darunter nennt es ebenfalls („Neigung erlaubt“). Abschalten: Rechtsklick auf den Scan > **Horizontale beibehalten**.
