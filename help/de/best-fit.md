# Best-Fit-Registrierung

Der Best-Fit richtet die Scans aufeinander aus, über **Zielpunkte** mit gleicher Punktnummer und/oder direkt über die **Punktwolken** (ICP). Im Fenster (Registrieren > Best-Fit …) wählst du das Verfahren. „Zielpunkte verwenden“ ist ausgegraut, solange es keine Zielpunkte mit gleicher Nummer in mindestens zwei Scans gibt. Sind beide Verfahren gewählt, richten die Zielpunkte zuerst grob aus, danach verfeinert der ICP.

## Mit Sollkoordinaten (Georeferenzierung)

Gibt es [Sollkoordinaten](topic:sollkoordinaten), richtet der Best-Fit die Scans auf diese aus. Im Reiter **Passpunkte** des Fensters steht jeder Zielpunkt mit Messung, Sollkoordinaten, **Art** (Transformationspunkt oder nur Passpunkt) und dem Haken **Verwenden**. Zielpunkte ohne Sollkoordinaten stehen ebenfalls darin und dienen weiter der Ausrichtung der Scans untereinander (Haken abwählbar).

- **Transformationspunkt:** liegt fest auf den Sollkoordinaten; die Scans werden darauf ausgerichtet. Er zählt auch, wenn ihn nur ein Scan sieht. Echte Referenzscans (festgehalten) werden für die Lage dieses Punkts nicht herangezogen, die Sollkoordinaten gehen vor.
- **Nur Passpunkt:** geht nicht in die Berechnung ein. Nach der Rechnung zeigt die Tabelle seinen Restfehler gegen die Sollkoordinaten, als unabhängige Kontrolle.
- Der Haken **Sollkoordinaten verwenden** schaltet das alles ein oder aus. Aus: die Sollkoordinaten bleiben unbeachtet, die Zielpunkte richten die Scans nur untereinander aus.
- Wie viele Punkte nötig sind, richtet sich nach der Neigung: mindestens 2 (horizontale Scans) bzw. 3 Punkte je Scan, entweder Sollpunkte oder über andere Scans verbundene Zielpunkte, nicht auf einer Geraden.

### Gewichtung durch Standardabweichung

In der Spalte **σ mm** der Tabelle lässt sich je Zielpunkt eine Standardabweichung eingeben. Die Ausgleichung gewichtet dann mit 1 / σ²: ungenau bestimmte Punkte (großes σ) beeinflussen die Lage der Scans weniger. Ohne Eingabe gilt für alle Punkte derselbe Standardwert (1 mm), also gleiche Gewichte. Das Gewicht wirkt auf die Ausrichtung der Scans auf die Zielpunkte und, bei Zielpunkten ohne Sollkoordinaten, auf deren gemittelte Lage. Transformationspunkte mit Sollkoordinaten liegen weiter fest auf den Sollkoordinaten.

### Vorschau mit Restfehlern

**Anwenden** übernimmt das Ergebnis der letzten Vorschau, solange sich nichts geändert hat (Einstellungen, Art, Verwenden, σ, Sollkoordinaten, Lage der Scans); es wird dann nicht noch einmal gerechnet. Nach einer Änderung rechnet es neu.

**Vorschau** rechnet, ohne etwas zu verändern, und füllt die Tabelle mit den Restfehlern: **dX, dY, dZ** (Lage nachher minus Soll, mm) und **Rest** (3D). Ohne Sollkoordinaten ist „Rest“ der größte Abstand einer Beobachtung zum Mittel der Scans. Dazu kommen je Punkt die berechnete **Standardabweichung** der Lage in den Scans: **sX, sY, sZ** (je Richtung) und **s 3D** (gesamt), ab zwei Scans. Die Spalte **σ Eingabe** ist dagegen die vorgegebene Standardabweichung für die Gewichtung. Ausgeschlossene Ausreißer sind rot hinterlegt. Unter der Tabelle stehen für Transformationspunkte und Passpunkte getrennt: RMS (3D, X, Y, Lage, Höhe), größter Wert, die **Standardabweichung** der Restfehler gesamt und je Richtung (σX, σY, σZ, ab zwei Beobachtungen) und der mittlere Restfehler dX, dY, dZ (systematischer Anteil). Die Standardabweichung streut um den Mittelwert, der RMS enthält auch den mittleren Versatz. Der Reiter **Ergebnis** hat den ganzen Bericht.

