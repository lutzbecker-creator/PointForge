# Ansicht begrenzen (Quader) und Ausschnitte

Mit **Q** (oder Ribbon Ansicht > Ansichten > „Begrenzungsquader anzeigen/bearbeiten“) zeichnest du einen achsenparallelen Quader um die Punktwolke.

- Die Flächen lassen sich mit der Maus ziehen, der ganze Quader lässt sich verschieben.
- **Strg + linke Maustaste ziehen** dreht den Quader um die Hochachse (am besten in der Draufsicht).
- Beim Ziehen zeigt die Ansicht sofort nur die Punkte im Quader. Beim Loslassen werden die Punkte neu gewählt; bei Octree-Datensätzen werden nur Knoten im Quader geladen.
- „Ausschnitt aus Quader speichern“ legt den Quader als **Ausschnitt** ab.
- **Noch einmal „Begrenzungsquader anzeigen/bearbeiten“** (oder **Q**) blendet den Quader aus. Wurde kein Ausschnitt gespeichert, kehrt die Anzeige zur **vorherigen Ansicht** zurück (Gesamt oder die vorher eingeschalteten Ausschnitte). Beim Einschalten übernimmt der Quader die **Ausmaße der gerade angezeigten Ansicht** (bei „Gesamt“ die ganze Punktwolke, bei mehreren eingeschalteten Ausschnitten der Quader um alle). Wurde der Quader als Ausschnitt gespeichert oder wird ein Ausschnitt gewählt, bleibt diese Ansicht eingeschaltet.

## Gruppe „Ausschnitte“ im Ribbon (Reiter Ansicht)

- **Gesamt / Ausschnitt** (Aufklappknopf): zeigt, was gerade angezeigt wird („Gesamt“, der Name des Ausschnitts oder „n Ausschnitte“). Das Menü enthält **Gesamt** und die gespeicherten Ausschnitte in der Struktur des Projektbrowsers: Gruppen als Untermenü (mit „Alle der Gruppe anzeigen“), Ausschnitte ohne Gruppe darunter.
- **Begrenzung:** schaltet den Begrenzungsquader ein und aus (wie **Q**).
- **Ausschnitt ändern:** ersetzt den Quader des gezeigten Ausschnitts durch den aktuellen Begrenzungsquader.
- **Neuer Ausschnitt:** legt den aktuellen Begrenzungsquader als Ausschnitt ab.
- Diese beiden Knöpfe sind nur aktiv, solange die **Begrenzung** angezeigt wird (sonst grau). Nach dem Anklicken wird die Begrenzung wieder ausgeblendet.
- **Ausschnitt aus Ansicht:** legt aus dem, was gerade **im Bild zu sehen** ist, einen neuen Ausschnitt an (Quader um die sichtbaren Punkte; Fenstergröße und Zoom bestimmen ihn). Punkte, die gerade nicht gezeichnet werden (ausgeblendet oder von einer Begrenzung abgeschnitten), zählen nicht mit. Ist genau ein gedrehter Ausschnitt zu sehen, hat der neue Quader dieselbe Drehung und schließt die sichtbaren Punkte enger ein. Er wird sofort angezeigt. Solange die Begrenzung angezeigt wird, ist der Knopf grau.

**Auf World zoomen** (Ribbon Ansicht > Ausrichtung/Ausdehnung) zoomt so, dass der **aktuelle Ausschnitt** das Bild füllt (mehrere eingeschaltete Ausschnitte: alle zusammen; bei „Gesamt“ die ganze Punktwolke). Die Blickrichtung bleibt.

## Ausschnitte im Projektbrowser

Unter **Ausschnitte** steht **Gesamt** (die ganze Punktwolke) und darunter die gespeicherten Ausschnitte.

- Ein Klick auf den Namen zeigt nur diese Ansicht. Mit mehreren **Häkchen** zeigt die Ansicht die Vereinigung aller gewählten Quader.
- **Mehrere markieren** (Strg/Umschalt + Klick): das Häkchen eines markierten Eintrags schaltet alle markierten Ausschnitte (und Gruppen) gleichzeitig ein oder aus. Ist **Gesamt** mit markiert, zeigt das Einschalten nur Gesamt.
- **Gruppen:** Ausschnitte lassen sich auf eine Gruppe ziehen, Rechtsklick > „Neue Gruppe …“ oder „In Gruppe verschieben“. Das Häkchen einer Gruppe schaltet alle Ausschnitte darin.
- **Kopieren, umbenennen, löschen** per Rechtsklick; „Quader durch aktuellen Quader ersetzen“ überschreibt einen Ausschnitt.
- Ausschnitte und Gruppen werden im Projekt gespeichert; welche Ausschnitte gerade eingeschaltet sind, nicht.

## Ausschnitte in 3D wählen

Ribbon Ansicht > Ausschnitte > **„3D Auswahl“** (Menü Ansicht > „Ausschnitte in 3D wählen“; der Knopf ist ein Schalter: eingeschaltet solange das Fenster offen ist, ein zweiter Klick schließt es) öffnet ein **eigenes 3D-Fenster, das sich andocken lässt** (zuerst frei schwebend; per Ziehen oder Doppelklick auf die Titelleiste andocken). Es zeigt eine grobe, ausgedünnte Vorschau der ganzen Punktwolke (der Berechnungsstand steht unten) und die Quader **aller gespeicherten Ausschnitte** (ohne „Gesamt“). Die Ansicht startet als Aufsicht.

Farben der Rahmen: **gelb** = gewählt, **grün** = gerade im Hauptfenster angezeigt, **orange** = übrige.

