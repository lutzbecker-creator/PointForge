# Klassifizierung (Reiter Punkte)

Die Klassifizierung ordnet jeden Punkt einer Klasse zu:

| Klasse | Farbe | Bedeutung |
|---|---|---|
| **Boden** | braun | Gelände, Straßen, Böden |
| **Bauten** | rot | Wände, Dächer, Decken von Gebäuden und Bauwerken |
| **Vegetation** | grün | Bäume, Büsche, Bewuchs |
| **Überirdisch** | blau | alles über dem Boden, das nicht sicher Bauten oder Vegetation ist (Fahrzeuge, Masten, Leitungen, Möbel, zu dünn besetzte Stellen) |
| Nicht klassifiziert | grau | noch nicht berechnet |

Die Nummern entsprechen dem LAS-Standard (2 Boden, 5 Vegetation, 6 Bauten); „Überirdisch“ hat die frei wählbare Nummer 64.

## Klassifizieren

**Punkte > Klassifizieren …** (Befehl `points.classify`) öffnet einen Dialog. Ohne Auswahl werden alle Scans bearbeitet, sonst die gewählten.

- **Bauten und Vegetation unterscheiden:** aus = alles über dem Boden heißt „Überirdisch“. Das geht schneller, braucht weniger Speicher und ist die richtige Wahl, wenn sich beides in deiner Punktwolke nicht trennen lässt.
- **Bodentoleranz:** Punkte bis zu dieser Höhe über dem Geländemodell sind Boden (Standard 25 cm).
- **Größte Geländeneigung:** steilstes Gelände, das noch als Boden gilt (30 °).
- **Größtes Bauwerk:** größte Ausdehnung eines Gebäudes oder Objekts, das nicht Boden ist (40 m). Ist der Wert zu klein, werden große Dächer als Boden erkannt; ist er zu groß, wird das Gelände geglättet.
- **Rasterweite Boden** (0,5 m) und **Voxelgröße** (0,5 m): Auflösung der Bodenkarte und der Würfel, in denen die Form der Punkte bestimmt wird.

So arbeitet das Verfahren: Aus den tiefsten Punkten je Rasterzelle entsteht ein Geländemodell (Filter, der Objekte „wegöffnet“). Alles darüber wird in kleine Würfel gelegt. Liegen die Punkte eines Würfels **flach** (Wand, Dach), ist er **Bauten**; **streuen** sie in alle Richtungen oder sind überwiegend grün, ist er **Vegetation**; Linien, einzelne Gegenstände und Würfel mit zu wenigen Punkten bleiben **Überirdisch**. Schräge Flächen (Satteldach, Pultdach) zählen ab 1 m über dem Boden als Bauten, waagerechte ab 2,5 m. Alles, was unter einem Dach liegt (Dachstuhl, Balken, Einrichtung), gehört ebenfalls zu den Bauten. Ein Glättungsschritt gleicht einzelne Ausreißer mit der Nachbarschaft ab.

Wichtig:
- Das Verfahren nimmt an, dass die **Z-Achse oben** ist (nivellierte Scans). Bei gekippten Scans zuerst registrieren oder ausrichten.
- Alle gewählten Scans werden **gemeinsam** klassifiziert: Der Boden entsteht aus allen Scans zusammen (in Projektkoordinaten, Z oben). So gelten Zwischendecken und Böden höherer Geschosse (Scans im Obergeschoss) als **Bauten**, nicht als Boden. Wählen Sie deshalb alle Scans eines Gebäudes zusammen aus (ohne Auswahl werden alle Scans genommen). Boden unter einem Dach (Erdgeschoss, Garage, mindestens 2 m Dachhöhe) zählt ebenfalls zu den Bauten.
- Die Punkte werden dreimal gelesen (Boden, Form, Klassen). Bei sehr großen Scans dauert das einige Minuten. Der Fortschritt steht im Dialog; Abbrechen lässt die alten Klassen unverändert.
- Scans, die nur im Arbeitsspeicher liegen, werden vorher in Octrees umgewandelt (wie bei „Für schwächere Rechner vorbereiten“), denn die Klassen werden neben der Octree-Datei des Scans abgelegt (`D0001.pfo.pfc`). **Speichere das Projekt**, damit die Klassen mitkommen.
- Zu wenig Speicher bei sehr dichten Scans: Voxelgröße erhöhen oder „Bauten und Vegetation unterscheiden“ ausschalten.

Befehlszeile: `points.classify scans=all separate=ja voxel=0.5 tolerance=0.25 slope=30 building=40`. **Punkte > Klassifizierung löschen** (`points.classify.clear`) entfernt die Klassen wieder.

## Anzeige

- **Ansicht > Farbmodus > Farbe nach Klasse** (`view.color.class`) färbt die Punkte nach der Tabelle oben. Nach dem Klassifizieren schaltet die Ansicht selbst darauf um.
- **Boden / Bauten / Vegetation / Überirdisch / Nicht klassifiziert anzeigen** blenden die Punkte einer Klasse aus oder ein. Das wirkt in jedem Farbmodus, zum Beispiel RGB ohne Boden. Die Punkte bleiben erhalten, sie werden nur nicht gezeichnet. Die Schalter stehen auch unter Optionen > Darstellung > Klassen.

## Knoten „Klassen“ im Projektbrowser

Der Knoten **Klassen** listet die Klassen. Vor jeder Klasse steht ihr **Farbfeld**; ein **Doppelklick** öffnet die Farbauswahl (auch Rechtsklick > Farbe ändern …, „Farbe zurücksetzen“, „Alle Klassenfarben zurücksetzen“). Der **Haken** blendet die Klasse in der Ansicht aus oder ein (wie die Schalter im Reiter Punkte). Rechtsklick auf den Knoten: Klassifizieren, Klassifizierung löschen. Die Farben gelten für das Programm (Optionen > Darstellung > Klassen), nicht für ein einzelnes Projekt.

**Scans** zeigen im Projektbrowser vor ihrem Namen ebenfalls ein Farbfeld: die Farbe des Farbmodus „Scannerstandpunkt“. Ein Doppelklick auf das Farbfeld ändert sie (wird im Projekt gespeichert).

Die Klassen wirken auf Anzeige und Ausblenden; Messen, Schnitte und Export berücksichtigen sie noch nicht.
