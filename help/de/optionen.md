# Optionen

Werkzeuge > Optionen (auch Ribbon Start > Programm) öffnet ein Fenster mit einem Kategorienbaum links und den Einstellungen rechts. Jedes Modul meldet seine Einstellungen selbst an; das Fenster baut sich daraus auf. Die Änderungen werden gespeichert.

## Wichtige Kategorien

- **Allgemein:** Sprache (Deutsch/English; gilt nach einem Neustart).
- **Darstellung:** Punktwolke (Punktzahl, Punktgröße, dynamisch), Projektion, Navigationswürfel, Horizontfläche, Standpunkte (Kugel), Ziele (Größe, Farbe), Begrenzungsquader, Tastenkürzel, Leistung (Punktbudget, Zwischenspeicher).
- **Eingabe:** Maustasten, Auswahl (Pickradius).
- **Import:** ab wie vielen Punkten ein Scan als Octree abgelegt wird (Standard 5 Millionen).
- **Daten > Speicher:** ob Scans im Arbeitsspeicher oder als Octree von der Festplatte angezeigt werden.
- **Registrierung:** Winkeleinheit (Gon oder Grad), Größe des Gizmos.
- **Kamerabild > Schärfung:** Voreinstellungen für [Kamerabild schärfen](topic:kamerabild-schaerfen).
- **Python:** Pfad der Python-Umgebung, siehe [Python-Skripte](topic:python).
- **KI-Assistent:** Zugriffsstufe der KI-Steuerung.

## Datenhaltung

Große Scans legt das Projekt immer als Octree ab. Wie sie angezeigt werden, entscheidet jeder Rechner beim Laden: **Automatisch** (so viele Scans wie ins Speicherbudget passen, Standard 55 % des Arbeitsspeichers, kommen in den Arbeitsspeicher, der Rest wird nachgeladen), **Immer im Arbeitsspeicher** oder **Immer Octree**. Ältere Projekte mit Rohpunkten wandelt Datei > „Für schwächere Rechner vorbereiten“ um.

**Schneller Start:** Mit der Option *Projekt sofort öffnen, Punkte im Hintergrund in den Speicher laden* (Standard an) öffnet sich auch ein Projekt mit Milliarden Punkten sofort. Die Punkte kommen zunächst aus den Octree-Dateien (Ordner neben der Projektdatei, das ist der Zwischenspeicher), du kannst gleich arbeiten. Gleichzeitig werden die Scans im Hintergrund in den Arbeitsspeicher geladen; sobald ein Scan dort liegt, stellt sich die Anzeige um. Der Fortschritt steht in der Statusleiste neben der Punktanzahl, und oben in der Ansicht erscheint „Punkte werden in den Arbeitsspeicher geladen … n %“. Beim Öffnen oder Anlegen eines Projekts wird die alte Punktwolke sofort aus der Ansicht entfernt. Fertig geladene Scans wechseln gesammelt in den Speicher, höchstens alle 30 Sekunden und am Ende der Rest (jeder Wechsel baut die Ansicht neu auf). Das Laden benutzt einen eigenen Dateizugriff, die Ansicht wartet nicht darauf. Ein Projektwechsel bricht das Laden ab. Aus: Das Projekt erscheint erst, wenn alles im Speicher liegt.

## Zoomen mit dem Mausrad

Unter Optionen > Darstellung > Navigation (3D-Ansicht) und Optionen > Schnitte (Schnittfenster) lässt sich einstellen, ob das Mausrad **zum Mauszeiger** zoomt (Standard): Der Punkt unter dem Zeiger bleibt stehen, die Ränder wandern je nach Lage des Zeigers. In der 3D-Ansicht fährt die Kamera dabei auf den Punkt unter dem Mauszeiger zu (ohne Punkt: auf die Blickebene unter dem Zeiger). Ausgeschaltet wird auf die Bildmitte gezoomt.
