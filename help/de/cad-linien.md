# CAD-Linien aus Schnitten

In jedem Schnittfenster (waagerecht und senkrecht) gibt es die Leiste **CAD** mit den Knöpfen **Linie zeichnen** und **Linie automatisch**. Beide legen Polylinien an, die im Projektbrowser unter **CAD > LINIE** erscheinen und mit dem Projekt gespeichert werden (Projektformat 22).

## Linie von Hand zeichnen
1. **Linie zeichnen** einschalten.
2. Mit der linken Maustaste die Eckpunkte setzen. Die Länge des letzten Stücks steht am Mauszeiger. **Umschalt** gedrückt halten: das Stück läuft rechtwinklig zur Bildachse.
3. **Doppelklick**, **Eingabetaste** oder **Rechtsklick** beendet die Linie. **C** schließt sie zu einem Ring (ab drei Punkten).
4. **Rücktaste** nimmt den letzten Punkt zurück, **Esc** verwirft die Linie in Arbeit (ein zweites Esc schaltet das Werkzeug aus).
Die mittlere Maustaste verschiebt weiter die Ansicht, das Mausrad zoomt.

## Linie automatisch erkennen
1. **Linie automatisch** einschalten.
2. Auf eine linienhafte Punktwolke klicken, zum Beispiel die Spur einer Wand im waagerechten Schnitt oder die Kante von Boden und Wand im senkrechten Schnitt.
3. Das Programm verfolgt die Struktur in beide Richtungen, auch um Ecken und über kleine Lücken, und legt die Polylinie an. Eckpunkte entstehen dort, wo die Linie abknickt; Ecken werden aus den Geradenstücken neu geschnitten. Schließt sich die Spur, ist die Linie ein Ring.
Die **Toleranz** (Standard 5 cm) ist die halbe Breite der Struktur: dicke, verrauschte Wände brauchen mehr, dünne Kanten weniger. Findet das Programm nichts, steht in der Statusleiste der Grund. Gesucht wird im sichtbaren Ausschnitt (plus Rand), nur in sichtbaren Scans und nur in der Scheibe des Schnitts. Tipp: „Horizontale Flächen ausblenden“ hilft bei Wänden, weil Boden und Decke nicht stören.
An einer Verzweigung läuft die Spur geradeaus weiter; die abzweigende Wand klicken Sie getrennt an.

## Linien bearbeiten
**Linien bearbeiten** einschalten (Leiste CAD im Schnittfenster). Bearbeitet werden die Linien des jeweiligen Schnitts.
- **Linie wählen:** Auf die Linie klicken. Sie wird orange und zeigt ihre Stützpunkte als Quadrate. Klick ins Leere oder **Esc** hebt die Wahl auf.
- **Stützpunkt verschieben:** Den Stützpunkt anfassen und ziehen; beim Loslassen wird die Linie geändert. (Waagerechter Schnitt: Der Punkt bleibt auf der Höhe des Schnitts; senkrechter Schnitt: er bleibt in der Ebene.)
- **Stützpunkt einfügen:** **Doppelklick** auf eine Strecke oder Rechtsklick auf die Strecke > „Stützpunkt hier einfügen“. Der neue Punkt ist gleich gewählt und lässt sich ziehen.
- **Stützpunkt löschen:** Punkt anklicken, dann **Entf** (oder Rechtsklick > „Stützpunkt löschen“). Eine Linie behält mindestens zwei Punkte.
- **Linie löschen:** Linie wählen (ohne Stützpunkt), dann **Entf**, oder Rechtsklick > „Linie löschen“. Das Menü bietet auch „Linie schließen/öffnen“.
Mittlere Maustaste und Mausrad verschieben und zoomen die Ansicht weiter.

## Lage im Raum
Waagerechter Schnitt: Alle Punkte der Linie liegen auf der Höhe des Schnitts. Senkrechter Schnitt: Die Punkte liegen in der Ebene des Schnitts (Länge und Höhe). Die Koordinaten stehen in Projektkoordinaten im Projekt.

## Projektbrowser: CAD
Der bestehende Knoten **CAD (Objekte)** enthält die Linien: **CAD (Objekte)** > Layer **LINIE** > einzelne Linien (Name, Punktzahl, Länge, Schnitt, „automatisch“). Doppelklick auf eine Linie öffnet das Schnittfenster, in dem sie entstand. Rechtsklick: Umbenennen, Layer ändern, Schließen/Öffnen, Linie löschen; auf dem Layer oder auf CAD (Objekte): alle Linien löschen. Mit dem Haken „Linien zeigen“ im Schnittfenster blenden Sie die Linien dort aus.

## Noch nicht
Export als DXF, Linien in der 3D-Ansicht, Rückgängig (Strg+Z) für Linien, Fang an vorhandenen Punkten.
