# Koordinatensysteme

Ein **Koordinatensystem** legt fest, in welchen Koordinaten du die Punktwolke siehst und misst: Ursprung und Drehung um die Z-Achse. Die **internen Koordinaten der Punkte bleiben immer unverändert**. Ein Koordinatensystem rechnet nur bei der **Anzeige** um (und später beim **Export** von Daten). Du kannst es jederzeit wechseln oder löschen, ohne Punkte zu ändern.

## Im Projektbrowser

Der Knoten **Koordinatensysteme** zeigt das **Standardsystem** (die Koordinaten, wie sie eingelesen wurden; nicht änderbar) und alle eigenen Systeme. Das aktive System ist fett und mit „aktiv“ markiert.
- **Doppelklick** (oder Rechtsklick > Aktivieren) schaltet auf das System um.
- **Rechtsklick auf den Knoten:** *automatisch aus den Wänden erzeugen …*, *durch Picken erzeugen (2D)* oder *(3D)* oder *Neues Koordinatensystem …* (Name, Ursprung X/Y/Z in internen Koordinaten, Drehung um Z, für 3D-Systeme Neigung und Rollen).
- **Rechtsklick auf ein System:** Ursprung und Winkel bearbeiten, umbenennen, löschen.

Die Systeme werden im Projekt gespeichert (Projektformat 21).

## Automatisch aus den Wänden erzeugen

**Registrierung > Koordinatensystem automatisch erzeugen …** (Befehl `register.coordsystem`, optional `name=…`) nutzt die senkrechten Wände aller Scans:
1. **Boden und Decke** werden als unterste und oberste Häufung der Höhen gefunden; die Wände werden zwischen beiden ausgewertet (30 cm Abstand zu Boden und Decke).
2. Die **Richtung der Wände** ergibt sich aus der Richtung, in der die Punkte in möglichst wenigen, scharfen Linien liegen (Wände sind parallel zu den Achsen). Das funktioniert bei rechtwinkligen Räumen; die Sicherheit steht im Ergebnis.
3. Der **Ursprung** ist die linke untere Ecke des Grundrisses im neuen System, **Z = 0 auf dem Boden**. Die X-Achse läuft entlang der einen, die Y-Achse entlang der anderen Wandrichtung.

Das neue System wird sofort aktiviert. Passt der Ursprung nicht (z. B. eine andere Ecke), ändere ihn im Projektbrowser über *Ursprung und Winkel bearbeiten …*. Erkennt die Automatik keine eindeutigen Wände (Gelände, runde Räume), meldet sie das und erzeugt nichts. Dann kannst du das System von Hand anlegen.

## Durch Picken erzeugen

**Ansicht > Koordinatensystem picken (2D) …** (`cs.pick2d`) oder **(3D) …** (`cs.pick3d`), auch im Projektbrowser per Rechtsklick auf den Knoten. Die Statuszeile sagt, welcher Punkt als Nächstes dran ist. Ein Klick (ohne Ziehen) mit der linken Maustaste nimmt den vordersten Punkt unter dem Mauszeiger; Orbit, Zoom und Verschieben gehen dazwischen weiter. **Esc** bricht ab.

- **2D (der Normalfall):** 1. Ursprung, 2. Punkt auf der X-Achse. Nur der Grundriss zählt, die Z-Achse bleibt senkrecht. Im Dialog legst du Namen fest und ob die **Höhe des Ursprungs** vom ersten Punkt übernommen wird (z. B. Punkt auf dem Boden, dann ist dort Z = 0).
- **3D (selten):** 1. Ursprung, 2. Punkt auf der X-Achse, 3. Punkt in der XY-Ebene auf der Seite der +Y-Achse. Die Z-Achse steht senkrecht auf dieser Ebene, das System ist **geneigt** (Drehung um Z, Neigung, Rollen). Die drei Punkte dürfen nicht auf einer Geraden liegen. Schnitte und das Koordinatenkreuz-Layout bleiben bei geneigten Systemen an der Drehung um Z ausgerichtet; Höhen und Koordinaten werden aber vollständig im geneigten System angezeigt.

Das neue System wird sofort aktiviert. Mit Parametern geht es auch per Befehlszeile oder Skript, die Koordinaten sind Projektkoordinaten: `cs.pick2d x0=… y0=… z0=… x1=… y1=… name=…` bzw. `cs.pick3d x0=… … z2=…`. Ohne `x0` startet das Picken in der Ansicht.

## Koordinatenkreuz

Das **Koordinatenkreuz** zeigt die Achsen des aktiven Systems (X rot, Y grün, Z blau). Ein-/Ausblenden: **Ansicht > Koordinatenkreuz ein/aus** (`view.axes.toggle`) oder unter Optionen > Darstellung > Koordinatenkreuz; dort lässt sich auch die Länge einstellen (0 = automatisch). Beim Standardsystem (Ursprung weit außerhalb der Punkte) steht das Kreuz in der Mitte der Szene.

## Wo das aktive System gilt

- **Ansicht:** Die **Horizontfläche** liegt in der XY-Ebene des aktiven Systems (Gitter parallel zu seinen Achsen), der **Ansichtswürfel** zeigt die Ausrichtung relativ zum System (seine Seiten schauen entlang der Systemachsen, ein Klick auf „Vorne“ blickt entlang der Y-Achse des Systems), ebenso die Standardansichten (Vorne, Hinten, Links, Rechts, Oben, Unten). „Oben“ ist die Z-Achse des Systems. Die Kamera dreht sich beim Umschalten nicht von selbst: erst ein Klick auf eine Würfelseite richtet sie aus.

- **Schnitte:** Beim Anlegen eines Schnitts beziehen sich Ausrichtung („parallel zur X-/Y-Achse“), Winkel, Mitte und Höhen auf das aktive System. „An X/Y ausrichten“ richtet an dessen Achsen aus, und die grüne Drehkugel in der 3D-Ansicht rastet bei Vielfachen von 90° **relativ zum aktiven System** ein. Im Projektbrowser, in den Schnittfenstern und in „Schnitte verwalten“ stehen Winkel, Höhe und Koordinaten im aktiven System.
- **Schnittfenster:** Koordinatenanzeige der Maus im aktiven System. Das **Raster** im horizontalen Schnittfenster liegt parallel zu den Achsen des aktiven Systems und ist in dessen Koordinaten beschriftet; im senkrechten Schnitt zählen die Höhen im aktiven System. Das Bild selbst bleibt unverändert, die Schnitte bewegen sich nicht gegenüber dem Modell.
- Gespeichert werden Schnitte weiterhin intern; ein Wechsel des Systems verschiebt sie nicht.

**Noch nicht** im aktiven System: Transformationsfenster, Zielpunkte- und Passpunkte-Tabellen, Positionsanzeigen in der 3D-Ansicht, Berichte. Der **Export** von Punkten wird später mit dem aktiven System umgerechnet.

Befehle: `register.coordsystem`, `cs.pick2d`, `cs.pick3d`, `cs.activate ks=KS0001` (oder `ks=standard`), `view.axes.toggle`.
