# Schnitte

Reiter **Schnitte**. Ein Schnitt zeigt die Punkte einer waagerechten Scheibe von oben. Damit prüfst du auch die Registrierung: Die Färbung „nach Scan“ macht doppelte Wände sichtbar, wenn Scans gegeneinander versetzt sind.

## Anlegen
Schnitte > Horizontalen Schnitt anlegen … (`section.add`). Abgefragt werden Name, **Höhe Z** (Projektkoordinaten) und **Schnittbreite**. Zum Schnitt gehören alle Punkte, die höchstens die halbe Breite über oder unter der Ebene liegen.

## In der 3D-Ansicht
Die Schnittebene erscheint als halbtransparente Fläche mit den Rändern der Scheibe und einem gelben Pfeil in der Mitte.
- **Verschieben:** Am Pfeil oder an einem Rand der Fläche ziehen. Die Ebene bewegt sich in Z; ein offenes Schnittfenster folgt.
- **Doppelklick** auf die Fläche öffnet das Schnittfenster.
- Ebene aus- und einblenden: Schnitte > Schnitte verwalten ….

## Schnittfenster
Andockbar wie das 360°-Fenster. Oben stehen **Höhe**, **Breite** (beide änderbar, wirken auch auf die Ebene in der 3D-Ansicht), **Farbe** (nach Scan, Intensität, RGB, Höhe), Raster, Einpassen und „Bild speichern …“.
- Ziehen verschiebt die Ansicht, das Mausrad zoomt um den Mauszeiger, Doppelklick passt ein. Unten stehen die Koordinaten unter dem Mauszeiger.
- Die Legende zeigt die Scans in ihren Farben (mit dem aktuellen Namen).
- Das Fenster rechnet neu, wenn Höhe oder Breite sich ändern, Scans ein- oder ausgeblendet werden oder eine Registrierung angewendet wird.
- Bei sehr dichten Scheiben werden höchstens 40 Millionen Punkte gezeigt; dann die Breite verkleinern.

## Befehle
`section.add`, `section.open` (Schnitt anzeigen), `section.width` (Schnittbreite ändern), `section.manage` (verwalten, löschen). Schnitte werden im Projekt gespeichert (Format 17).

## Schnelles Verschieben

Das Schnittfenster sammelt die Punkte nicht nur für die Scheibe selbst, sondern für ein etwas dickeres Band (Scheibe plus mindestens 1,5 m Rand) und hält sie im Speicher. Verschieben Sie die Ebene innerhalb dieses Bandes oder ändern die Breite, erscheint der Schnitt sofort. Verlassen Sie das Band oder ändern sich Scans, Sichtbarkeit oder Registrierung, wird die Darstellung gelöscht, im Fenster erscheint „Schnitt wird aufgebaut …“, und das Band wird neu gesammelt. Wird das Band zu groß (über 12 Mio. Punkte), wird nur die Scheibe selbst gesammelt; dann ist jede Verschiebung ein Neuaufbau.

Das Sammeln läuft parallel: jeder Scan wird in einem eigenen Arbeitsfaden durchsucht (höchstens so viele gleichzeitig wie Prozessorkerne), danach werden die Teilergebnisse zusammengeführt.

## Echtzeit und Projektbrowser

Passen alle sichtbaren Scans zusammen in den Speicher (bis 60 Mio. Punkte, etwa 1 GB), baut das Schnittfenster beim ersten Öffnen einmalig einen nach Höhe sortierten Gesamtindex auf. Danach erscheinen Verschieben und Breitenänderungen in Echtzeit, ohne Neuaufbau – wie beim Zuschneiden einer Ansicht. Erst wenn sich Scans, Sichtbarkeit oder Registrierung ändern, wird neu aufgebaut. Bei größeren Projekten bleibt es bei dem dickeren Band bzw. der Scheibe selbst (siehe oben).

Im Projektbrowser gibt es den Eintrag **Schnitte**: Doppelklick öffnet das Schnittfenster, der Haken blendet die Ebene in der 3D-Ansicht ein und aus, per Rechtsklick lässt sich der Schnitt umbenennen, in der Breite ändern oder löschen und ein neuer anlegen. Neue Schnitte heißen vorgeschlagen „Schnitt-1“, „Schnitt-2“ usw.

## Punkte aus der Ansicht, volle Auflösung

