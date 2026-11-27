# Zielmarken

Zielmarken sind Papier- oder Folienmarken mit einem **2×2-Schachbrettmuster** (zwei diagonale schwarze Felder), die du vor dem Scannen im Objekt anbringst. Sie dienen später als gemeinsame Punkte (Passpunkte), um Scans aufeinander auszurichten.

## Ablauf

1. **Vorlage einlesen:** Registrieren > Vorlage einlesen. Die Vorlage beschreibt Aussehen und Größe der Marke, siehe [Zielvorlagen](topic:zielmarken-vorlagen).
2. **Ziele erkennen:** Registrieren > Ziele erkennen. PointForge sucht die Marken in den Scanpunkten (Reflektivität) und im Kamerabild, siehe [Ziele erkennen](topic:zielmarken-erkennen).
3. **Prüfen:** Gefundene Ziele erscheinen als Kugeln in der 3D-Ansicht und als Ringe im 360°-Bild. Falsche Treffer löschst du (Rechtsklick > „Ziel löschen“).
4. **Nummer eintragen:** Rechtsklick auf das Ziel > „Punktnummer eintragen …“. In allen Scans muss derselbe Punkt dieselbe Nummer haben. Siehe [Zielpunkte](topic:zielpunkte).
5. **Fehlendes von Hand ergänzen:** Im 360°-Fenster Rechtsklick > „Passpunkt setzen“ oder „Ziel in einem Bereich suchen“.

## Rechtsklick auf ein Ziel

Im Projektbrowser (Registrierung > Ziele), auf der Marke im 360°-Bild und auf der Zielkugel in der 3D-Ansicht (ohne Ziehen) gibt es dasselbe Menü:

- **360°-Ansicht des Standpunkts öffnen** (das Fenster blickt direkt auf das Ziel),
- **Standpunkt auswählen**,
- **Punktnummer eintragen …**,
- **Ziel löschen**.

Die Punktnummer (ohne Nummer die Ziel-Id) steht an jeder Zielkugel und jeder Marke.

## Ziele von Hand

- **Passpunkt setzen:** Klick auf die Stelle, dann Punktnummer eingeben. Geht ohne Zielmarke und in jedem Scan einzeln. Der Ort kommt aus einer Ebene durch die Scanpunkte um den Klick; die Punktdarstellung muss dafür berechnet sein.
- **Ziel in einem Bereich suchen:** Rahmen um das Papierziel aufziehen; darin wird mit lockeren Schwellen gesucht, allein der Vergleich mit der Vorlage entscheidet.
- Von Hand gesetzte Passpunkte bleiben bei erneutem „Ziele erkennen“ erhalten. Esc beendet die Zielwahl.

## Darstellung

Erkannte Ziele erscheinen als Kugeln (Optionen > Darstellung > Ziele: Größe, Farbe). Der Haken an „Ziele“ im Projektbrowser schaltet alle, der Haken an einem Ziel nur dieses. Die Lage folgt der Registrierung des Scans.

Unterthemen: [Zielvorlagen](topic:zielmarken-vorlagen), [Ziele erkennen](topic:zielmarken-erkennen), [Zielpunkte](topic:zielpunkte).
