# Ziele erkennen

Registrieren > Ziele erkennen (Befehl `target.detect [template=…]`). Gesucht wird das 2×2-Schachbrettmuster in den gewählten Standpunkten, ohne Auswahl in allen.

## Startfenster

Vorher fragt ein Fenster ab, was untersucht wird:

- **Vorlage** (die neueste plausible ist vorgewählt),
- **Standpunkte** (vorbelegt mit der Auswahl; Punktzahl und Kamerabild stehen dabei),
- **Wege:** Scanpunkte (Reflektivitätsbild) und/oder Kamerabild,
- **Auflösung:** automatisch, schnell (4096) oder genau (8192),
- **Empfindlichkeit:** streng, normal, empfindlich.

Nur einen Standpunkt oder einen Weg zu wählen spart viel Zeit.

## So wird gesucht

Zwei Wege prüfen sich gegenseitig: das Reflektivitätsbild der Scanpunkte (unabhängig von den Kamerafotos) und das Kamerabild. Treffer beider Wege am selben Ort gelten als **bestätigt**; ihr Abstand steht im Projektbrowser („Δ … mm“). Treffer nur eines Wegs sind kenntlich gemacht. Auch schräg gesehene Marken (an Wänden, gedreht) werden gefunden.

Der Ort im Raum entsteht aus einer Ebene durch die Punkte um das Muster, geschnitten mit dem Sehstrahl des Mittelpunkts.

## Prüfungen gegen falsche Treffer

Ein Treffer wird nur übernommen, wenn

1. der Vergleich mit der Vorlage die Schwelle erreicht,
2. um den Mittelpunkt vier einheitliche Felder liegen (diagonal gleich hell, benachbart deutlich verschieden) und das Umfeld hell ist,
3. die Scanpunkte um das Ziel annähernd eben sind (höchstens 2 cm Abweichung),
4. bei Fund durch nur einen Weg der Vergleich deutlich über der Mindestschwelle liegt.

Das Ergebnisfenster nennt die Zahl der gefundenen Ziele. **Details** zeigt je Standpunkt und Weg, wie viele Kandidaten nach jeder Stufe übrig blieben und wie gut die beste abgelehnte Übereinstimmung war. Mit „Zwischenbilder speichern“ liegen Bilder mit eingezeichneten Kandidaten im temp-Ordner unter `PointForge-Ziele`.

## Ergebnis

Die Ziele stehen unter Registrierung > Ziele, siehe [Zielpunkte](topic:zielpunkte). Gespeichert wird die Lage in Koordinaten des Scans, das Ziel wandert also mit dem Scan, wenn er registriert wird. Erneutes Erkennen ersetzt die Ziele des Standpunkts; Nummern bleiben beim selben Ziel (unter 5 cm Versatz) erhalten, von Hand gesetzte Passpunkte ebenfalls.

## Grenzen

- Die Punktnummer wird noch nicht automatisch gelesen; du trägst sie ein.
- Muster, die stark gedreht oder sehr schräg gesehen werden, senken die Trefferquote.
- In der Nähe der Pole (über 70° Höhe) wird nicht gesucht.
- Fehltreffer (zum Beispiel Fensterkreuze) sind möglich und lassen sich löschen.

## Zielpunkte-Fenster

Nach der Erkennung öffnet sich das Fenster **Zielpunkte** (auch jederzeit über Registrieren > Zielpunkte bearbeiten …, Befehl `target.list`). Es ist andockbar wie das 360°-Fenster.

Spalten: Scan, **Nr** (editierbar), Ausschnitt in RGB (nur wenn die Punkte Farbe haben), Ausschnitt in Intensität, Ziel-ID, Standpunkt, Entfernung, Eindeutigkeit, Erkannt über (Punkte/Kamera), Abweichung, Ebenen-RMS, Art.