Bei sehr großen Projekten (z. B. 136 Mio. Punkte) wäre das Sammeln aus allen Scans viel zu langsam. Das Schnittfenster übernimmt deshalb standardmäßig die Punkte, die die 3D-Ansicht gerade zeigt. Sie liegen schon im Speicher und werden nur nach Höhe sortiert (Sekunden). Danach lassen sich Höhe und Breite in Echtzeit ändern. Die Auflösung entspricht der Ansicht (bei großen Projekten abgestufte Dichte, nur sichtbarer Bereich). Mit **Aus Ansicht** übernehmen Sie den aktuellen Stand der Ansicht erneut, zum Beispiel nach Zoomen auf einen Bereich; nach Registrierung oder Ein- und Ausblenden von Scans geschieht das nach etwa 2,5 s automatisch. **Volle Auflösung** sammelt alle Punkte der Scans (genauer, bei sehr großen Projekten aber Minuten).


## Größe und Breite in der 3D-Ansicht ändern

Die Schnittebene lässt sich wie der Quader einer Ansicht in der Größe ändern:
- **Ränder und Ecken der Ebene** (hellorange Rechteck) ziehen: ändert die horizontale Ausdehnung. Eine Ecke verschiebt zwei Seiten gleichzeitig. Das Schnittfenster zeigt nur die Punkte innerhalb dieser Ausdehnung und folgt beim Ziehen.
- **Obere oder untere Begrenzung der Scheibe** (die beiden Rechtecke über und unter der Ebene) ziehen: ändert die Schnittbreite, die Ebene bleibt in der Mitte. Der Wert steht im Schnittfenster und lässt sich dort wie bisher eintippen.
- **Gelber Pfeil** in der Mitte: Ebene in Z verschieben.

Ohne eigene Ausdehnung gilt die ganze Szene. **An Ansicht anpassen** (Schnitte-Reiter, Schnittfenster und Rechtsklick im Projektbrowser) setzt die Ausdehnung auf die Ausdehnung der gerade angezeigten Punkte, zum Beispiel nach dem Zuschneiden der Ansicht mit einem Quader. **Ganze Szene** hebt die eigene Ausdehnung wieder auf. Die Ausdehnung wird im Projekt gespeichert (Projektformat 18).

## Horizontale Flächen und Punkte ohne Normale im Schnittfenster

Die beiden Schalter im Schnittfenster blenden wie in der 3D-Ansicht Punkte auf waagerechten Flächen und Punkte ohne berechenbare Normale aus. Die Normalen werden beim ersten Einschalten einmal im Hintergrund berechnet (Hinweis „Normalen werden berechnet …“), danach schalten sie sofort. Die Neigungsgrenze für „horizontal“ ist 15°.

### Kugeln und Aufziehen

In der 3D-Ansicht hat die Schnittebene Kugeln als Griffe (wie der Quader einer Ansicht): **orange Kugeln** an den Seitenmitten und Ecken ändern die Ausdehnung, **blaue Kugeln** über und unter der Ebene (am rechten Rand) ändern die Schnittbreite. Bei sehr dünner Scheibe sind die blauen Kugeln ausgeblendet; dann geht die Breite im Schnittfenster. Die Ränder lassen sich weiterhin direkt ziehen.

Im Schnittfenster setzt **Aufziehen** (oder gedrückte Umschalttaste beim Ziehen) die Ausdehnung des Schnitts: Rechteck mit der Maus aufziehen, beim Loslassen gilt es als neue Ausdehnung (mit Maßangabe beim Ziehen). Die Ausdehnung steht gestrichelt im Fenster. **Horizontale Flächen** und **Punkte ohne Normale** lassen sich getrennt ausblenden (zwei eigene Schalter, unabhängig von der 3D-Ansicht).

## Scan im Schnitt wählen

Ein Klick auf einen Punkt im Schnittfenster wählt den zugehörigen Scan (Strg+Klick schaltet einzelne Scans um, Klick ins Leere hebt die Auswahl auf). Die Auswahl gilt überall: der Scan ist im Projektbrowser und in der 3D-Ansicht gewählt. In der Legende des Schnitts ist er hinterlegt und fett und steht ganz oben; im Farbmodus „nach Scan“ werden die nicht gewählten Scans abgedunkelt. Wählst du Scans im Projektbrowser oder in der Ansicht, folgt das Schnittfenster ebenso.

