# Punkte auswählen, löschen und Klassen zuweisen (Reiter Punkte)

Wo die automatische Klassifizierung nicht genügt, bearbeiten Sie Punkte von Hand: Sie wählen Punkte aus, legen sie in den **Papierkorb** oder weisen ihnen eine **Klasse** zu.

**Wo finde ich die Befehle?** Reiter **Punkte** (zwischen „Ansicht“ und den Schnitten): Gruppe **Auswahl** (Punkte per Fenster wählen, Punkte per Quader wählen, Auswahl aufheben, **Auswahl löschen**, **Klasse zuweisen …**), Gruppe **Papierkorb** (Papierkorb wiederherstellen, Papierkorb leeren, **Gelöschte Punkte ergänzen**, Originaldaten neu laden), Gruppe **Klassifizierung**. „Auswahl löschen“ und „Klasse zuweisen“ sind grau, solange nichts gewählt ist. Ist das Fenster schmal, blättert der Reiter waagerecht oder zeigt am Rand den Pfeil „»“. Dieselben Befehle stehen im Menü **Punkte** und per Befehlssuche. Rechtsklick auf einen Scan im Projektbrowser: Originaldaten neu laden, Gelöschte Punkte ergänzen, Papierkorb wiederherstellen, Klassifizieren.

## Punkte auswählen

- **Punkte per Fenster wählen** (Reiter Punkte > Auswahl): Ziehen Sie in der Ansicht ein Rechteck auf. Gewählt sind alle Punkte dahinter, in der ganzen Tiefe, auch verdeckte. Mit **Umschalt** fügen Sie ein weiteres Fenster hinzu, ein Klick ins Leere hebt die Auswahl auf. Den Befehl noch einmal wählen beendet den Modus. Drehen Sie die Ansicht, wenn die Tiefe stört (zum Beispiel Draufsicht für ein Geschoss, Seitenansicht für eine Wand).
- **Punkte per Quader wählen**: Ohne Quader zeichnet der Befehl zuerst den Begrenzungsquader (Seiten ziehen, Quader verschieben). Wählen Sie den Befehl dann noch einmal: alle Punkte im Quader sind gewählt. Auch ein aktiver Ausschnitt (Projektbrowser > View) gilt als Quader. Der Quader hat die Höhe, die Sie einstellen, damit lassen sich einzelne Geschosse sauber abgrenzen.
- **Auswahl aufheben**.

Gewählte Punkte sind **orange**. Die Auswahl ist ein Gebiet, keine Liste: sie wirkt auf alle Scans, die in diesem Gebiet Punkte haben. Sie wird nicht im Projekt gespeichert.

## Löschen: der Papierkorb

**Auswahl löschen** legt die gewählten Punkte in den Papierkorb. Sie verschwinden aus der Ansicht, werden aber nicht verworfen. Im Projektbrowser zeigt der Knoten **Papierkorb** je Scan, wie viele Punkte darin liegen. Jedes Mal, wenn Sie **Auswahl löschen** ausführen, entsteht im Papierkorb ein eigener Knoten **Löschvorgang 1, 2, …** (mit Uhrzeit). Darunter stehen die Scans, aus denen dabei Punkte kamen, jeweils mit der Punktzahl. So sehen Sie, was bei welchem Löschen entfernt wurde. Rechtsklick auf einen Löschvorgang oder einen Scan darunter: **Löschvorgang wiederherstellen** bzw. **Diese Punkte wiederherstellen** holt nur diese Punkte zurück (Punkte, die ein früherer Löschvorgang schon im Papierkorb vorgefunden hat, bleiben dort). Punkte, die zu keinem Löschvorgang gehören (z. B. aus einer älteren Projektdatei), stehen unter **Ohne Zuordnung**. Die Löschvorgänge werden mit dem Projekt gespeichert. Mit gedrückter Strg- oder Umschalttaste können Sie mehrere Einträge markieren (Löschvorgänge, Scans darunter, Einträge unter **Ohne Zuordnung**, auch gemischt); Rechtsklick > **Alle markierten wiederherstellen** holt alle enthaltenen Punkte zurück. Ist der Knoten **Papierkorb** mit markiert, wird der gesamte Papierkorb wiederhergestellt. **Wiederherstellen** unter „Ohne Zuordnung“ betrifft nur die dort gezeigten, keinem Löschvorgang zugeordneten Punkte.

