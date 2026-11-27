# Ansicht und Farbmodi

## Farbmodus

Ansicht > Farbmodus färbt die Punkte. Der gewählte Modus wird gemerkt (Optionen > Darstellung > Punktwolke > Farbmodus beim Laden) und beim nächsten Laden wieder verwendet, sofern die Daten ihn tragen:

- **RGB:** Farben aus dem Scan oder den Kamerabildern.
- **Intensität:** Stärke des zurückgeworfenen Laserlichts.
- **Scannerstandpunkt:** jeder Scan hat seine eigene Farbe.
- **Normalen:** Farbe nach der Richtung der Fläche, bezogen auf den Standpunkt: Die Normale jedes Punkts zeigt zu seinem Scanner hin, deshalb haben auch gegenüberliegende Seiten verschiedene Farben. Standard: nach oben (Böden) blau, nach unten (Decken) gelb, +X rot, −X orange, +Y grün, −Y türkis; schräge Flächen mischen die Farben, Punkte ohne Nachbarn sind grau. Die sechs Farben stehen unter Optionen > Darstellung > Normalenfarben. Die Normalen werden aus den angezeigten Punkten geschätzt (rund 3 Sekunden je 10 Millionen Punkte). Ist der Standpunkt eines Punkts nicht bekannt, zählt nur die Achse (Richtung +).
- **Farbe nach Klasse:** Boden, Bauten, Vegetation, Überirdisch (siehe Klassifizierung; die Farben sind änderbar).
- **Reflektivität (entfernungskorrigiert):** Intensität mal Entfernung zum Quadrat. Reflektierende Zielmarken heben sich ab. Braucht Intensität und Standpunktzuordnung.

## Projektion

Ansicht > Zentral-/Parallelperspektive. Bei der Parallelperspektive hängt der Maßstab nicht vom Abstand ab, Parallelen bleiben parallel; das Mausrad ändert den Maßstab.

## Navigationswürfel und Standardansichten

Oben rechts steht ein Würfel, der sich mit der Kamera dreht. Ein Klick auf eine Fläche, Kante oder Ecke richtet die Ansicht aus. Ziehen mit gedrückter Maustaste dreht. Die Z-Achse zeigt nach oben. Standardansichten sind auch im Menü Ansicht und mit den Tasten X, Y, Z (mit Alt: von der Gegenseite) erreichbar, siehe [Tastenkürzel](topic:tastenkuerzel).

Die **Horizontfläche** (halbtransparente waagerechte Ebene mit Gitter) schaltet die Taste P ein und aus.

## Horizontale Flächen ausblenden

**Ansicht > Horizontale Flächen ausblenden** (Befehl `view.hideHorizontal`) lässt Punkte auf waagerechten Flächen – Boden, Decken, Tischplatten – verschwinden. Wände, Stützen, Rohre und Einbauten sind dann frei sichtbar, auch in der Draufsicht und im Schnitt.

- Erkannt wird über die Flächennormale: Der Punktbestand wird in kleine Zellen geteilt, je Zelle wird die Normale berechnet. Eine Zelle gilt als horizontal, wenn sie **eben** ist und ihre Normale höchstens um die **Neigungstoleranz** von der Senkrechten (Z-Achse) abweicht. Kanten, Ecken und unregelmäßige Flächen (Bewuchs, Maschinen) bleiben sichtbar.
- Die **Neigungstoleranz** (Standard 15°) steht unter Optionen > Darstellung > Horizontale Flächen. Mit größeren Werten verschwinden auch Rampen und flache Dächer.
- Die Punkte bleiben in der Punktwolke erhalten, sie werden nur nicht gezeichnet. Daten, Registrierung und Export ändern sich nicht.
- In der Befehlszeile: `horizontal ein`, `horizontal aus`, `horizontal ein angle=25`.
- **Punkte ohne Normale ausblenden** (Ansicht > Punkte ohne Normale ausblenden, Befehl `view.hideNoNormal`, Befehlszeile `ohnenormale ein`) ist ein eigener Schalter, der mit dem obigen kombiniert werden kann. Er blendet Punkte aus, für die sich keine Flächennormale berechnen lässt, weil in ihrer Umgebung zu wenige Nachbarn liegen: vereinzelte Punkte, Streupunkte, Rauschen, Reflexe an Glas. Die Punkte bleiben erhalten.
- Die Berechnung gehört zur Szene und läuft mit dem Aufbau der Ansicht; bei sehr großen Szenen dauert der Aufbau dadurch etwas länger.