Passt etwas nicht, Art oder Verwenden ändern (zum Beispiel einen Punkt mit großem Restfehler abwählen oder zur Kontrolle machen). Die Tabelle rechnet die Zielpunkte bei jeder Änderung (Art, Verwenden, Sollkoordinaten bearbeiten, Schalter „Sollkoordinaten verwenden“, Ausreißer-Grenze) sofort neu, ohne dass sich etwas an den Scans ändert. Die Punktwolken (ICP) rechnet nur **Vorschau** neu. Erst **Anwenden** verschiebt die Scans (ein Rückgängig-Schritt) und legt einen [PDF-Bericht](topic:berichte) im Projekt ab.

## Über die Punktwolken (ICP)

Zu den Punkten jedes beweglichen Scans wird in den anderen Scans der nächste Punkt gesucht und der Abstand zur Fläche dort minimiert. Die Scans werden reihum verbessert, bis sich nichts mehr bewegt. Der Suchradius schrumpft dabei vom Startwert auf den Endwert.

- **Startlage:** Der ICP braucht eine grobe Startlage. Abweichungen bis etwa in die Größe des Suchradius am Anfang (Standard 1 m) werden ausgeglichen. Liegen die Scans weiter auseinander, zuerst grob registrieren (Zielpunkte, Gizmo).
- **Überlappung:** Nur gemeinsam gesehene Flächen zählen. Scans mit zu wenig Überlappung werden nicht bewegt und im Bericht genannt; unter 10 % Überlappung warnt der Bericht.
- **Flächen:** Gebraucht werden Flächen in verschiedenen Richtungen (Boden, Wände, Pfeiler). In einem langen, gleichförmigen Gang ist die Verschiebung in Längsrichtung unsicher; der Bericht weist darauf hin.
- **Punktabstand:** Es werden nicht alle Punkte, sondern eine gleichmäßige Auswahl (Standard 5 cm Abstand) verwendet. Kleiner heißt genauer und langsamer.
- Scans mit „Horizontale beibehalten“ drehen sich nur um Z.

### Normalen zum Standpunkt ausrichten

Die Option **Normalen zum Standpunkt ausrichten (Richtung beachten)** ist im Fenster eingeschaltet (Standard). Jede berechnete Flächennormale wird so gedreht, dass sie zum Scanner hin zeigt. Zwei Stellen aus verschiedenen Scans werden dann nur einander zugeordnet, wenn ihre Normalen **gleich gerichtet** sind, die Flächen also zur selben Seite schauen.

Das verhindert, dass die beiden Seiten einer Wand (links/rechts) oder einer Decke (oben/unten) aufeinandergelegt werden, zum Beispiel wenn zwei Standpunkte auf verschiedenen Seiten einer dünnen Wand stehen. Ohne die Option zählt nur die Achse der Normalen, nicht ihre Richtung.

- Als Standpunkt gilt der Ursprung des Scans (dort stand der Scanner).
- Punkte, die der Scanner nur streifend sieht (Normale fast senkrecht zur Blickrichtung), werden für die Zuordnung nicht verwendet, weil bei ihnen die Seite unsicher ist.
- Die Option gilt nur für die Punktwolken (ICP), nicht für die Zielpunkte. In der Befehlszeile: `register.bestfit icp=ja orient=nein`.

## Über die Zielpunkte

Der Best-Fit richtet Scans über **Zielpunkte mit gleicher Punktnummer** aufeinander aus. Jeder Scan sieht dieselbe physische Marke an einer etwas anderen Stelle (weil seine Lage noch nicht stimmt). Der Best-Fit sucht für jeden beweglichen Scan die Verschiebung und Drehung, bei der alle Beobachtungen eines Zielpunkts möglichst genau zusammenfallen (Methode der kleinsten Quadrate).

## Voraussetzungen

- Die Zielmarken sind erkannt oder von Hand gesetzt und haben eine **Punktnummer** (siehe [Zielpunkte](topic:zielpunkte)). Gleiche Nummer heißt gleiche Marke.
- Jeder bewegliche Scan braucht mindestens **3 gemeinsame Zielpunkte** mit bereits ausgerichteten Scans, wenn Neigung erlaubt ist, sonst (Standard, „Horizontale beibehalten“) **2**. Die Punkte dürfen nicht auf einer Geraden liegen, bei horizontalen Scans nicht senkrecht übereinander.
- Ein Scan ohne genug gemeinsame Punkte wird nicht bewegt und im Bericht mit Begründung genannt.

## Mit festgehaltenen Scans