- **Auswahl über: Box** – einen Quader anklicken. **Umschalt** + Klick wählt mehrere (ein zweiter Klick auf einen gewählten nimmt ihn wieder heraus). Ein Klick **ins Leere** hebt die Auswahl auf. Liegen Quader übereinander, wählt ein weiterer Klick an derselben Stelle den nächsten. Drehen: linke Maustaste ziehen; Verschieben: rechte Taste; Zoom: Mausrad.
- **Auswahl über: Punktwolke** – mit der linken Maustaste ein Fenster über Punkte der Vorschau aufziehen (in der ganzen Tiefe). Neben „Punktwolke“ wählst du die Regel: **„Kleinste Box“** (Voreinstellung) oder **„Alle Boxen“** (alle Ausschnitte, in denen gewählte Punkte liegen, ohne automatisches Anzeigen). Bei „Kleinste Box“ gilt: Liegen **alle gewählten Punkte in einem Ausschnitt**, wird **nur dieser** gewählt und gleich im Hauptfenster angezeigt; passen mehrere, nimmt das Fenster den mit den **wenigsten Punkten insgesamt**. Sonst werden so wenige Ausschnitte wie nötig gewählt (bevorzugt solche mit wenig Punkten), die alle gewählten Punkte abdecken; Punkte außerhalb aller Ausschnitte zählen nicht. **Umschalt** fügt hinzu, **Strg** schaltet um, ein Klick ins Leere hebt die Auswahl auf. Drehen: mittlere Maustaste, Verschieben: rechte Taste.
- Der Schalter neben „Punktwolke“ wechselt das Fenster zwischen **Zentral- und Parallelperspektive** (Symbol zeigt den aktuellen Zustand; unabhängig vom Hauptfenster).
- **Auswahl anzeigen** schaltet die gewählten Ausschnitte im **Hauptfenster** ein (wie mehrere Haken im Projektbrowser).
- **Gesamt** zeigt im Hauptfenster wieder die ganze Punktwolke.

Das Fenster bleibt offen und folgt neuen, umbenannten oder gelöschten Ausschnitten. Es zeigt den Stand beim Öffnen; nach neu geladenen Daten schließen und neu öffnen.

Die Vorschau zeigt standardmäßig **dieselbe Punktzahl wie das Hauptfenster** (Optionen > Darstellung > Punktwolke > „Maximale Anzahl angezeigter Punkte“), also ein ebenso dichtes Bild. Unter **Punktzahl der 3D-Auswahl (Ausschnitte)** lässt sich eine kleinere Zahl einstellen, wenn die Vorschau bei sehr großen Projekten zu lange dauert (0 = wie das Hauptfenster).

## Ausschnitte als Raster erzeugen

Ribbon Ansicht > Ausschnitte > **„Rastern“** (auch im Menü Ansicht: „Ausschnitte als Raster erzeugen“) öffnet einen Dialog (er bleibt offen, du kannst den Quader weiter im Viewer bearbeiten).

- Oben stehen **Größe** und **Position** (untere Ecke) sowie die **Drehung** des Begrenzungsquaders. Du kannst die Werte eintippen oder den Quader im Viewer ziehen; beide Seiten bleiben abgeglichen.
- **„Untere linke Ecke“** setzt den Quader in die untere linke Ecke des beim Start der Funktion angezeigten Ausschnitts (linke Kante am kleinsten X, untere Kante am kleinsten Y, Boden am kleinsten Z); die Größe bleibt.
- Der Quader ist der **erste Ausschnitt**. Die weiteren Ausschnitte haben dieselbe Größe und folgen wie in einer Tabelle nach rechts (X des Quaders, Spalten) und nach oben (Y des Quaders, Zeilen). Ein gedrehter Quader dreht das ganze Raster mit.
- **Angrenzend:** die Ausschnitte stoßen lückenlos aneinander. **Mit Überlappung:** du gibst die Überlappung je Richtung in Metern oder in Prozent der Größe ein.
- **Anzahl** der Spalten und Zeilen von Hand, oder **„Automatisch bis zum Rand des Ausschnitts“ (der beim Start der Funktion angezeigte Ausschnitt, bei Gesamt die ganze Punktwolke)**.
- **Vorschau** zeigt die ganze Punktwolke (ausgedünnt) und alle zu erzeugenden Quader als orange Rahmen; sie folgt den Eingaben im Dialog. Noch einmal drücken beendet die Vorschau, dann ist der Quader wieder da.
- „Ausschnitte erzeugen“ legt alle Ausschnitte in einer neuen **Gruppe** an und **schließt das Fenster** (Name einstellbar, Ausschnitte heißen z. B. „Raster Z1 S2“ für Zeile 1, Spalte 2). Das ist **ein** Schritt für Rückgängig.

## Grenzen

- Standpunktkugeln und Horizontfläche werden nicht begrenzt.
- Bearbeiten (Zeichnen, Ziehen, Drehen) geht, solange höchstens eine Ansicht eingeschaltet ist. Sonst beginnt der Befehl mit einem neuen Quader.
- Gedreht wird nur um die Hochachse, nicht gekippt.

## Farben und Linienstärke der Rahmen

Unter **Optionen > Darstellung > Ansichtsboxen** stellen Sie die Rahmenfarben im Fenster „3D Auswahl“ ein (gewählt, im Hauptfenster angezeigt, sonst) sowie die Linienstärke der Rahmen. Die Rahmenfarbe „sonst“ und die Linienstärke gelten auch für die Rastervorschau.