## Schnitte im Registrierungsbericht

Beim Anwenden einer Registrierung nimmt der PDF-Bericht zu jedem vorhandenen Schnitt (waagerecht und senkrecht) eine Seite mit zwei Bildern auf: **Vorher** und **Nachher**, im gleichen Ausschnitt, jeder Scan in einer eigenen Farbe. Passen die Scans, liegen die Wände deckungsgleich; ein Versatz zeigt sich als doppelte Linie. Die Bilder entstehen aus den Scans selbst (unabhängig von der Ansicht, grobe Stufen zuerst, bis etwa 3 Mio. Punkte je Bild, vorher und nachher gleichzeitig) und brauchen bei großen Projekten etwas Zeit. Unter Optionen > Registrierung lässt sich das mit „Schnitte in den Registrierungsbericht aufnehmen“ abschalten. Legt Schnitte vor der Registrierung an (Höhe, Breite und Ausdehnung wählen), damit sie im Bericht erscheinen.

## Scans bewegen und drehen – mit Vorschau

**Vorschau in Echtzeit:** Ziehst du in der 3D-Ansicht einen gewählten Scan am Gizmo (verschieben oder drehen), zeigen alle geöffneten Schnittfenster die Bewegung sofort mit. Die Vorschau gilt nur für den Anteil in der Ebene des Schnitts (X und Y, bei Drehungen um andere Achsen als Z näherungsweise); beim Loslassen wird die Bewegung angewendet. Danach rechnet das Fenster die Punkte der bewegten Scans selbst um die geänderte Lage um (auch nach Dialog, Best-Fit oder Rückgängig); es braucht dafür weder die 3D-Ansicht noch einen Neuaufbau und ist sofort fertig.

**Im Schnittfenster selbst:** Wähle bei „Maus“ **Scan verschieben** oder **Scan drehen**. Ziehen auf einem Punkt bewegt den zugehörigen Scan (Standpunkt) in der Ebene des Schnitts, bei gewählten Scans alle gemeinsam; Ziehen ins Leere verschiebt weiter die Ansicht, ebenso Umschalt+Ziehen. Beim Drehen ist der Drehpunkt der Standpunkt des gegriffenen Scans; während des Ziehens steht der Betrag (Verschiebung in m, Drehung in gon oder Grad nach der Einstellung) im Fenster. Beim Loslassen wird die Bewegung wie mit dem Gizmo angewendet, ein Strg+Z macht sie rückgängig. Festgehaltene Scans und Scans mit „Horizontale beibehalten“ (nur Drehung um Z ist dort erlaubt) werden nicht bewegt.


## Aktualisieren im Hintergrund

Muss das Fenster tatsächlich neu lesen (Knöpfe **Aus Ansicht** und **Volle Auflösung**, neu eingeblendete Scans, bei sehr großen Projekten eine andere Scheibe), bleibt die bisherige Darstellung stehen; oben rechts steht „Wird aktualisiert …“. Kommt in der Zwischenzeit eine weitere Änderung (Ebene verschieben, Scan bewegen), wird der laufende Auftrag verworfen und neu gestartet, die Anzeige nimmt die Änderung trotzdem sofort an. Das Ausblenden von Scans wirkt sofort, ohne Neuaufbau.

## Vertikaler Schnitt (Längs- und Querschnitt)

**Schnitte > Vertikalen Schnitt anlegen …** (Befehl `section.addvertical`, auch Rechtsklick auf „Schnitte“ im Projektbrowser) legt eine **senkrechte Schnittebene** an. Sie schneidet die Punktwolke in einer lotrechten Scheibe; das Schnittfenster zeigt die **Seitenansicht**: waagerecht die Länge entlang der Schnittlinie, senkrecht die Höhe. Man schaut in Richtung der Normale der Ebene (bei 0° in Richtung +Y); **von hinten** spiegelt die Ansicht.

**Lage:** Die Ebene hat einen Mittelpunkt (X, Y), einen **Winkel um die Z-Achse** (0° = Schnittlinie parallel zur X-Achse, 90° = parallel zur Y-Achse, gegen den Uhrzeigersinn von oben gesehen), Länge, Höhe von/bis und die Schnittbreite (Dicke der Scheibe quer zur Ebene). Alles steht im Schnittfenster als Eingabefelder und wird im Projekt gespeichert (Projektformat 19).