Scans, die du [festgehalten](topic:registrierung) hast (Referenz), bleiben an ihrem Platz. Zielpunkte, die ein festgehaltener Scan sieht, liegen damit fest, und die beweglichen Scans werden darauf ausgerichtet. Typisch: einen Bereich fertig registrieren, festhalten und weitere Scans anhängen. Scans, die nur über andere bewegliche Scans mit den Referenzen verbunden sind, werden Schritt für Schritt angehängt und dann gemeinsam ausgeglichen.

Auch Scans, die du beim Befehl nicht nennst (Parameter `scans`), bleiben als Referenz stehen.

## Ohne festgehaltene Scans

Gibt es in einem zusammenhängenden Teil des Netzes keinen festgehaltenen Scan, wird **frei ausgeglichen**: alle Scans bewegen sich ein wenig, und der ganze Block wird danach so gelegt, dass die Scans möglichst nah an ihrer bisherigen Lage bleiben. Die Form des Netzes (Abstände der Zielpunkte) ist dann die bestmögliche, die absolute Lage bleibt ungefähr wie vorher.

## Bedienung

- Ribbon Registrieren > Best-Fit oder Menü Registrieren > **Best-Fit …**: Fenster mit Verfahren (Zielpunkte, Punktwolken), Scans (alle oder nur gewählte) und Parametern. **Vorschau** rechnet nur und zeigt den Bericht, **Anwenden** verändert die Lage der Scans.
- Befehlszeile: `register.bestfit [scans=all|sel|D0001,D0002] [targets=ja|nein] [soll=ja|nein] [icp=ja|nein] [tol=mm] [spacing=cm] [start=m] [end=cm] [iterations=n] [preview=ja]`. Ohne `targets` und `icp` gilt: Zielpunkte, wenn es welche gibt, sonst ICP.
- **Rückgängig:** Das Anwenden ist ein einziger Schritt (Strg+Z).

## Der Bericht

Beim Anwenden entsteht ein PDF-Bericht im Projektbrowser unter Registrierung > Berichte (siehe [Berichte](topic:berichte)). Im Fenster und im Protokoll steht die Kurzfassung:

Je Scan stehen die Zahl der benutzten Zielpunkte, der Restfehler (mm), die Verschiebung (cm) und die Drehung in der eingestellten Winkeleinheit. Darunter die größten Restfehler mit Punktnummer und Scan. Ein auffällig großer Restfehler an einer Nummer deutet auf eine **falsche Nummer** oder ein falsch gesetztes Ziel hin.

## Ausreißer

Mit einer Grenze (`tol`, mm) wird die Beobachtung mit dem größten Restfehler über der Grenze ausgeschlossen und neu gerechnet, bis alle darunter liegen. Ein Ausschluss, der einen Scan unberechenbar machen würde, unterbleibt. Die ausgeschlossenen Beobachtungen stehen im Bericht.

## Grenzen

- Gerechnet wird mit starren Bewegungen (kein Maßstab). Scans mit „Horizontale beibehalten“ drehen sich nur um Z.
- Scans einer Registriergruppe werden einzeln bewegt, ihre Gruppentransformation bleibt.
- Der ICP verwendet nur starre Bewegungen ohne Maßstab und sucht die Lage lokal: eine falsche Startlage kann in einer falschen Lage einrasten. Prüfe das Ergebnis in der Ansicht (Restabstand und Überlappung stehen im Bericht).

Siehe auch: [Registrierung](topic:registrierung), [Zielpunkte](topic:zielpunkte), [Sollkoordinaten](topic:sollkoordinaten), [Berichte](topic:berichte).

## Wenige Zielpunkte je Scan

Sieht jeder Scan nur einen (oder keinen) Zielpunkt mit Sollkoordinaten, lässt sich kein Scan einzeln auf die Sollkoordinaten ausrichten (Lage braucht mindestens 2, frei mindestens 3 Punkte je Scan). Dann werden **alle Scans als starrer Block** auf die Sollkoordinaten ausgerichtet: ihre Lage untereinander bleibt, wie sie ist (mit Punktwolken (ICP) nach dem ICP), der ganze Block wird verschoben und gedreht. Dafür sind mindestens 3 Zielpunkte mit Sollkoordinaten nötig (2, wenn alle Scans waagerecht bleiben) und es darf kein Scan festgehalten sein. Bei Zielpunkten **und** Punktwolken gelten die Restfehler und Standardabweichungen in Tabelle und Bericht für die Lage nach dem ICP.