- **Nummer eintragen:** Zelle in der Spalte Nr anklicken und tippen; Enter speichert und springt in die nächste Zeile. Leere Nummern sind gelb, doppelte Nummern im selben Scan orange hinterlegt.
- **Klick auf den Scan** wählt den Scan (Standpunkt) aus.
- **Klick auf ein Bild** öffnet die 360°-Ansicht des Standpunkts, auf das Ziel gerichtet.
- Filter: nur ohne Nummer, nur gewählte Standpunkte, nur zuletzt erkannte Standpunkte.
- Die Ausschnitte werden aus den Scanpunkten gerechnet (Blick vom Scanner zum Ziel, etwa 6 Felder der Vorlage breit). „Ausschnitte neu berechnen“ erzeugt sie erneut.

## Intensitätsbilder im Voraus berechnen

Die Zielsuche braucht je Standpunkt ein Intensitäts- und ein Entfernungsbild aus den Scanpunkten. Diese Berechnung dauert bei großen Scans am längsten.

- **Während der Suche** entstehen die Bilder des nächsten Standpunkts schon im Hintergrund, während der aktuelle durchsucht wird.
- **Zwischenspeicher:** Einmal berechnete Bilder bleiben im Arbeitsspeicher (Schalter „im Arbeitsspeicher halten“ und Größe unter Optionen > Zielerkennung; aus = nach jeder Suche freigeben). Eine zweite Suche, auch mit anderer Empfindlichkeit, rechnet sie nicht neu.
- **Registrieren > Intensitätsbilder berechnen** (`pano.precompute`) rechnet die Bilder der gewählten Standpunkte (ohne Auswahl aller) im Voraus.
- **Im Projekt speichern** (Optionen > Zielerkennung > Intensitäts- und Entfernungsbilder im Projekt speichern, Standard aus): Die Bilder (Intensität 8 Bit, Entfernung 16 Bit in mm) liegen dann im Projekt und sind nach dem Öffnen sofort da. Sie sind in Scannerachsen gespeichert und bleiben deshalb nach einer Registrierung gültig. Ändern sich die Punkte eines Standpunkts, werden sie neu berechnet. Je Standpunkt wächst das Projekt um einige MB.

## Nummernvorschläge aus anderen Scans

Dieselbe Marke wird meist in mehreren Scans erkannt. Trägst du die Nummer in einem Scan ein, schlägt das Zielpunkte-Fenster sie für die anderen Ansichten vor (Spalte **Vorschlag**, grün, z. B. „→ 002“).

- **Wann gelten zwei Ziele als dasselbe?** Sie liegen im Projekt (mit der aktuellen Lage der Scans) höchstens den **Suchradius** auseinander (Standard 1 m, im Fenster einstellbar) und stehen in verschiedenen Scans. Bei mehreren Kandidaten mit verschiedener Nummer entscheiden der Abstand und der Vergleich der Intensitätsausschnitte; ist es nicht eindeutig, gibt es keinen Vorschlag.
- **Dieselbe Nummer nur einmal je Scan:** Hat ein Scan die Nummer schon, bekommt kein weiteres Ziel dieses Scans sie vorgeschlagen.
- **Übernehmen:** Klick auf den Vorschlag trägt die Nummer ein, „Vorschläge übernehmen“ alle angezeigten auf einmal. Ohne Bestätigung wird nichts übernommen; prüfe die Bilder daneben.
- Voraussetzung ist eine grobe Lage der Scans (Scanner-Lage aus der Datei oder eine erste Registrierung). Liegen die Scans noch weit auseinander, den Suchradius erhöhen oder erst grob registrieren.

## Zielpunkte löschen

Falsch erkannte Ziele löschst du im Zielpunkte-Fenster: Zeilen markieren (Strg oder Umschalt für mehrere), dann **Ausgewählte löschen**, die Taste **Entf** oder Rechtsklick > „Ausgewählte Zielpunkte löschen“. Vor dem Löschen kommt eine Rückfrage. Das Löschen lässt sich nicht rückgängig machen.