Rechtsklick auf einen Scan oder den Knoten **Papierkorb**:

- **Wiederherstellen**: die Punkte kommen mit ihrer früheren Klasse zurück.
- **Endgültig löschen** bzw. **Papierkorb leeren** (nur für einen ganzen Scan oder den ganzen Papierkorb, nicht für einen einzelnen Löschvorgang): Die Punkte werden wirklich entfernt: der Octree des Scans wird ohne sie neu aufgebaut (Klassen und Registrierung bleiben; bei großen Scans dauert das einige Minuten). Zurück kommen sie danach nur über „Gelöschte Punkte ergänzen“ (Klassen bleiben) oder „Originaldaten neu laden“.

Dieselben Befehle gibt es im Reiter Punkte (Papierkorb wiederherstellen, Papierkorb leeren).

Die Markierungen liegen in der Klassendatei neben der Octree-Datei des Scans (`D0001.pfo.pfc`) und werden mit dem Projekt gespeichert. Scans, die nur im Arbeitsspeicher liegen, werden dafür zuerst in Octrees umgewandelt (mit Rückfrage).

**Hinweis:** Schnittfenster, Messen, Registrierung (ICP) und Export berücksichtigen Punkte im Papierkorb noch nicht (nach „Papierkorb leeren“ sind sie weg).

## Klasse zuweisen

**Klasse zuweisen …** setzt die Klasse der gewählten Punkte (Boden, Bauten, Vegetation, Überirdisch oder nicht klassifiziert). So korrigieren Sie das Ergebnis der Klassifizierung von Hand, zum Beispiel Geschossdecken als „Bauten“. Zeigen Sie zur Kontrolle Ansicht > Farbmodus > Farbe nach Klasse. Punkte im Papierkorb bleiben unverändert. Eine erneute automatische Klassifizierung überschreibt Ihre Zuweisungen; gelöschte Punkte bleiben gelöscht und zählen dabei nicht mit.

## Gelöschte Punkte ergänzen

Haben Sie den Papierkorb geleert und brauchen einzelne Punkte zurück, ohne die Klassifizierung der übrigen Punkte zu verlieren, nehmen Sie **Gelöschte Punkte ergänzen** (Reiter Punkte > Papierkorb, oder Rechtsklick auf den Scan). Das Programm liest die Quelldatei neu ein und vergleicht die Punkte mit dem Scan (Koordinaten auf 0,1 mm). **Nur die fehlenden Punkte werden wieder hinzugefügt**; sie sind danach nicht klassifiziert. Alle vorhandenen Punkte behalten Klasse und Papierkorb-Markierung, Registrierung, Standpunkt und Zielpunkte bleiben. Der Octree des Scans wird dazu neu aufgebaut (bei großen Scans einige Minuten, Speicherbedarf wie ein Import). Fehlt nichts, bleibt der Scan unverändert. Punkte, die nur im Papierkorb liegen, holen Sie mit „Wiederherstellen“ zurück; dabei bleiben ebenfalls alle Klassen erhalten.

## Originaldaten neu laden

**Originaldaten neu laden** (Reiter Punkte > Papierkorb) liest die gewählten Scans (ohne Auswahl: alle) aus ihrer Quelldatei neu ein und ersetzt die Punkte. Gelöschte Punkte, Papierkorb und Klassen dieser Scans gehen verloren. **Registrierung, Standpunkt, Zielpunkte und Namen bleiben.** Findet das Programm die Quelldatei nicht mehr, fragt es nach ihrem Ort. Bei Dateien mit mehreren Scans (E57) wird jeder Scan über seine Original-ID, den Namen oder die Reihenfolge zugeordnet.

## Befehle für Skripte und die Befehlszeile

`points.select.window`, `points.select.box`, `points.select.clear`, `points.delete`, `points.setclass` (Parameter `class`), `points.trash.restore`, `points.trash.empty`, `points.reload`, `points.reload.missing` (jeweils mit Parameter `scans`: `sel`, `all` oder `D0001,D0002`).
