# 360°-Ansicht eines Standpunkts

**Doppelklick auf die Kugel** eines Standpunkts (oder im Projektbrowser auf „360°-Bild“) öffnet das Panorama in einem **andockbaren Fenster**. Es erscheint zuerst frei schwebend. Ziehe es an der Titelleiste an den Rand des Hauptfensters (oder neben den Projektbrowser), um es anzudocken, oder per Doppelklick auf die Titelleiste, und ebenso wieder lösen. Die Anordnung wird mit dem Arbeitsbereich gespeichert.

## Bedienung

- Linke Maustaste ziehen: umschauen. Mausrad: Zoom. Doppelklick: Ansicht zurücksetzen. Esc: schließen.
- **Rechtsklick** öffnet ein Menü: Passpunkt setzen, Ziel in einem Bereich suchen, Kamerabild schärfen und weitere.
- **Andere Standpunkte** erscheinen als Kugeln im Bild, mit Name und Entfernung. Größe und Farbe richten sich nach Optionen > Darstellung > Standpunkte (Durchmesser, Farbe des Standpunkts); die Kugeln wirken mit der Entfernung kleiner, sind aber mindestens so groß, dass man sie anklicken kann. **Doppelklick auf eine Kugel** lädt die 360°-Ansicht dieses Standpunkts in dasselbe Fenster. Ein- und ausgeschaltet wird mit dem Haken **Standpunkte** oben links, mit der Taste **B** oder im Rechtsklick-Menü („Standpunkte anzeigen“); die Wahl bleibt gespeichert. Die Kugeln stehen immer vor dem Bild, auch wenn dazwischen eine Wand liegt. Standpunkte ohne bekannte Lage und ausgeblendete Standpunkte erscheinen nicht.
- Ziele des Standpunkts erscheinen als Ring mit Nummer (grün: erkannt, gelb: von Hand), solange ihr Haken im Projektbrowser gesetzt ist.
- **Ziel verschieben:** Eine Marke mit der linken Maustaste anfassen (der Mauszeiger wird zum Kreuz) und an die richtige Stelle ziehen. Beim Loslassen wird der neue Ort aus den Scanpunkten um die Stelle berechnet (Ebene, wie beim Setzen von Hand). Punktnummer und Kennung bleiben. Das Ziel gilt danach als von Hand gesetzt (gelb). Esc beim Ziehen bricht ab; liegt an der Stelle kein Scanpunkt, bleibt das Ziel, wo es war. Erst ab wenigen Pixeln Bewegung wird verschoben, ein Klick auf die Marke ändert nichts.

## Darstellung

Oben links im Fenster wählst du: **Kamera** (nur wenn der Scan ein Foto hat), **Scanpunkte RGB**, **Normalen**, **Intensität** und **Reflektivität (entfernungskorrigiert)**. Die Punktbilder werden beim ersten Wählen aus den Punkten des Standpunkts berechnet (Hintergrund-Thread). Ohne Intensitätswerte sind Intensität und Reflektivität ausgegraut.

**Reflektivität** ist Intensität mal Entfernung zum Quadrat. Reflektierende Zielmarken heben sich dadurch ab. Sie berücksichtigt weder den Auftreffwinkel noch eine im Scanner schon eingebaute Entfernungskorrektur; ist die Intensität schon korrigiert, ist „Intensität“ besser.

## Bildquelle

Hat die Datei ein Panoramabild, wird es dem Scan zugeordnet und im Projekt gespeichert. Sonst heißt der Eintrag „360°-Ansicht (aus Punkten)“ und das Bild wird aus den Scanpunkten berechnet. Aus Würfelseiten zusammengesetzte Panoramen entstehen in voller Bildauflösung (bis 12288 Pixel Breite).

## Grenzen

Mehr Schärfe als die Kamera des Scanners liefert, ist nicht möglich; zeigt das Foto eine Doppelkontur oder Weichheit, steckt sie schon in der Datei. Für die Zielerkennung ist die Punktintensität die bessere Grundlage. Das Bild ist nicht mit der 3D-Ansicht gekoppelt.

Siehe auch: [Kamerabild schärfen](topic:kamerabild-schaerfen), [Zielmarken](topic:zielmarken).