## Standpunkte und Punkte

- Jeder Scanner wird als transparente **Kugel** gezeigt. Doppelklick öffnet die [360°-Ansicht](topic:ansicht-360).
- Die Zahl der gezeichneten Punkte ist begrenzt (Standard 10 Millionen, Optionen > Darstellung > Punktwolke). Die Statusleiste zeigt, wie viele der vorhandenen Punkte gezeichnet werden.
- Der Regler rechts unten in der Statusleiste ändert die **Punktgröße**. „Dynamisch“ vergrößert die Punkte, wenn sie auf dem Bildschirm weit auseinanderliegen. Die Größe wird kurz nach dem Ende der Kamerabewegung aus den gerade gezeigten Punkten berechnet, auch bei großen Projekten mit Nachladen (nicht erst nach dem Neuaufbau der Auswahl). Bei sehr hoher Punktzahl liegt der gemessene Abstand fast überall bei etwa 1 px; dann wählen Sie unter Optionen > Darstellung > Punktwolke das Verfahren **Datenabstand und Zoom**: Die Größe folgt dem echten Punktabstand der Daten und der Entfernung (weit weg Größe 1, nah dran größer) und reagiert sofort. Die Ausdünnung (wie viele der vorhandenen Punkte gezeigt werden) wird dabei eingerechnet, damit derselbe Faktor (Richtwert 1) bei großen und kleinen Projekten passt. Die Größe stellen Sie dann mit dem Faktor, der kleinsten und der größten dynamischen Punktgröße ein.
- Große Szenen werden im Hintergrund aufgebaut; die alte Ansicht bleibt bedienbar. Unten steht „Ansicht wird aufgebaut … NN %“.

## Ansicht neu aufbauen (Notfall)

Sieht die Ansicht verwaschen, durchsichtig oder lückenhaft aus, hilft **Ansicht > Ansicht neu aufbauen** (Taste **F5**, Befehl `view.rebuild`). Der Befehl schaltet die Filter „Horizontale Flächen ausblenden“ und „Punkte ohne Normale ausblenden“ aus, zeichnet die Szene neu und berechnet die Auswahl der angezeigten Punkte aus den Daten neu. Mit `view.rebuild filter` bleiben die Filter dagegen wie eingestellt. Die Punktdaten selbst werden nie verändert.

## Drehen nur um die Z-Achse (Drehteller)

**Ansicht > Drehen nur um Z-Achse** (Befehl `view.turntable`, auch unter Optionen > Darstellung > Navigation) beschränkt das Drehen mit der Maus und mit dem Navigationswürfel: Die Ansicht dreht nur um die senkrechte **Z-Achse** und um die **waagerechte Achse parallel zum Bildschirm** (Neigen). Die Platte bleibt immer waagerecht, ein Kippen zur Seite gibt es nicht. Beim Neigen stoppt die Ansicht kurz vor der Draufsicht und der Untersicht. Beim Einschalten wird eine schräge Ansicht einmal ins Lot gestellt. Ausgeschaltet dreht die Ansicht wieder frei.

## Haken an Schaltern

Schalter in Menüs und im Ribbon zeigen, ob sie aktiv sind: im Menü mit einem Haken, im Ribbon als gedrückte Schaltfläche. Das gilt für die Filter (Horizontale Flächen, Punkte ohne Normale), Horizontfläche, Parallelperspektive, Drehen nur um Z-Achse, die Farbmodi (der gewählte hat den Haken), Projektbrowser, Auswahlleiste sowie Scan picken und Scans per Fenster. Eigene Befehle (`CommandDescriptor::isChecked`) können dasselbe.