**Ausrichten:** Im Schnittfenster, im Rechtsklickmenü des Schnitts im Projektbrowser und mit dem Befehl **Senkrechten Schnitt ausrichten …** (`section.align id=C0001 achse=x|y`) gibt es **An X ausrichten** (0°) und **An Y ausrichten** (90°); **+90°** wechselt zwischen Längs- und Querschnitt. Der Mittelpunkt bleibt dabei.

**In der 3D-Ansicht** hat die Ebene Griffe (Kugeln und Pfeil):
- **Cyane Kugel** in der Mitte: Ebene in X und Y verschieben.
- **Gelber Pfeil** quer zur Ebene: Ebene in Blickrichtung vor- und zurückschieben (Position im Schnitt ändern, ohne zu drehen).
- **Grüne Kugel** über der Oberkante: Ebene um die **Z-Achse drehen**. Drehpunkt ist die Mitte der Fläche; bei 0°, 90°, 180° und 270° (±1,5°) **rastet** sie ein, so liegt sie genau an der X- oder Y-Achse.
- **Orange Kugeln** an den Seiten (Länge) und an Unter- und Oberkante (Höhe).
- Doppelklick auf die Fläche öffnet das Schnittfenster. Während des Ziehens folgt das Fenster; gespeichert wird beim Loslassen.

**Schnittfenster:** Maus links verschiebt die Ansicht, Mausrad zoomt, Doppelklick passt ein. **Aufziehen** (oder Umschalt+Ziehen) setzt Länge und Höhe als Rechteck; **An Punkte anpassen** setzt sie auf die Ausdehnung der Punkte in der Scheibe. Farbe: nach Scan (prüft die Registrierung), Intensität, RGB, Höhe oder **Abstand zur Ebene** (zeigt, wie weit Punkte vor oder hinter der Ebene liegen, z. B. um Ebenheit zu prüfen). Raster und Maßstab; die Länge wird vom linken Rand der Fläche gezählt, die Höhe ist Z in Projektkoordinaten.

**Punkte:** Quelle sind die Punkte, die die 3D-Ansicht gerade zeigt (schnell, in deren Auflösung); **Aus Ansicht** liest sie neu. Das Zeichnen läuft im Hintergrund auf mehreren Kernen, die bisherige Darstellung bleibt dabei stehen. Wird ein Scan bewegt (Gizmo oder Registrierung), folgt das Fenster mit Vorschau und rechnet die Punkte danach selbst um.

**Noch nicht für senkrechte Schnitte:** volle Auflösung aus den Scans, Ausblenden horizontaler Flächen, Wählen von Scans per Klick, Scans im Fenster verschieben.

**Im Registrierungsbericht** erscheint auch der senkrechte Schnitt (im Grundriss ist jeder senkrechte Schnitt als orange gestrichelte Linie mit Name, Winkel und Blickrichtungspfeil eingetragen, in der Seitenansicht jeder waagerechte Schnitt als blaue Höhenlinie): Seitenansicht vorher/nachher im Ausschnitt der Ebene (Länge × Höhe), jeder Scan in eigener Farbe.

## Namen neuer Schnitte

Neue Schnitte heißen vorgeschlagen **Horizontal-Schnitt-1, -2 …** bzw. **Vertikal-Schnitt-1, -2 …** (je Art eigene Nummer). Den Anfang des Namens stellst du unter **Optionen > Schnitte** ein (`sections/namePrefixH`, `sections/namePrefixV`); im Anlegen-Dialog lässt sich der Name weiter ändern.

**Dauer nach der Registrierung:** Die Schnittbilder werden erst nach dem Anwenden berechnet, also nachdem der Fortschrittsbalken fertig ist. Die Statusleiste zeigt „Schnittbilder … (1 von 2: Name)“; im Ergebnis steht, wie viele Sekunden das gedauert hat. Wer das nicht braucht, schaltet es unter Optionen > Registrierung ab.

