# Eigenschaften

Das Fenster **Eigenschaften** (Ansicht > Eigenschaften, **Strg+1**) zeigt die Eigenschaften des Objekts, das im Projektbrowser gewählt ist, ähnlich der Eigenschaftenpalette in AutoCAD. Es sitzt zuerst rechts, lässt sich per Ziehen oder Doppelklick auf die Titelleiste frei schweben lassen oder an einer anderen Seite andocken und bleibt für alle Objektarten dasselbe Fenster.

Die Überschrift nennt Art und Name des Objekts. Darunter stehen **Kategorien** (zum Auf- und Zuklappen) mit Zeilen „Eigenschaft | Wert“. Zeilen mit Eingabefeld sind **änderbar**: Wert eintippen und mit Enter oder durch Klick in ein anderes Feld bestätigen, Haken und Auswahllisten wirken sofort. Zeilen ohne Eingabefeld sind nur zur Anzeige (Text lässt sich kopieren). Das Mausrad ändert Werte nur im Feld mit Fokus, sonst blättert es die Liste.

## Was angezeigt wird

- **Scan:** Name (änderbar), Kennung, Quelldatei, Format, Sichtbar; Punktzahl, Speicherung, Farbe/Reflektivität vorhanden, Klassifizierung, Papierkorb, Ausdehnung in Projektkoordinaten; **Lage**: Standpunkt X/Y/Z (änderbar, verschiebt den ganzen Scan), Drehung um Z, Neigung, Festgehalten, Horizontale beibehalten, Registriergruppe und die **Korrekturparameter** der Transformationsart (Verschiebung, Drehwinkel in gon oder Grad wie im Transformationsfenster; änderbar, solange der Scan nicht festgehalten ist); Standpunkt: Name, Kennung, 360°-Bild, Position beim Import.
- **Ordner:** Name (änderbar), Anzahl Scans, Punkte gesamt, Ausdehnung.
- **Gesamt:** Scans, Punkte, Ausdehnung, was gerade angezeigt wird.
- **Ausschnitt:** Name, Gruppe, „Im Hauptfenster angezeigt“; **Mitte X/Y/Z, Größe X/Y/Z und Drehung** (alles änderbar, Projektkoordinaten), Grundfläche, Volumen und die **Zahl der Punkte im Ausschnitt** (Doppelklick auf die Zeile zählt im Hintergrund, danach mit Anteil an allen Punkten; für denselben Quader bleibt das Ergebnis gemerkt. Das Zählen geschieht nur auf Wunsch, weil es die Octree-Dateien liest und die Ansicht bremsen kann).
- **Ausschnittgruppe:** Name, Anzahl, alle anzeigen, Gesamtausdehnung.
- **Schnitt:** Name, Art, in der 3D-Ansicht zeigen, Höhe bzw. Mitte, Richtung, Länge und Höhenbereich, Schnittbreite, eigene Ausdehnung (alles änderbar).
- **Koordinatensystem:** Name, aktiv, Ursprung, Drehung, Neigung, Rollen (das Standardsystem ist nicht änderbar).
- **CAD-Linie:** Name, Layer, geschlossen, Punktzahl, Länge, Anfang und Ende.
- **Registriergruppe:** Name, Mitglieder, Punkte, Festgehalten und die Gruppentransformation.
- **Mehrfachauswahl:** Anzahl, bei Scans die Summe der Punkte, die Ausdehnung und ein gemeinsamer Haken „Alle sichtbar“.

Änderungen wirken wie über die jeweiligen Befehle (Registrierung, Rückgängig, Projekt als geändert markiert); lehnt ein Befehl die Änderung ab (zum Beispiel bei einem festgehaltenen Scan), zeigt das Fenster wieder den alten Wert und meldet es in der Statuszeile.