**Schnitt liegt plötzlich neben den Punkten?** Schnitte stehen in Projektkoordinaten. Verschiebt etwas die Scans weit (z. B. das Skript „Zufallsstörung“, das die Scans auf die Lage beim Import zurücksetzt, oder Strg+Z einer Registrierung), liegt ein Schnitt danach womöglich leer daneben; im Schnittfenster steht dann „0 Punkte in der Scheibe“. Strg+Z holt die alte Lage zurück; **An Ansicht anpassen** (Rechtsklick auf den Schnitt im Projektbrowser) setzt beim senkrechten Schnitt Mitte, Länge und Höhe neu auf die gezeigten Punkte (der Winkel bleibt).

## Schnitte und Koordinatensystem

Schnitte orientieren sich am **aktiven Koordinatensystem** (siehe Thema „Koordinatensysteme“): Beim Anlegen gelten Ausrichtung, Winkel, Mitte und Höhen in diesem System, „An X/Y ausrichten“ und das Einrasten der Drehkugel beziehen sich auf dessen Achsen. Intern bleiben die Schnitte in Projektkoordinaten; ein anderes System verschiebt sie nicht, es ändert nur die angezeigten Werte.

## Ausschnitt aus einem Schnitt

In beiden Schnittfenstern legt **„Ausschnitt anlegen“** einen Ausschnitt an, der **nur die Punkte des Schnitts** enthält: beim waagerechten Schnitt die Ausdehnung des Schnitts (ohne eigene Ausdehnung die ganze Szene) mit der Höhe ± Breite/2, beim senkrechten Schnitt die Scheibe (Länge, Höhe, Breite), gedreht wie der Schnitt. Der Ausschnitt trägt den Namen des Schnitts, wird sofort in der 3D-Ansicht gezeigt und steht im Projektbrowser unter „Ausschnitte“.

## Farben der Schnittebenen und Blickrichtung umkehren

Unter **Optionen > Darstellung > Schnitte** stellen Sie für **waagerechte** und **senkrechte** Schnitte getrennt eine feste Farbe der Schnittebenen in der 3D-Ansicht ein (unabhängig von der Blickrichtung). Mit **Schnittfarbe nach Flächennormale** (ebenfalls getrennt je Schnittart) bekommen die Ebenen stattdessen die Farbe der Normalen (Optionen > Darstellung > Normalenfarben), die in die **Blickrichtung** des Schnitts zeigt: Ein waagerechter Schnitt schaut von oben, seine Normale zeigt also nach unten (−Z); ein senkrechter Schnitt schaut in Richtung seiner Normalen. Zwischenrichtungen mischen die Farben.

Die Blickrichtung lässt sich je Schnitt **umkehren**: Rechtsklick auf den Schnitt im Projektbrowser > **Blickrichtung umkehren**, im Ribbon/Menü Schnitte > **Blickrichtung des Schnitts umkehren …** oder mit **von hinten** im Schnittfenster eines senkrechten Schnitts. Die Einstellung wird mit dem Projekt gespeichert (Befehl `section.flip id=C0001`).

## Blickrichtungs-Pfeile an den Ecken

In der 3D-Ansicht zeigt jede Schnittebene an ihren vier Ecken kleine Pfeile in Blickrichtung des Schnitts; die Pfeilspitze liegt auf der Ecke, die Farbe entspricht der Schnittfarbe. Unter **Optionen > Darstellung > Schnitte** lassen sich die Pfeile ausblenden (**Blickrichtungs-Pfeile an den Ecken**) und ihre Länge in Prozent der kürzeren Seite einstellen. Kehren Sie die Blickrichtung um, drehen sich die Pfeile mit.

## Ein Fenster je Schnittart, nur sichtbare Punkte

Es gibt nur **ein Fenster für waagerechte** und **ein Fenster für senkrechte** Schnitte (geneigte Schnitte bekommen später ein drittes). „Schnittfenster öffnen“ für einen anderen Schnitt derselben Art ersetzt den Inhalt dieses Fensters; der vorherige Schnitt wird ausgeblendet, das Fenster behält seinen Platz.

Im Modus „Auflösung der Ansicht“ zeigt das Schnittfenster **nur die Punkte, die auch in der 3D-Ansicht gezeichnet werden**: ausgeblendete Horizontalflächen, Punkte ohne Normale, ausgeblendete Klassen und der Papierkorb fehlen auch im Schnitt. Ändern Sie diese Einstellungen, füllt sich das Fenster automatisch neu. In „Volle Auflösung“ (alle Scans) gilt das Ausblenden von Horizontalflächen und Normalen nicht.
