# PointForge, Projektgeruest (Version 0.1)

Qt 6 Widgets, VTK, CMake, vcpkg, C++20. Aufbau und Begruendung stehen in Dokument 2 (Modularchitektur) und Dokument 3 (Projektstruktur und CMake).

## Was du installieren musst

Nur drei Dinge von Hand:

1. **Visual Studio 2026** mit der Workload "Desktopentwicklung mit C++" (enthaelt MSVC, Windows SDK, CMake und Ninja).
2. **Git**.
3. **vcpkg**: klonen, `bootstrap-vcpkg.bat` ausfuehren und die Umgebungsvariable `VCPKG_ROOT` auf den Ordner setzen.

Alles andere holt vcpkg beim ersten Konfigurieren selbst und baut es aus dem Quelltext. Du installierst Qt, VTK, PCL, PDAL und libE57Format also **nicht** einzeln.

| Bibliothek | Wie sie ins Projekt kommt | Wann |
| --- | --- | --- |
| Qt 6 (Core, Gui, Widgets, OpenGLWidgets, Test, Network) | vcpkg-Paket `qtbase`, bewusst ohne OpenSSL, PostgreSQL, DBus und ICU | sofort |
| VTK mit Qt-Anbindung | vcpkg-Paket `vtk[qt]` ohne die Standardfunktionen (NetCDF, PROJ, CGNS, SEACAS) | sofort |
| Eigen | vcpkg-Paket `eigen3` | sofort |
| SQLite | vcpkg-Paket `sqlite3` (klein, schnell gebaut) | sofort (Projektdatei) |
| libE57Format (zieht Xerces-C nach) | vcpkg-Feature `io-e57`, im Standard-Preset enthalten | E57-Import |
| PDAL (zieht GDAL u. a. nach) | vcpkg-Feature `io-las` | beim LAS/LAZ-Import |
| PCL (zieht Boost, FLANN u. a. nach) | vcpkg-Feature `algorithms` | bei Registrierung und Features |
| Qt Network | Teil von `qtbase`; HTTPS laeuft unter Windows ueber Schannel, OpenSSL ist nicht noetig | beim KI-Plugin |

Der erste Build laeuft deshalb nur mit Qt, VTK und Eigen. PCL, PDAL und libE57Format kommen erst mit dem Preset `win-debug-full` dazu, weil sie den ersten Build sehr verlaengern.

## Bauen

Der Build-Ordner liegt bewusst ausserhalb des Quellcodes: `D:\lb-id\dev\PointForge\pf-build\<preset>`. Dort entstehen auch die von vcpkg gebauten Pakete (mehrere GB). Der Ordner sollte auf einem lokalen Laufwerk liegen, nicht auf einem Netzlaufwerk. Den Pfad aenderst du in `CMakePresets.json` (`binaryDir`, drei Stellen) und in `create_vs_solution.bat` (letzte Zeile).

Es gibt zwei gleichwertige Wege. Das Projekt ist ein CMake-Projekt, Visual Studio bekommt seine Projektdateien daraus.

**Weg A: Visual-Studio-Mappe (.slnx)**

1. `create_vs_solution.bat` doppelklicken (oder in einer Konsole starten). Es erzeugt `D:\lb-id\dev\PointForge\pf-build\vs2026\PointForge.slnx`. Visual Studio wird nicht gestartet, die Mappe oeffnest du selbst.
   Standard ist Qt, VTK, SQLite und E57. `create_vs_solution.bat basic` baut ohne E57 (schneller, falls libE57Format oder Xerces-C Probleme macht), `create_vs_solution.bat full` nimmt zusaetzlich LAS und PCL dazu.
2. In Visual Studio ist `pointcloud_app` bereits das Startprojekt. Konfiguration `Debug` waehlen, erstellen, F5.
   Der erste Lauf baut alle vcpkg-Pakete und dauert lange.
3. Tests: Test-Explorer oder `ctest --test-dir D:\lb-id\dev\PointForge\pf-build\vs2026 -C Debug --output-on-failure`.

**Weg B: Ordner oeffnen**

1. Visual Studio 2026 starten, "Ordner oeffnen", diesen Ordner waehlen.
2. Preset `Windows Debug` waehlen, erstellen, `PointForge.exe` starten (F5).
3. Tests: `ctest --preset win-debug` oder im Test-Explorer.

Die Ausgabe liegt in beiden Faellen unter `D:\lb-id\dev\PointForge\pf-build\<preset>\bin\<Konfiguration>\` (zum Beispiel `bin\Debug\PointForge.exe`), die Plugins in `bin\<Konfiguration>\plugins\`.

Erwartet: ein leeres Fenster mit Menueleiste und Ribbon (Reiter **Start** und **Ansicht**). Unter **Datei** gibt es **Demodaten laden** (drei ueberlappende Wolken in Rot, Gruen und Blau) und **Punktwolke importieren ...**.

## Projekte speichern und oeffnen (Plugin `project`)

Ein Projekt besteht aus **zwei Dateien**, die immer zusammen bleiben muessen:

- `<name>.pcp`: SQLite mit Metadaten, Standpunkten (Farben, Sichtbarkeit, Quelldatei), Datensaetzen und Transformationen.
- `<name>.pcpdata`: die Punktdaten der Chunks als Rohdaten (float xyz, RGB, Intensitaet, Standpunktindex).

Beim Oeffnen wird nichts geparst, die Chunks werden direkt in den Speicher gelesen. Dadurch entfaellt der Import nach einem Neustart. In der Messung (10 Mio Punkte, 230 MB) dauert Speichern etwa 0,1 s und Laden etwa 0,2 s bei warmem Dateicache, auf einer SSD rechne mit dem Zwei- bis Fuenffachen.

Befehle (Ribbon "Start > Projekt" und Menue "Datei"): Neues Projekt (Strg+N), Projekt oeffnen (Strg+O), Projekt speichern (Strg+S), Speichern unter (Strg+Umschalt+S). Der Titel zeigt `*` bei ungespeicherten Aenderungen, beim Schliessen und bei Neu/Oeffnen wird nachgefragt. Gespeichert wird zuerst in temporaere Dateien und erst danach ersetzt, ein Abbruch oder Fehler laesst das alte Projekt unveraendert. Beide Dateien tragen eine gemeinsame Kennung, eine Datendatei aus einem anderen Speicherstand wird erkannt und abgelehnt. Zum Verschieben oder Kopieren beide Dateien mitnehmen.

Der Undo-Verlauf der Transformationen wird nicht gespeichert. Grosse Scans liegen als Octree in `<name>.pcplod\<Datensatz>.pfo` neben der Projektdatei (Formatversion 3, siehe unten). Dieser Ordner gehoert zum Projekt und muss mit ihm kopiert oder verschoben werden.

## Projektbrowser

Andockbares und frei schwebendes Fenster (Menue Ansicht > Projektbrowser, die Anordnung wird beim Beenden gemerkt). Drei feste Wurzeln: **Punktwolken**, **CAD (Objekte)** und **BIM (Objekte)**. Jeder Datensatz erscheint automatisch unter Punktwolken, die Spalte rechts zeigt die Punktzahl (bei Ordnern die Summe).

- **Unterordner anlegen:** Rechtsklick auf Wurzel oder Ordner, Neuer Unterordner. Beliebig tief verschachtelbar.
- **Verschieben:** Ordner und Objekte mit der Maus auf einen Ordner ziehen. Objekte bleiben in ihrer Kategorie (eine Punktwolke laesst sich nicht nach CAD ziehen), ein Ordner nicht in sich selbst oder einen Unterordner.
- **Umbenennen:** F2 oder Rechtsklick. **Ordner aufloesen:** Rechtsklick, der Inhalt rutscht eine Ebene nach oben, es gehen keine Daten verloren.
- Der Baum wird im Projekt gespeichert (Projektdatei Format 2). Aeltere Projekte (Format 1) laden weiter, der Baum entsteht dann neu.
- CAD und BIM sind noch leer, bis es Importer dafuer gibt.

## Import (Plugins `import`, `io_text`, `io_e57`, `io_ptx_las`)

Ein Befehl fuer alle Formate: Datei > Punktwolke importieren (Strg+I). Das Plugin `import` kuemmert sich um Dateidialog, Standpunkte und Datensaetze, die Importer-Plugins (`io_text`, `io_e57`) melden nur ihre Dateiendungen und lesen die Datei. Weitere Formate (PCD ...) sind spaeter nur noch ein neues Plugin.

**PTX und LAS (Plugin `io_ptx_las`, Leser ohne Qt, Test `test_io_ptx_las`):** PTX (Leica/FARO-Austausch) liefert je Scan einen Standpunkt mit Scannerposition und Lage (Matrix im Kopf, Zeilenvektor-Konvention, intern transponiert), Intensitaet (0..1 oder 0..255, wird auf 0..1 gebracht) und RGB, Punkte mit 0 0 0 werden uebersprungen. LAS 1.0 bis 1.4 mit den Punktformaten 0 bis 10 (Intensitaet, RGB 8 oder 16 Bit), eine Datei = ein Standpunkt; `.laz` wird mit einem Hinweis abgelehnt. Die proprietaeren Formate Leica `.blk` und FARO `.fls/.fws` lassen sich ohne SDK nicht lesen (siehe Hilfe „Punktwolken importieren“): Export aus Cyclone REGISTER 360 bzw. SCENE als E57 oder PTX.

**Projektimport:** Datei > PointForge-Projekt importieren (`project.import`) uebernimmt gewaehlte Scans samt Lage, 360°-Bild, Zielpunkten und Sollkoordinaten aus einem anderen Projekt. Die Standpunktindizes der Punkte werden dabei umgestellt (Speicher-Scans: Chunks umnummeriert; Octree-Scans: `OctreeFile::setUniformStation`, das auch beim normalen Projektladen den Index an die Reihenfolge der Standpunkte anpasst).

**E57:** Jeder 3D-Scan der Datei wird ein eigener Datensatz und Scannerstandpunkt (Name und GUID aus der Datei). Die Pose des Scans wird als Transformation gespeichert, die Originalpunkte bleiben unveraendert. Der Viewer wendet die Transformation beim Anzeigen an. Unterstuetzt sind kartesische und Kugelkoordinaten, Farbe und Intensitaet, ungueltige Punkte werden uebersprungen. Bilder und Panoramen der E57-Datei werden ignoriert.

## Import ASCII und PLY (Plugin `io_text`)

Datei > Punktwolke importieren ... liest mehrere Dateien auf einmal. Jede Datei wird ein eigener Scannerstandpunkt (eigene Farbe, eigene Kennung S0001, S0002, ...).

| Format | Endungen | Erkannt |
| --- | --- | --- |
| ASCII | `.xyz .txt .asc .pts .csv .xyzrgb` | Trennzeichen (Leerzeichen, Tab, Komma, Semikolon, auch Dezimalkomma), Kopfzeilen, Zaehlzeile bei PTS, Kommentare (`#`, `//`) |
| PLY | `.ply` | ascii, binary little endian, binary big endian; x y z, red green blue, intensity; Flaechen werden ignoriert |

Spaltenbelegung bei ASCII ohne Kopfzeile: 3 Spalten = X Y Z, 4 oder 5 = X Y Z + Intensitaet, 6 = X Y Z + RGB (nur wenn Spalte 4 bis 6 ganze Zahlen von 0 bis 255 sind, sonst werden z. B. Normalen ignoriert), 7 und mehr = X Y Z + Intensitaet + R G B (PTS-Reihenfolge). Mit Kopfzeile (`X Y Z R G B Intensity` in beliebiger Reihenfolge) gelten die Namen. Die erkannte Belegung steht nach dem Import in der Statuszeile. Stimmt sie nicht, schick mir die ersten Zeilen der Datei.

Grosse Koordinaten (Landeskoordinaten) bleiben auf Millimeter genau, weil jede Datei einen eigenen Ursprung bekommt. Kleine Datensaetze liegen komplett im Speicher; die Anzeige duennt sie auf 10 Millionen Punkte aus.

### Leistungsprotokoll

Optionen > Entwicklung > Leistungsprotokoll schreiben (Standard aus) schreibt `perf.log` im AppData-Ordner: je Aktion (Ausschnitt/Schnitt/Sichtbarkeit geaendert) die Dauer der Schritte (Szene aufbauen, LOD-Auswahl/Lesen, Grafikdaten, Render, Projektbrowser, Eigenschaften, Schnittfenster), GUI- oder Hintergrund-Thread, Arbeitsspeicher und Meldungen "Oberflaeche reagierte N ms nicht". Baustein: `pc::core::PerfLog` / `PerfScope` (Qt-frei, Test `test_perflog`).

### Octree/LOD fuer grosse Scans

Scans ab einer Schwelle (Optionen > Import, Standard 5 Mio. Punkte) werden beim Import in einen Octree auf der Festplatte umgewandelt (Datei `.pfo`, zunaechst im Zwischenspeicher-Ordner, Optionen > Dateien). Die Punkte liegen danach nicht mehr im Arbeitsspeicher. Die Ansicht waehlt im Hintergrund nach Blickpunkt die Knoten aus, die auf dem Bildschirm sichtbar und noch nicht dicht genug sind, und laedt nur diese (gemeinsamer Zwischenspeicher, Standard 512 MB). Das Punktbudget (Standard 8 Mio. Punkte) und der gewuenschte Punktabstand stehen unter Optionen > Darstellung > Leistung. Beim Speichern werden die Octree-Dateien in den Ordner `<name>.pcplod` verschoben bzw. kopiert; Dateien geloeschter Datensaetze werden dort beim naechsten Speichern entfernt. Beim Aufbau braucht ein Scan etwa so viel Arbeitsspeicher wie seine Rohdaten.

### Zentral- und Parallelperspektive
Ansicht > „Zentral-/Parallelperspektive“ (Befehl `projection`, optional `projection parallel` bzw. `projection zentral`) oder
Optionen > Darstellung > Projektion. Bei der Parallelperspektive hängt der Maßstab nicht vom Abstand ab, Parallelen bleiben
parallel (Mausrad ändert den Maßstab). Beim Umschalten bleibt der Bildausschnitt am Blickpunkt gleich; die Einstellung wird
gespeichert. Octree-Nachladen, Scan-Auswahl und Gizmo arbeiten in beiden Projektionen.

### Navigationswuerfel und Tastenkuerzel

Oben rechts im Viewer steht ein Wuerfel, der sich mit der Kamera dreht. Ein Klick auf eine Flaeche (Oben, Unten, Vorne, Hinten, Rechts, Links), eine Kante oder eine Ecke richtet die Ansicht aus. Die Szene hat Z nach oben. Tastenkuerzel (aenderbar unter Optionen > Darstellung > Tastenkuerzel): `X` / `Alt+X` Blick von +X / -X (Rechts / Links), `Y` / `Alt+Y` von +Y / -Y (Hinten / Vorne), `Z` / `Alt+Z` von +Z / -Z (Oben / Unten). Die Befehle stehen auch im Menue Ansicht > Standardansichten. Der Wuerfel ist perspektivisch gezeichnet; mit gedrueckter Maustaste ziehen dreht die Ansicht, ein kurzer Klick richtet sie aus. Anzeige und Groesse des Wuerfels stehen unter Darstellung > Navigationswuerfel.

Die Horizontflaeche (halbtransparente waagerechte Ebene mit Gitter) schaltest du mit `P` ein und aus (aenderbar). Hoehe (Unterkante, Mitte, Oberkante der Punktwolke) und Deckkraft stehen unter Darstellung > Horizontflaeche.

### Aufbau der Ansicht (Speicher-Szenen)

Der Neuaufbau der Ansicht sperrt die Bedienung nicht mehr. Die alte Szene bleibt stehen und bedienbar; unten in der Ansicht
steht „Ansicht wird aufgebaut … NN %“ (jede Sekunde aktualisiert). Liegt alles im Speicher und ist das Punktbudget groß, erscheint
zuerst nach kurzer Zeit eine grobe Vorschau (ca. 1,2 Mio. Punkte), danach ersetzt die volle Szene sie. Auswahl der Punkte und
Aufbereitung der Grafikdaten laufen im Hintergrund; ein neuer Auftrag verwirft einen laufenden.

### Standpunkte, Sichtbarkeit, Punktzahl

Jeder Scannerstandpunkt wird als transparente Kugel angezeigt (Optionen > Darstellung > Standpunkte: Anzeige, Durchmesser in Metern, Farbe oder Farbe des Standpunkts, Deckkraft). Die Kugel sitzt im Ursprung des Scanners und folgt damit der Scan-Transformation. Im Projektbrowser haben alle Eintraege zwei Haken: "Objekt" blendet die Punktwolke aus oder ein, "Standpunkt" die Kugel. Bei Ordnern und Wurzeln gelten die Haken fuer alle Inhalte (Mischzustand als Teilhaken). Die Sichtbarkeit wird im Projekt gespeichert (Formatversion 4). Die maximale Anzahl angezeigter Punkte steht unter Darstellung > Punktwolke (Standard 10 Mio.). Die Statusleiste zeigt, wie viele der vorhandenen Punkte gezeichnet werden, und hat rechts einen Schieberegler fuer die Punktgroesse. Bei "Dynamisch" (Haken neben dem Regler oder Optionen) werden die Punkte groesser, wenn sie auf dem Bildschirm weit auseinanderliegen (Untergrenze, Obergrenze, Faktor und Verfahren unter Optionen. Verfahren "Messung am Bild": Punktabstand an den tatsaechlich gezeichneten Punkten der vordersten Schicht gemessen, genau; "Schaetzung": grobe Rechnung aus Punktzahl und Szenengroesse bzw. Octree-Knoten, schnell. Bei Szenen im Speicher laeuft die Messung wahlweise in einem Hintergrund-Thread (Option "Messung im Hintergrund"; braucht eine Kopie der Koordinaten, 12 Byte je angezeigtem Punkt) oder im GUI-Thread; der Mauszeiger auf dem Regler zeigt den gemessenen Punktabstand; ein Verstellen des Reglers gilt dann nur bis zur naechsten Aenderung der Ansicht).

### Projektbrowser

Eintraege lassen sich mit F2 oder Doppelklick umbenennen (der Name wird im Projekt gespeichert). Ordner entstehen ueber "Neuer Ordner" (im markierten Ordner) oder das Kontextmenue; mit Strg/Umschalt markierte Eintraege lassen sich per "Gruppieren" oder Drag & Drop in einen Ordner legen. Verschoben wird nur, wenn du auf das Piktogramm (Symbol vor dem Namen) drückst und ziehst; Drücken und Ziehen auf dem Namen oder anderswo markiert nur. Das gilt fuer alle drei Bereiche (Punktwolken, CAD, BIM), Eintraege bleiben dabei in ihrem Bereich. Kleine Dreiecke zeigen auf- und zugeklappte Ordner, die Haken fuer Objekt und Standpunkt stehen mittig in ihren schmalen Spalten.

### Optionen

Werkzeuge > Optionen (auch im Ribbon unter Start > Programm) oeffnet ein Fenster mit Kategorienbaum links und Einstellungen rechts. Jedes Modul meldet seine Einstellungen an (`SettingsRegistry`), das Fenster baut sich daraus auf. Noch leere Kategorien sind als Platzhalter sichtbar.

Farbmodus **Normalen** (Ansicht > Farbmodus > Normalen): Die Punkte werden nach der Richtung der Fläche gefärbt, auf der sie liegen. Wände in X-Richtung erscheinen rot, in Y-Richtung grün, waagerechte Flächen (Boden, Dächer) blau, schräge Flächen gemischt, Punkte ohne Nachbarn (Zellen mit weniger als 5 Punkten) grau. Die Normalen stehen nicht in den Dateien, sondern werden aus den gerade angezeigten Punkten geschätzt: Voxelraster mit etwa 20 Punkten je Zelle, Hauptkomponentenanalyse je Zelle. Das läuft im Hintergrund-Thread mit der Szene bzw. der Octree-Auswahl (rund 3 Sekunden je 10 Mio. Punkte), die Ansicht aktualisiert sich danach; bei kleinerem Punktbudget geht es schneller. Die Normale jedes Punkts wird zu seinem Scannerstandpunkt hin ausgerichtet (`core::NormalColorOptions`, `stationIdx` → Standpunkt in Szenenkoordinaten); gegenüberliegende Seiten (Wand links/rechts, Boden/Decke) haben so verschiedene Farben. Je Hauptrichtung (+X, −X, +Y, −Y, +Z, −Z) gibt es eine Farbe unter Optionen > Darstellung > Normalenfarben (`view/normalColor0` bis `5`), Zwischenrichtungen mischen nach dem Quadrat des Richtungsanteils. Ohne bekannten Standpunkt zählt nur die Achse. Eine Änderung der Farben berechnet die Szene neu.

Zum Ausprobieren liegen zwei Beispieldateien in `samples/`: `raum_rgb.xyz` (Raum mit Farben, Landeskoordinaten) und `huegel_intensitaet.ply` (binaer, mit Intensitaet; im Menue Ansicht > Farbmodus > Intensitaet).


## Datenhaltung: Arbeitsspeicher oder Octree (Optionen > Daten > Speicher)

Grosse Scans (ab „Octree erzeugen ab“) legt das Projekt immer als Octree ab. Das Projekt ist damit auf jedem Rechner
oeffenbar; **wie** die Daten angezeigt werden, entscheidet jeder Rechner beim Laden selbst:

- **Automatisch** (Standard): So viele Scans, wie in das Speicherbudget passen (Standard 55 % des Arbeitsspeichers,
  einstellbar), werden komplett in den Arbeitsspeicher geladen – Navigation wie bei einem reinen Speicherprojekt.
  Der Rest wird als Octree von der Festplatte nachgeladen (Detailstufen, Nachladen beim Navigieren).
- **Immer im Arbeitsspeicher**: alles laden (bis 90 % des Rechners).
- **Immer Octree**: nichts vorladen; schont den Arbeitsspeicher.

Eine Aenderung der Option wirkt sofort. Gespeichert wird immer nur der Octree, die Speicherkopie nicht.

**Schneller Start** (`memory/backgroundLoad`, Standard an): `ProjectModule::apply` laedt nicht mehr modal in den Speicher, sondern
oeffnet die Datensaetze als Octree (LOD aus den .pfo-Dateien = Zwischenspeicher) und ruft danach
`core::applyResidencyInBackground` auf: ein Thread liest je Datensatz alle Knoten (`readAllNodes`, ohne den globalen
Knoten-Zwischenspeicher zu fuellen: `OctreeFile::readNode(id, cache=false)`), sammelt die Ergebnisse und setzt sie gesammelt (hoechstens alle 30 s, am Ende der Rest) per Queued-Aufruf
(`DataManager::setResident`; ein Neuaufbau je Scan brach sich bei vielen Scans gegenseitig ab, die Anzeige blieb leer) und meldet den Fortschritt
ueber `DataManager::residencyProgress` (der Viewer haengt ihn an die Zeile „Angezeigt: …“, statt sie zu ueberschreiben). Abbruch bei
`datasetsReset` oder neuem Aufruf; ein Scan, der sich inzwischen geaendert hat (anderer Octree, schon resident), wird verworfen.
Import und das Aendern der Optionen `memory/mode`/`memory/budgetGB` nutzen jetzt ebenfalls diesen Weg (Import: weiter modal).
Aeltere Projekte, deren Scans nur als Rohpunkte vorliegen, werden mit *Datei > Fuer schwaechere Rechner vorbereiten*
in Octrees umgewandelt (danach speichern). Solche Rohpunkt-Projekte laedt PointForge beim Oeffnen vollstaendig in den
Arbeitsspeicher; auf einem kleinen Rechner sollte die Umwandlung deshalb einmal auf einem grossen erfolgen.

## Registrieren (Plugin `registration`, Reiter „Registrieren“)

Grundgerüst der Registrierung; der Best-Fit über Zielpunkte und über die Punktwolken (ICP) ist eingebaut (siehe unten).

- **Registrierung je Scan:** Im Projektbrowser steht unter jedem Scan ein aufklappbarer Eintrag „Registrierung (…)“ mit
  Standpunktkoordinaten (X, Y, Z in Projektkoordinaten), Gruppe und Transformationsparametern. Doppelklick oder
  Kontextmenü öffnet das Transformationsfenster.
- **Transformationsfenster:** Transformationsart wählen (derzeit *Starr, 6 Parameter* und *4 Parameter (Lage und Höhe)*),
  Parameter eintragen, Vorschau der neuen Standpunktkoordinaten, Anwenden / Zurücksetzen. Winkeleinheit (Gon oder Grad)
  unter Optionen > Registrierung. Weitere Arten werden im Code über `RegistrationManager::registerModel` ergänzt.
- **Lage:** Die Parameter sind eine Korrektur auf der Lage beim Import (Importlage = Nullparameter). Wirksame Lage =
  Gruppe · Korrektur · Importlage. Die Originalpunkte bleiben unverändert.
- **Registriergruppen:** „Gruppe aus Auswahl“ bzw. „Gruppen verwalten …“ (Auswahl im Viewer oder Projektbrowser). Die
  Transformation einer Gruppe wirkt sofort auf alle Mitglieder. „An Mitglieder übergeben“ schreibt sie in die
  Registrierung jedes Mitglieds (Gruppe danach neutral, Lage unverändert). Aufnehmen und Auflösen verschieben keinen Scan.
- **Sammelpunkt „Registrierung“ im Projektbrowser**: *Referenzscans* (die festgehaltenen Scans), *Gruppen*
  (Doppelklick öffnet die Gruppentransformation; „· fixiert“ bei festgehaltenen Gruppen) und *Ziele* (Platzhalter:
  Vorlagen-Import und Zielerkennung folgen als eigene Funktionen).
- **Festhalten (Referenz):** Rechtsklick auf einen Scan oder seine Registrierung > „Festhalten (Referenz)“, Befehle
  `register.fix`, `register.unfix`, `register.group.fix`. Festgehaltene Scans und Gruppen bleiben bei Gizmo,
  Transformationsfenster, „Auf Importlage“ und Befehlen an ihrem Platz. Freie Registrierung bleibt für alle anderen Scans
  möglich. So registriert man Teilbereiche einzeln, hält sie fest und hängt weitere Scans an. Eine festgehaltene Gruppe sperrt
  alle Mitglieder; ein festgehaltenes Mitglied sperrt die Gruppentransformation. Aufnehmen in eine Gruppe und „An Mitglieder
  übergeben“ verschieben nichts und bleiben erlaubt. Die Festhaltung wird mit dem Projekt gespeichert und ist rückgängig machbar.
- **Zielvorlagen (Registrieren > Vorlage einlesen …, Befehl `target.template.import`):** Bilddatei (PNG, JPEG, BMP, TIFF; eine PDF
  vorher als Bild speichern) laden, die das ganze (zugeschnittene) Blatt zeigt. Die Größe ergibt sich aus dem Papierformat
  (A3, A4, A5, A6, Letter, Legal; Hoch-/Querformat nach dem Bild) oder aus von Hand eingetragener Breite und Höhe in mm
  (beide Felder bleiben editierbar, auch für abweichende Maße). Daraus folgt der Maßstab; die wirkliche Feldkante entsteht aus
  der Feldkante im Bild. Das Schachbrettmuster (Mittelpunkt, Feldkante) wird im Vorlagenbild automatisch gesucht; der
  Mittelpunkt lässt sich bei Bedarf korrigieren, die Feldkante nur dann von Hand ziehen, wenn die Erkennung versagt. Das Bild
  lässt sich zoomen (Mausrad), verschieben (rechte/mittlere Taste) und mit Doppelklick der rechten Taste zurücksetzen. Das
  Nummernfeld ist optional. Passt das Seitenverhältnis des Bildes nicht zum Blatt, erscheint ein Hinweis. Vorlagen stehen im Projektbrowser unter
  Registrierung > Vorlagen (Doppelklick bearbeitet, Rechtsklick löscht) und werden mit dem Projekt gespeichert (Format 11).
- **Ziele erkennen (Registrieren > Ziele erkennen, Befehl `target.detect [template=…]`):** Sucht nach dem 2×2-Schachbrettmuster
  (zwei diagonale schwarze Felder) in den gewählten Standpunkten, ohne Auswahl in allen. Zwei Wege, die sich gegenseitig prüfen:
  das Reflektivitätsbild der Scanpunkte (entfernungskorrigierte Intensität, unabhängig von den Kamerafotos) und das Kamerabild
  des Standpunkts. Kern: Summen über vier Viertel in mehreren Maßstäben (Integralbild, bis zu 8 Threads), Mittelpunkt auf
  Bruchteile eines Pixels über die Bildgradienten (im Test unter 0,2 Pixel Abweichung mit Unschärfe und Rauschen). Der Ort im
  Raum entsteht aus einer Ebene durch die Punkte um das Muster, geschnitten mit dem Sehstrahl des Mittelpunkts (genauer als der
  Wert eines einzelnen Pixels). Die Feldgröße der Vorlage filtert Treffer anderer Größe. Treffer beider Wege am selben Ort
  gelten als bestätigt; ihr Abstand steht im Projektbrowser („Δ … mm“), Treffer nur eines Wegs sind kenntlich gemacht.
  Grundlage der Scanpunkte-Suche ist die Intensität direkt aus dem Scan (nur der Grauwert ist gedehnt); vor der Suche wird der
  Kontrast der Bilder zusätzlich auf 0,5–99,5 % der Grauwerte gespreizt. Der Kontrast wird relativ gemessen
  ((hell − dunkel) / (hell + dunkel)), damit auch dunkle Intensitätsbilder funktionieren; der Suchbereich der Feldkante reicht
  bis etwa 1,8 % der Bildbreite (bei 8192 Pixeln ca. 150 Pixel), damit auch nahe, große Ziele gefunden werden. Das Kamerabild
  liegt im Scannersystem und wird mit der Drehung der Scan-Transformation in das Achsensystem der Punkte gedreht (in der
  360°-Ansicht ebenso: Kamera- und Punktansicht zeigen dieselbe Richtung).
  Schräg gesehene Ziele (an Wänden hängend, gegenüber dem Standpunkt gedreht): Neben dem Rasterfinder für frontale Muster
  sucht ein Kreuzungsfinder (ChESS, über alle Pyramidenstufen) jede X-Kreuzung unabhängig von Drehung und Stauchung. Jeder
  Kandidat bekommt aus seiner Entfernung die erwartete Feldkante und wird mit der Vorlage unter einer affinen Verformung
  verglichen (Streckung je Achse, Scherung, Drehung bis 45° in der Bildebene; Kreuzkorrelation, auch um 90° gedreht). Im Test:
  Muster mit 0,45-facher Breite, 15° Drehung und Scherung wird auf 0,02 Pixel genau gefunden, die Feldkante auf 0,1 %.
  Die Schwellen der Kreuzkorrelation sind 0,90 / 0,85 / 0,75 (streng / normal / empfindlich). Nach jeder Erkennung zeigt ein Fenster
  das Ergebnis; „Details“ nennt je Weg, wie viele Kandidaten übrig blieben (ohne Entfernung, mit unplausibler Größe, verglichen,
  angenommen) und die beste Übereinstimmung mit ihrem Größenverhältnis zur erwarteten Feldkante.
  Vor dem Start fragt ein Fenster ab, was untersucht wird: Vorlage, Standpunkte (vorbelegt mit der Auswahl; Punktzahl und
  Kamerabild stehen dabei), Wege (Scanpunkte und/oder Kamera), Auflösung (automatisch/schnell 4096/genau 8192) und
  Empfindlichkeit (streng/normal/empfindlich). Wer nur einen Standpunkt oder einen Weg wählt, spart viel Zeit.
  Gegen falsche Treffer prüft jeder Kandidat dreifach: (1) die vier Viertel müssen in sich gleichmäßig sein (Rauschen und
  Punktraster fallen durch), (2) die Feldgröße muss zur Vorlage und zur Entfernung passen, (3) das Bild um den Treffer wird
  mit dem Vorlagenbild verglichen (Kreuzkorrelation, Schwelle je nach Empfindlichkeit 0,85/0,75/0,60). Im Protokoll steht je
  Standpunkt und Weg, wie viele Kandidaten nach jeder Stufe übrig blieben und wie gut die beste abgelehnte Übereinstimmung war;
  mit „Zwischenbilder speichern“ liegen Reflektivitäts-/Kamerabild mit eingezeichneten Kandidaten (gelb: gefunden, orange:
  Größe passt, grün: auch Vorlage passt) im temp-Ordner unter PointForge-Ziele.
  Die Ziele stehen unter Registrierung > Ziele mit Standpunkt und Weg; die Punktnummer wird per Doppelklick eingetragen (die
  Nummer wird noch nicht automatisch gelesen). Gespeichert wird die Lage in Koordinaten des Scans, das Ziel wandert also mit
  dem Scan, wenn er registriert wird. Grenzen: Muster müssen ungefähr aufrecht und frontal stehen (starke Drehung oder schräge
  Ansicht senkt die Trefferquote), nahe den Polen (über 70° Höhe) wird nicht gesucht; erneutes Erkennen ersetzt die Ziele des
  Standpunkts, bestätigte Nummern bleiben bei demselben Ziel (unter 5 cm Versatz) erhalten.
- **Ziele von Hand (Rechtsklick im 360°-Fenster):** „Passpunkt setzen“: Klick auf die Stelle, danach Punktnummer eingeben (in
  allen Scans dieselbe Nummer für denselben Punkt). Das geht ohne Zielmarke und in jedem Scan einzeln. Der Ort kommt aus einer
  Ebene durch die Scanpunkte um den Klick (Entfernungsbild des Panoramas; die Punktdarstellung muss dafür berechnet sein, sonst
  startet sie beim ersten Klick). „Ziel in einem Bereich suchen“: einen Rahmen um das Papiertarget aufziehen; darin wird mit
  lockeren Schwellen gesucht und allein der Vergleich mit der Vorlage entscheidet (Übereinstimmung ≥ 0,5; Scanpunkte und Kamera,
  das bessere Ergebnis zählt, bei Übereinstimmung beider ist es bestätigt). Gefundene Ziele erscheinen als Ringe im 360°-Bild
  (gelb: von Hand, grün: gefunden) und im Projektbrowser („Passpunkt (von Hand)“). Von Hand gesetzte Passpunkte bleiben bei
  erneutem „Ziele erkennen“ erhalten. Esc beendet die Zielwahl.
- **Ziele in der Ansicht:** Erkannte Ziele erscheinen als Kugeln (Optionen > Darstellung > Ziele: Größe, Farbe). Der Haken an
  „Ziele“ im Projektbrowser schaltet alle, der Haken an einem Ziel nur dieses; die Ziele eines Scans stehen auch unter dem Scan
  (dort schaltet der Haken an „Ziele“ nur die dieses Scans). Die Lage folgt der Registrierung des Scans. Die Auswahl wird mit dem
  Projekt gespeichert.
- **Projektbrowser:** Spaltenbreiten lassen sich an den Trennlinien ziehen, die Spalten Punkte/Obj./Stpkt. per Ziehen der
  Überschrift umsortieren (beides wird gemerkt). Unter jedem Scan steht das 360°-Bild; gibt es keine Kamerabilder in der
  Datei, heißt der Eintrag „360°-Ansicht (aus Punkten)“ und rechnet das Bild aus den Scanpunkten.
- **Scans löschen:** Bearbeiten > „Ausgewählte Scans löschen“ (Entf) oder Rechtsklick im Projektbrowser. Nach Rückfrage verschwinden Scan, Registrierung und Transformation; der Standpunkt bleibt ohne Scan ausgeblendet in der Liste (Standpunktnummern der übrigen Punkte bleiben gültig). Nicht rückgängig zu machen.
- **Gizmo (Registrieren > Gizmo ein/aus, Befehl `gizmo`):** Am gewählten Scan (bei mehreren: am Mittel ihrer Standpunkte)
  erscheinen drei Pfeile (Verschieben in X rot, Y grün, Z blau) und drei Ringe (Drehen um X, Y, Z). Einen Pfeil oder
  Ring anklicken und ziehen; er leuchtet beim Überfahren gelb. Beim Ziehen zeigt ein gelber Rahmen um die gewählten Scans
  die neue Lage und ein Feld oben links den Wert (Δ in m, Drehung in gon oder Grad). Erst beim Loslassen wird die Lage
  übernommen und die Ansicht neu aufgebaut (rückgängig mit Strg+Z). Umschalttaste: Verschieben auf cm, Drehen in 5°-Schritten.
  Das Gizmo behält seine Bildschirmgröße (Optionen > Registrierung > Größe). Gehört ein Scan zu einer Registriergruppe,
  wird nur dieser Scan bewegt, die Gruppentransformation wirkt wie sonst zusätzlich.
- **Horizontale beibehalten:** Jeder Scan hat im Transformationsfenster den Schalter „Horizontale beibehalten (keine
  Neigung)“, Standard: an. Dann sind ω (Drehung um X) und φ (um Y) gesperrt und die grauen Ringe X und Y des Gizmos ändern nichts.
  Klickt man trotzdem auf einen grauen Ring, erscheint ein Hinweis; mit „Neigung zulassen“ wird der Schalter des Scans auf
  „nicht beibehalten“ gestellt (rückgängig zu machen). In der Befehlszeile: `register.transform scan=D0001 keep=nein`.
  Vorhandene Neigung bleibt beim Anhaken erhalten (zum Aufheben: abwählen, ω und φ auf 0, wieder anhaken).
  Für mehrere Scans auf einmal: Rechtsklick im Projektbrowser > „Neigung zulassen (Kompensator ausgefallen)“ bzw.
  „Horizontale beibehalten“, oder die Befehle `register.tilt` / `register.level` (Parameter `scans`).
- Gespeichert wird alles im Projekt (Format 10; ältere Projekte werden gelesen, der Schalter steht dort auf „an“).

### Best-Fit (`core/BestFit.h`, `core/Icp.h`, Befehl `register.bestfit`, Menü Registrieren > Best-Fit …)

Das Fenster wählt das Verfahren: **Zielpunkte** (ausgegraut, wenn es keine Nummern in mindestens zwei Scans gibt) und/oder **Punktwolken (ICP)**. Beide zusammen: erst Zielpunkte (grob), dann ICP (fein). Vorschau rechnet nur, Anwenden ist ein Rückgängig-Schritt.
- **Zielpunkte:** kleinste Quadrate über Punkte mit gleicher Nummer. Festgehaltene Scans bleiben, ihre Zielpunkte liegen fest. Scans ohne direkte Verbindung werden der Reihe nach angehängt (mindestens 3 gemeinsame Punkte, bei „Horizontale beibehalten“ 2) und danach gemeinsam ausgeglichen. Ausreißer-Grenze `tol`.
- **ICP, Normalenrichtung:** `icp::Options::orientNormals` (Standard ein; Fenster-Option „Normalen zum Standpunkt ausrichten“, Befehlsparameter `orient`): Normalen werden zum Scannerstandpunkt (Ursprung des Scans, `ScanCloud::station`) gedreht, streifende Sicht (|cos| < 0,1) wird nicht verwendet, Paare brauchen `dot(n1, n2) ≥ 0,5` statt `|dot|`. Gegenüberliegende Wandseiten werden so nicht zugeordnet (Test: dünne Wand in `test_icp`).
- **ICP:** Punkt-zu-Ebene über unterabgetastete Punkte (Voxelraster, Standard 5 cm), k-d-Baum je Scan, Normalen per Hauptkomponentenanalyse, Suchradius schrumpft von 1 m auf 10 cm, Reihum-Verbesserung aller beweglichen Scans, robuste Schwelle (Median), Normalenprüfung. Octree-Scans liefern ihre oberen Stufen als Stichprobe (höchstens etwa 150 000 Punkte je Scan). Der Bericht nennt Überlappung, Restabstand, Verschiebung, Drehung und Warnungen (geringe Überlappung, schwach bestimmt).
- **Mit/ohne festgehaltene Scans:** festgehaltene und nicht gewählte Scans bleiben als Referenz. Ohne festgehaltenen Scan wird frei ausgeglichen und der Block bleibt möglichst nah an seiner bisherigen Lage.
- Scans mit „Horizontale beibehalten“ drehen sich nur um Z, andere frei. Entartete Punktlagen und zu wenig Überlappung werden gemeldet.
- `register.bestfit [scans=…] [targets=ja|nein] [icp=ja|nein] [tol=mm] [spacing=cm] [start=m] [end=cm] [iterations=n] [preview=ja]`.
- Die Rechenkerne sind Qt-frei (`tests/test_bestfit.cpp`, `tests/test_icp.cpp`).

## Rückgängig / Wiederherstellen (Strg+Z / Strg+Y, Start > Bearbeiten)

Gemeinsamer Verlauf (`core::UndoStack`) für: Registrierung (Transformation, Gruppen), Projektbaum (Ordner anlegen,
umbenennen, verschieben, auflösen), Ausschnitte und Ausschnittgruppen sowie die Sichtbarkeit von Scans und Standpunkten.
Jedes Teilsystem meldet einen kleinen Schnappschuss seines Zustands an; Punktdaten sind nie Teil davon. Mehrere schnelle
Änderungen am selben Objekt (Eintippen eines Parameters, Ziehen eines Quaders, Haken setzen) zählen als ein Schritt;
Änderungen ohne Wirkung werden nicht aufgezeichnet. Import, Löschen von Scans, Projekt laden oder neu anlegen leeren den
Verlauf. Neue Funktionen melden sich mit `UndoStack::registerState<T>` an und fassen ihre Änderungen in einem
`UndoStack::Scope` ein.

## Befehlszeile und Makros (Strg+K)

Unten im Fenster (andockbar) steht eine Befehlszeile wie in AutoCAD. Befehle mit Parametern eintippen, Enter führt aus,
leere Eingabe wiederholt den letzten Befehl, Pfeil hoch/runter blättert im Verlauf, das erste Wort wird vervollständigt.

- **Befehl:** vollständige ID (`register.transform`), Kurzname (`trafo`, `undo`, `select`, `save` …), das eindeutige letzte
  Wort (`transform`) oder ein eindeutiger Anfang. `help` listet alle Befehle, `help register.transform` zeigt die Parameter.
- **Parameter:** der Reihe nach (`select D0001,D0002`) oder benannt (`transform scan=D0001 tx=1.5 ty=-0.2 kappa=0.35 unit=gon`);
  Werte mit Leerzeichen in Anführungszeichen; Dezimalpunkt oder -komma. Nicht genannte Parameter behalten ihren Wert.
  Ohne Parameter verhält sich ein Befehl wie der Klick im Ribbon (mit Dialog).
- **Scans** werden mit ID (`D0001`) oder eindeutigem Namen angesprochen, Listen mit Komma, `all`, `sel` (Auswahl).
- **Makros:** `macro.record <name>` beginnt, `macro.stop` speichert (Ordner `%APPDATA%/PointForge/macros`, Endung `.pfm`,
  eine Befehlszeile je Zeile, `#` leitet Kommentare ein). Aufgezeichnet werden Eingaben der Befehlszeile und die „Anwenden“-
  Schritte der Transformationsfenster (als `register.transform …`-Zeile). `macro.run <name>` führt aus und bricht beim ersten
  Fehler mit Zeilennummer ab; `macro.list` zeigt die Makros. Auch im Ribbon unter Werkzeuge > Makro.
- **KI:** Befehle mit `aiCallable` und beschriebenen Parametern bilden den Katalog (`app.catalog`). Eine spätere
  KI-Steuerung ruft damit dieselben Zeilen auf wie ein Benutzer (`CommandRegistry::run`).
- **Neue Befehle** bekommen `aliases`, `params` und `executeArgs` im `CommandDescriptor`; Meldungen über `ctx.log(...)`.

## Sprachen (Deutsch / English)

Optionen > Allgemein > **Sprache**. Die Auswahl gilt nach einem Neustart von PointForge. Ausgangssprache der Texte im Quelltext ist
Deutsch; Übersetzungen liegen als Qt-`.ts`-Dateien im Ordner `translations/` (`pointforge_en.ts`) und werden beim Build neben die
EXE kopiert. PointForge liest die `.ts`-Datei beim Start selbst (kein `lrelease` nötig); eine weitere Sprache ist eine weitere Datei
`pointforge_<code>.ts` im Ordner `translations` neben der EXE, sie erscheint danach in der Auswahl. Die `.ts`-Dateien lassen sich
mit Qt Linguist bearbeiten.

Übersetzt wird erst bei der Anzeige: Menüs, Ribbon (Reiter, Gruppen, Schaltflächen, Tooltips), Auswahlleiste und die Seiten des
Optionen-Fensters. Befehls-IDs (`view.color.rgb`), Aliase, Befehlszeile, Makros, Python und KI-Steuerung bleiben unverändert deutsch
bzw. sprachunabhängig. Noch nicht umgestellt: Dialoge und Meldungen der einzelnen Module; sie erscheinen vorerst deutsch.

Neue Texte: In Befehlen, Einstellungen und Menüs deutsch schreiben wie bisher, dann `python tools/extract_ui_strings.py` ausführen.
Das Skript sammelt alle Titel, Tooltips, Gruppen, Menüpfade, Kategorien und Auswahltexte aus dem Quelltext und ergänzt die `.ts`-Datei
(neue Texte stehen dort als „unfinished“ ohne Übersetzung; vorhandene Übersetzungen bleiben). Neuen Code für Dialoge und Meldungen
schreibt man mit `core::uiText(QStringLiteral("deutscher Text"))`; das Skript erfasst solche Stellen bisher nicht von selbst, sie
müssen im Skript unter `FIXED` oder als Zuweisung an ein Feld stehen.

## Python-Skripte (Plugin `python`, optional)

Das Plugin wird nur gebaut, wenn CMake eine Python-Entwicklungsumgebung findet (Python von python.org, ab 3.9; bei Bedarf
`-DPython3_ROOT_DIR=C:/Pfad/zu/Python`). Fehlt Python, fehlt nur diese Funktion. Unter Windows kopiert der Build `python3xx.dll`
neben die `PointForge.exe` und merkt sich den Python-Ordner; er lässt sich unter Optionen > Python ändern. Der Interpreter
startet erst beim ersten Aufruf.

- `py <Code>`: eine Zeile oder ein Ausdruck, z. B. `py 2+3` oder `py pf.run('select all')`. Der Rest der Zeile wird unverändert
  übergeben. Variablen bleiben zwischen Aufrufen erhalten.
- `py.run <Name oder Pfad>`: Skriptdatei ausführen (Name ohne Pfad: Ordner `%APPDATA%/PointForge/scripts`, `.py` wird ergänzt).
- Beispielskript `samples/scripts/scans_nummerieren.py`: benennt alle oder die gewählten Scans mit Präfix und laufender Nummer um (Fenster mit Vorschau); dazu `pf.scans()[i]["selected"]` und der Befehl `scan.rename`.
- Beispielskript `samples/scripts/zufallsstoerung.py`: verschiebt (max. 10 cm) und dreht (max. 5°) alle Scans zufällig, Höchstwerte per Fenster; schreibt die Werte in eine CSV-Datei (Testdaten für den Best-Fit). Standard: Störung zusätzlich zur jetzigen Lage über den Befehl `register.delta` (Registrierung bleibt); ohne Haken wie früher auf Importlage + Störung.
  Ohne Parameter öffnet sich ein Dateidialog (Werkzeuge > Python). `py.list` listet die Skripte.
- `print(...)` und Fehlermeldungen erscheinen im Protokoll der Befehlszeile. Aufgezeichnete Makros enthalten den `py`-Aufruf,
  nicht die Befehle, die das Skript intern ausführt.

Modul `pointforge` (im Skript schon als `pf` vorhanden):

| Aufruf | Wirkung |
|---|---|
| `pf.run("befehl parameter")` | führt eine Zeile der Befehlszeile aus, wirft `pf.CommandError` bei Fehlern |
| `pf.try_run(zeile)` | wie `run`, liefert aber `(ok, meldung)` |
| `pf.run_many(zeilen)` | mehrere Zeilen nacheinander |
| `pf.scans()` / `pf.stations()` | Scans und Standpunkte als Listen von Dictionaries |
| `pf.points(scan, color=False, intensity=False, registered=True)` | Punkte als NumPy-Array (N×3, Originalkoordinaten, mit Registrierung) |
| `pf.matrix(scan)` | wirksame 4×4-Matrix (Registrierung) |
| `pf.catalog()`, `pf.log(...)` | Befehlskatalog, Zeile ins Protokoll |

NumPy wird nur für `points` und `matrix` gebraucht (`pip install numpy` in der Python-Installation von PointForge). Scans, die nur
als Octree vorliegen, liest `points` für die Dauer des Skripts komplett ein; dafür ist Arbeitsspeicher nötig.
Jeder Befehl, den ein Skript über `pf.run` ausführt, ist wie sonst einzeln rückgängig zu machen.

### Zugriffsstufen (Vorbereitung für die KI-Steuerung)

Jeder Befehl hat eine Stufe (`CommandDescriptor::access`), jeder Aufrufer eine höchste Stufe (`CommandCaller`):
Funktionen < Daten (Standpunkte) < Punkte < Skripte. Die KI darf nur Befehle mit `aiCallable` aufrufen, und zwar über
`commands().run(zeile, ctx, &ctx.aiCaller())` auf; die höchste Stufe steht in Optionen > KI-Assistent > Zugriffsstufe
(Standard: Funktionen). Die Python-Befehle haben die Stufe „Skripte“, sind also für die KI gesperrt, solange die Stufe niedriger ist.
Makros und Skripte erben den Aufrufer: ein Makro oder Skript kann die Stufe nicht umgehen. `commands().catalog(stufe)` liefert nur
die Befehle, die bei dieser Stufe erlaubt sind. Befehle, die Daten oder Punkte liefern oder ändern, bekommen künftig die
Stufe Daten bzw. Punkte.

## Horizontale Flächen ausblenden (Plugin `viewer`)
Ansicht > „Horizontale Flächen ausblenden“ (`view.hideHorizontal`, Parameter `mode`, `angle`) zeichnet Punkte auf waagerechten, ebenen Flächen nicht
(Boden, Decken, Tischplatten). Grundlage ist `core::estimateHorizontal` (Voxelraster, Normale je Zelle durch Hauptkomponentenanalyse, Ebenheit
und Neigungstoleranz, Standard 15°). Die Punkte bleiben im Datenbestand; `PointCloudView::prepare` legt Zellen nur für sichtbare Punkte an.
(Darstellung: Die Punkt-Akteure sind mit `ForceOpaqueOn()` als undurchsichtig gesetzt; ausgeblendete Punkte tragen Alpha 0 im Farbfeld, was VTK sonst als Transparenz der ganzen Szene wertet und die Ansicht verwaschen zeichnet.)
Zweiter Schalter „Punkte ohne Normale ausblenden“ (`view.hideNoNormal`): blendet Punkte aus, die auch in der gröberen Umgebung (Zelle 2-, 4- und 8-fach) weniger als 5 Punkte haben, also wirkliche Streupunkte (`core::estimateHidden`). Eine dünn besetzte Fläche (weit entfernte Wand, ausgedünnte Anzeige bei großen Dateien) bleibt sichtbar; vorher verschwand sie.
Einstellungen: `view/hideHorizontal`, `view/hideHorizontalAngle`, `view/hideNoNormal`. Test: `test_normals`.
Schalter-Befehle: `CommandDescriptor::isChecked` (Menü: Haken, Ribbon: Schaltfläche gedrückt; aktualisiert bei Einstellungs- und Auswahländerungen). Navigation: `view.turntable` / `view/turntable` (`PointCloudView::setTurntable`: Drehen nur um Welt-Z und die waagerechte Bildschirmachse, Elevation auf ±89° begrenzt).
Projektbrowser: Beim Neuaufbau des Baums (z. B. nach dem Eintragen einer Punktnummer eines Ziels) bleiben Blätterstellung und gewählte Einträge erhalten; es wird nicht mehr zum Standpunkt geblättert.
360°-Fenster andockbar: `IWindowHost::createDock` (MainWindow: QDockWidget `pano360`, zuerst schwebend, Anordnung im Fensterzustand); ohne Host bleibt es ein eigenes Fenster.
Notfall-Funktion Ansicht > „Ansicht neu aufbauen“ (`view.rebuild`, F5, Parameter `mode`: `alle` (Standard) schaltet beide Filter aus, `filter` lässt sie): zeichnet die Szene neu und lässt die Punktauswahl neu berechnen.

## Zielpunkte als CSV (Python)
`samples/scripts/zielpunkte_csv.py` hat die Option **Ausgabe: gemittelt** (`ausgabe="gemittelt"`): eine Zeile je Punktnummer mit Punktnummer, X, Y, Z (Mittel der Weltkoordinaten aller Ziele mit dieser Nummer; Ziele ohne Nummer fehlen). `samples/scripts/zielpunkte_csv.py` schreibt die Ziele (Punktnummer, Weltkoordinaten mit wirksamer Registrierung, Scankoordinaten, Scan, Standpunkt, Vorlage,
Entfernung, Eindeutigkeit, Verfahren, Abweichung) in eine CSV-Datei (UTF-8 mit Kennung, Trennzeichen und Dezimalzeichen wählbar). Grundlage ist das neue
`pf.targets()` (`pfpy::Host::targets`, `QtHost::targets` in `PythonModule.cpp`; Weltkoordinaten = `RegistrationManager::effective(scan)` · `local`).

## Intensitäts-/Entfernungsbilder (Plugin `viewer`, `core::PanoramaStore`)

Die Zielsuche nutzt je Standpunkt Intensität (8 Bit) und Entfernung (16 Bit, mm) aus den Scanpunkten. `PanoramaStore` hält sie in Scannerachsen
(`panoramaStoreFromWorld` / `panoramaStoreToWorld`, Test `test_panostore`); bei der Verwendung werden sie in die aktuellen Weltachsen gedreht.
`PanoStoreCache` (Arbeitsspeicher, LRU, Optionen `pano/cacheMB`) hält sie; `ensureStore` holt sie aus dem Speicher, aus dem Projekt oder rechnet sie.
Während der Zielsuche läuft die Berechnung des nächsten Standpunkts in einem Hintergrund-Thread. Befehl `pano.precompute`. Option
`pano/storeInProject` legt sie im Projekt ab (Tabelle `pano_cache`, Projektformat 16).

## Scan umbenennen

Der Projektbrowser benennt über `ProjectTree::rename` um. `ApplicationContext` hält `PointCloudDataset::displayName` dem Namen des Baumknotens gleich (`DataManager::setDisplayName`,
Signal `datasetRenamed`; Abgleich bei jeder Baumänderung und nach dem Laden). Fenster mit Scan-Namen (Zielpunkte, Registrierungsgruppen) aktualisieren sich über das Signal.

## Schnitte (Reiter „Schnitte“, Plugin `viewer`)

`core::SectionManager` (im `ApplicationContext`, `sections()`): waagerechte Schnitte (Id `C0001`, Höhe z, Breite, sichtbar), im Projekt gespeichert (Tabelle `sections`,
Meta `section_counter`, **Projektformat 17**, `test_projectstore`). `PointCloudView::setSectionPlanes` zeichnet je Schnitt Fläche, Scheibenränder und einen Pfeil;
Ziehen am Pfeil/Rand verschiebt in Z (`sectionMoving` → `SectionManager::moveTemporarily`, `sectionMoved` → `setZ`), Doppelklick auf die Fläche meldet
`sectionDoubleClicked`. `SectionWindow` (andockbar, `createDock`) sammelt im Hintergrund die Punkte der sichtbaren Scans in der Scheibe (Chunks und Octree-Knoten, Pruning über
die Höhe der Knotenecken), zeichnet die Aufsicht mit Raster, Maßstab, Legende und Farbmodi (Scan, Intensität, RGB, Höhe). Befehle `section.add/open/width/manage`.

**Senkrechte Schnitte (kind = 1, Projektformat 19):** `Section` hat zusaetzlich `cx, cy, azimuth` (Grad um Z, 0 = parallel zur X-Achse), `u0, u1` (Laenge entlang der
Linie vom Mittelpunkt aus) und `z0, z1`; `SectionManager::addVertical/setVertical/alignToAxis`, Signal `verticalMoving`. `PointCloudView::setVerticalPlanes` zeichnet die
Ebene mit Griffen (cyan = X/Y verschieben, Pfeil = quer schieben, gruen = um Z drehen mit Einrasten bei Vielfachen von 90 Grad, orange = Laenge/Hoehe), Signal
`verticalEdited`. `VerticalSectionWindow` (Seitenansicht) rendert im Hintergrund auf mehreren Kernen direkt aus dem Chunk der 3D-Ansicht (kein Index; Lageaenderung je
Standpunkt wird beim Zeichnen angewendet, auch als Vorschau). Befehle `section.addvertical`, `section.align`. Berichtsbilder: `SectionRender` (`Slab` fuer waagerecht/senkrecht, vorher/nachher parallel, 3 Mio. Punkte je Bild). Vorgabenamen: Optionen `sections/namePrefixH/V`, `ViewerModule::defaultSectionName`. Noch nicht: volle Aufloesung, Scans im Fenster bewegen.

## Zielpunkte-Fenster (Plugin `viewer`)

`TargetListWindow` (andockbar): Tabelle der Zielpunkte mit Scan, editierbarer Punktnummer, RGB- und Intensitätsausschnitt (aus den Scanpunkten
gerechnet, Zwischenspeicher je Ziel) und weiteren Angaben. Erscheint nach „Ziele erkennen“ (gefiltert auf die erkannten Standpunkte) und über
Registrieren > Zielpunkte bearbeiten … (`target.list`). Klick auf den Scan wählt ihn, Klick auf ein Bild öffnet die 360°-Ansicht am Ziel.
Spalte „Vorschlag“: `core::suggestNumbers` (`TargetMatching`, Test `test_targetmatch`) schlägt für Ziele ohne Nummer die Nummer desselben Ziels aus einem anderen Scan vor
(Abstand im Projekt ≤ Suchradius, Entscheidung bei Mehrdeutigkeit über Abstand und Bildähnlichkeit `thumbSimilarity`, je Scan jede Nummer nur einmal).

## Sollkoordinaten (Plugin `registration`)
Passpunkte mit bekannten Koordinaten: `core::ControlPointManager` (Nummer, X, Y, Z, Beschreibung, aktiv; Schlüssel ist die Nummer ohne Beachtung von Groß-/Kleinschreibung),
Teil des Projekts (Tabelle `control_points`, Projektformat 14). Einlesen über den Qt-freien Leser `core::coordfile` (Trennzeichen, Dezimalzeichen, Kopfzeile und
Spalten werden erkannt, Test `test_coordfile`); Fenster mit Vorschau und Spaltenzuordnung, Bearbeitungsfenster (`control.edit`), Befehle `control.import`,
`control.export`, `control.add`, `control.remove`, `control.list`, `control.points`.
Jeder Sollpunkt hat eine Art (`ControlRole`: Transformationspunkt oder nur Passpunkt) und „aktiv“; Zielpunkte ohne Sollkoordinaten lassen sich über
`ControlPointManager::setExcluded` abwählen (Projektformat 15).

## Registrierung mit Sollkoordinaten, Passpunkt-Tabelle und Berichte (Plugin `registration`)
- Rechenkern `core::bestfit`: `ScanInfo::absolute` kennzeichnet einen gedachten, festgehaltenen Scan, dessen Beobachtungen die Sollkoordinaten sind. Ein
  Zielpunkt mit solcher Beobachtung liegt dort fest (geht vor echten Referenzscans) und zählt auch, wenn ihn nur ein Scan sieht. Test `test_bestfit` (Fälle 8, 9).
- `RegistrationFit` (Qt, Plugin): `computeTargetFit` baut die Beobachtungen (Transformationspunkte als absolute Beobachtungen, „nur Passpunkt“ und abgewählte Punkte
  außen vor), rechnet und liefert je Zielpunkt Lage nachher, Restfehler dX/dY/dZ gegen Soll (bzw. gegen das Mittel), RMS (Lage/Höhe) getrennt für
  Transformations- und Passpunkte. `PointTable`: gemeinsame Tabelle für „Zielpunkte und Sollkoordinaten“ und den Reiter „Passpunkte“ im Best-Fit-Fenster
  (Vorschau füllt die Restfehler, Art/Verwenden ändern, Vorschau wiederholen).
- Gewichtung: `Observation::weight` (1/σ²) in `core::bestfit` (gewichtetes Horn-Verfahren in `fitRigid`, gewichtete Mittelung der Punktlage), σ je Zielpunkt in
  `ControlPointManager::setSigmaMm` (Tabelle `point_sigma`, Format 15), Spalte „σ mm“ in der Passpunkt-Tabelle, Befehl `control.sigma`. Test `test_bestfit` (Fall 10).
- `core::ReportManager`: Berichte (PDF) im Projekt (Tabelle `reports`, Format 15). Beim Anwenden erzeugt `RegistrationReport` (QPdfWriter + QTextDocument, A4 quer)
  einen PDF-Bericht; Projektbrowser: Registrierung > Berichte (öffnen, speichern unter, umbenennen, löschen).

## Ansicht begrenzen (Quader) und Ausschnitte

Mit `Q` (aenderbar unter Optionen > Kuerzel) oder Ribbon Ansicht > Ansichten > "Begrenzungsquader anzeigen/bearbeiten" zeichnest du im Viewer einen achsenparallelen Quader um die Punktwolke. Die Flaechen lassen sich mit der Maus ziehen, der ganze Quader verschieben (kein Drehen). Waehrend des Ziehens zeigt der Viewer sofort nur die Punkte im Quader (Begrenzung auf der Grafikkarte); beim Loslassen werden die angezeigten Punkte neu aus dem Bestand gewaehlt, bei Octree-Datensaetzen werden nur Knoten im Quader geladen, die Punktbudget-Verteilung gilt dann fuer den Ausschnitt. "Ausschnitt aus Quader speichern" legt den Quader als Ausschnitt ab.

Im Projektbrowser gibt es den Sammelpunkt **Ausschnitte**: **Gesamt** schaltet auf die gesamte Punktwolke zurueck, darunter stehen die gespeicherten Ausschnitte (die aktive ist fett mit Punkt markiert). Ein Klick aktiviert den Eintrag. Kontextmenue: Ausschnitt anzeigen, Umbenennen, Quader durch aktuellen Quader ersetzen, Loeschen, Quader anzeigen/bearbeiten, Ansicht aus Quader speichern. Ausschnitte stehen in Weltkoordinaten und werden im Projekt gespeichert (Formatversion 5); nach dem Laden ist "Gesamt" aktiv. Drehen: Strg gedrueckt halten und mit der linken Maustaste ziehen dreht den Quader um die Hochachse (Z) durch seine Mitte (am besten in der Draufsicht). Der Drehwinkel wird mit der Ausschnitt gespeichert (Formatversion 6, aeltere Projekte laden mit Winkel 0). Beim Bearbeiten wird der Quader nur auf der Grafikkarte angewendet, bei sehr grossen Wolken zeichnet der Viewer waehrenddessen nur eine ausgeduennte Vorschau (rund 2 Mio. Punkte). Die Punkte werden erst neu gewaehlt, wenn Maus und Kamera etwa eine Sekunde ruhen (bei grossen Szenen im Speicher ab 3 Mio. Punkten in einem Hintergrund-Thread, die Ansicht bleibt bedienbar; die alte Ansicht bleibt stehen, bis die neue fertig ist), wenn du die Bearbeitung beendest (Q erneut) oder wenn der Quader ueber den zuletzt gewaehlten Bereich hinausgeht. Groesse und Farben der Griffe (je Kugel eine Farbe: -X, +X, -Y, +Y, -Z, +Z, Mitte) stehen unter Optionen > Darstellung > Begrenzungsquader. Die dynamische Punktgroesse wird waehrend der Quader-Bearbeitung ausgesetzt (Optionen > Darstellung > Punktwolke, ein/aus), das haelt die Ansicht bei sehr grossen Wolken fluessig; nach dem Beenden wird wieder gemessen. Gedreht wird nur um die Hochachse, nicht gekippt. Grenzen: Standpunktkugeln und Horizontflaeche werden nicht begrenzt.

### Ausschnitt aus einem Schnitt

Knopf "Ausschnitt anlegen" in `SectionWindow` und `VerticalSectionWindow` -> `SectionManager::requestCreateView` / Signal `createViewRequested` -> `ViewerModule::createViewFromSection`: waagerecht Ausdehnung (`x0..y1` oder Szene) und `z +- width/2`; senkrecht die Scheibe um den Schnittmittelpunkt (`u0..u1` entlang der Linie, `width` quer, `z0..z1`) als Quader um die Streckenmitte mit `yaw = azimuth`. Name = Schnittname, danach `ViewManager::activate`.

### Zuletzt benutzte Projekte (Datei-Menue)

`ProjectModule` fuehrt in QSettings ("PointForge"/"PointForge", `project/recent`, neueste zuerst, hoechstens 5, absolute Pfade) die zuletzt geoeffneten oder gespeicherten Projekte (`addRecentProject` in `loadFrom`/`saveTo`, `removeRecentProject` bei fehlender Datei). `MainWindow::fillRecentProjects` haengt beim Aufklappen des Datei-Menues die Eintraege "1  <Pfad>" ... vor "Beenden" ein; ein Klick ruft `project.open.recent` (Parameter `file`, Kurzname `openrecent`, ohne Menue-/Ribbon-Eintrag) mit Rueckfrage zu ungespeicherten Aenderungen.

### Ribbon-Gruppe "Ausschnitte" (Reiter Ansicht, mit Symbolen)

`RibbonBar`: Aufklappknopf fuer `view.clip.all` (`m_clipButton`, `fillClipMenu`: Gesamt, Gruppen als Untermenue, Ausschnitte ohne Gruppe; Text/Symbol folgen `ViewManager::changed`), `view.clip.grid` ("Rastern", gross), `view.clip.edit` als Schalter (`isChecked` = `ViewManager::editing`, Symbole `clip_box_on/off`), `view.clip.update` (Quader des einzelnen aktiven Ausschnitts ersetzen, `updateBox`), `view.clip.save` ("Neuer Ausschnitt") und `view.clip.fromview`: `PointCloudView::visiblePointBounds` bildet die Punkte der Szene (Stichprobe bis 1,5 Mio.; ausgeblendete und von der Begrenzung abgeschnittene Punkte zaehlen nicht) mit `CameraState::viewProj` in den Clip-Raum ab und liefert den Quader um die im Bild sichtbaren; `ViewerModule` legt daraus einen Ausschnitt an und aktiviert ihn (ist genau ein gedrehter Ausschnitt zu sehen, wird der Quader in dessen Drehung bestimmt, `visiblePointBounds(out, yaw)`, sonst Drehung 0). Symbole `clip_*` aus der Tafel des Benutzers zugeschnitten (`libs/pc_gui/resources/icons`, `pc_gui.qrc`).

### Ausschnitte in 3D wählen (Übersichtsfenster)

Befehl `view.clip.overview` (Ribbon Ansicht > Ausschnitte > "3D Auswahl" vor "Rastern", Schalter mit Symbolen `clip_overview_on/off`, `isChecked` = Fenster offen; das Ribbon wird ueber `SettingsRegistry::changed("view/overviewOpen")` nachgezogen; Menue Ansicht), `plugins/viewer/src/ClipOverviewWindow.*`: andockbares Fenster (`createDock("clipoverview")`, Rueckfall: eigenes Fenster) mit einer zweiten `render::PointCloudView`. Die Vorschau berechnet `ViewerModule::openClipOverview` im Hintergrund (Punktzahl nach Einstellung `view/overviewBudgetMpts`, Standard 0 = wie das Hauptfenster (`view/lodBudgetMpts`, dann auch dessen `view/lodMinSpacingPx`), sonst die gewaehlte Zahl mit `minSpacingPx` 4: Speicherteil ueber `buildScene` ohne Begrenzung, Octrees ueber `core::selectNodes` mit der Aufsichtskamera des Fensters); die Quader aller `ViewManager::views()` stehen in Szenenkoordinaten (Welt − Bezugspunkt `m_ref`) und werden mit `PointCloudView::setBoxOutlines(boxes, colors, width)` gezeichnet (Farbe je Quader: gewaehlt gelb, im Hauptfenster aktiv gruen, sonst orange). Auswahl "Box": Ereignisfilter, Klick ohne Ziehen (< 5 px), Trefferpruefung ueber die konvexe Huelle der projizierten Ecken (`CameraState::viewProj`), kleinste Flaeche zuerst, wiederholter Klick wechselt; links ziehen dreht (`setMouseMapping(-1, 0, 2)`). Auswahl "Punktwolke": `setSelectionMode(3)`, `pointWindowSelected(planes, op)`, jeder Vorschaupunkt in den Ebenen wird gegen die (gedrehten) Quader getestet (Stichprobe bis 2 Mio.), Auswahlfeld `m_ruleBox` (Kleinste Box = Vorgabe / Alle Boxen = jeder Quader mit gewaehlten Punkten); gleiche Quadermengen werden als Signatur gezaehlt; liegen alle Punkte in einem Quader, wird nur der mit den wenigsten Vorschaupunkten gewaehlt und sofort angezeigt (`showSelection`), sonst greedy-Ueberdeckung nach dem Verhaeltnis neu gedeckter Punkte zu Gesamtpunkten des Quaders. "Auswahl anzeigen" = `ViewManager::activate(erste)` + `setActive(rest, true)`, "Gesamt" = `showAll()`; das Fenster haengt an `ViewManager::changed`.

### Ausschnitte als Raster erzeugen

Ribbon Ansicht > Ausschnitte > "Rastern" (Symbol `clip_grid`, zwischen Gesamt und Begrenzung; Menue Ansicht > "Ausschnitte als Raster erzeugen", Befehl `view.clip.grid`, `plugins/viewer/src/ClipGridDialog.*`) öffnet einen nicht modalen Dialog mit Größe, Position (untere Ecke) und Drehung des Begrenzungsquaders. Die Felder sind mit dem Quader im Viewer in beide Richtungen abgeglichen (`ViewManager::setClip` / Signal `clipChanged`). Der Quader ist der erste Ausschnitt; die weiteren entstehen im Koordinatensystem des (gedrehten) Quaders nach +X (Spalten) und +Y (Zeilen), angrenzend oder mit Überlappung (Meter oder Prozent der Größe je Richtung), Anzahl von Hand oder "Automatisch bis zum Rand des Ausschnitts" (der beim Start angezeigte Ausschnitt, bei Gesamt die ganze Punktwolke). Die Rechnung steht Qt-frei in `core::tileGridTiles` / `tileGridCover` (`TileGrid.h`, Test `test_tilegrid`); Schritt = Größe − Überlappung, die Höhe (Z) bleibt gleich. Knopf "Vorschau" (`ViewerModule::setGridPreview`, `PointCloudView::setBoxOutlines`): ganze Punktwolke im Punktbudget plus alle Kacheln als Rahmen, Begrenzung ruht (`m_gridPreview`), folgt den Eingaben, Ende stellt den Quader wieder her. "Ausschnitte erzeugen" schließt den Dialog. Alle Ausschnitte kommen in eine neue Gruppe (Namen "<Gruppe> Z<Zeile> S<Spalte>") und bilden einen Rückgängig-Schritt (`UndoStack::beginBlock`). Grenze: höchstens 2000 Ausschnitte je Aufruf.

### Mehrere Ausschnitte und Gruppen

Unter **Ausschnitte** hat jeder Ausschnitt ein Häkchen: Mit mehreren Häkchen zeigt der Viewer die Vereinigung aller gewählten Quader gleichzeitig (Punktbudget und Octree-Nachladen gelten dann für alle Quader zusammen). Ein Klick auf den Namen zeigt nur diesen einen Ausschnitt. **Gesamt** schaltet alle Ausschnitte aus und zeigt die ganze Punktwolke.

Gruppen: Ausschnitte lassen sich wie alle Eintraege am Piktogramm auf eine Gruppe ziehen (auf "Ausschnitte" oder "Gesamt" gezogen: ohne Gruppe). Rechtsklick > "Neue Gruppe …" oder an einem Ausschnitt "In Gruppe verschieben" (auch für mehrere markierte Ausschnitte, Strg/Umschalt + Klick). Das Häkchen einer Gruppe schaltet alle Ausschnitte darin ein oder aus (Mischzustand als hellblaues Quadrat im Kästchen, wie bei Ordnern und Wurzeln der Punktwolken, CAD und BIM; "Gesamt" zeigt dasselbe hellblaue Quadrat, solange nichts begrenzt ist); ein Klick auf den Gruppennamen zeigt nur diese Gruppe. Ansichten und ganze Gruppen lassen sich per Rechtsklick kopieren (Kopie mit Namenszusatz "(Kopie)", gleiche Gruppe bzw. neue Gruppe). Gruppen lassen sich umbenennen und auflösen (die Ansichten bleiben). Gruppen und Zuordnung werden im Projekt gespeichert (Formatversion 7); welche Ausschnitte gerade eingeschaltet sind, nicht.

Bearbeiten (Quader zeichnen, ziehen, drehen) geht, solange höchstens eine Ansicht eingeschaltet ist. Sind mehrere an, beginnt "Begrenzungsquader anzeigen/bearbeiten" mit einem neuen Quader. Bei mehreren Quadern wird die Szene selbst auf die Quader eingeschränkt (kein Begrenzen auf der Grafikkarte), das Umschalten dauert deshalb bei großen Wolken im Speicher so lange wie ein Neuaufbau, im Hintergrund.

## Maussteuerung und Auswahl von Scans

- **Ansicht:** Drehen = mittlere Maustaste, Verschieben = rechte Maustaste, Zoomen = Mausrad. Die Tasten (auch mit Strg/Umschalt/Alt) sind unter *Optionen > Eingabe > Maus* frei waehlbar.
- **Auswahl von Scans** (funktionsuebergreifend, z. B. fuer die Registrierung): Schaltflaechen oberhalb des Ribbons.
  - Auswahlfeld neben den Schaltflaechen: *Standpunkt (Bubble)*, *Gesamter Scan*, *Teilscan*.
  - *Scan picken*: Klick waehlt bei *Standpunkt* die Kugel (Bubble, muss eingeblendet sein), sonst den Scan des vordersten Punktes im Pickradius (Standard 6 px; *Optionen > Eingabe > Auswahl*). Klick ins Leere hebt die Auswahl auf.
  - *Scans per Fenster*: Fenster aufziehen. *Standpunkt*: alle Kugeln, deren Mittelpunkt im Fenster liegt. *Gesamter Scan*: nur Scans, deren angezeigte Punkte alle im Fenster liegen. *Teilscan*: Scans mit mindestens einem Punkt im Fenster. Ein einfacher Klick pickt ebenfalls.
  - Umschalt = zur Auswahl hinzufuegen, Strg = umschalten, sonst ersetzen. *Auswahl aufheben* leert die Auswahl.
  - Gewaehlte Scans werden orange eingefaerbt. Die Auswahl liegt in `ApplicationContext::selection()` (`SelectionManager`, interne Standpunkt-IDs).
  - Gewaehlte Scans sind im Projektbrowser markiert (und umgekehrt: Objekte im Baum markieren waehlt deren Scans).
  - Waehrend der Begrenzungsquader bearbeitet wird, gehoert die linke Taste dem Quader; die Auswahl ist dann aus.

### Drehzentrum

Beim Drehen (Standard: mittlere Maustaste, frei belegbar) ist das Drehzentrum der Punkt unter dem Mauszeiger (der der Kamera
nächste Punkt im Pickradius, mindestens 8 Pixel). Zeigt der Mauszeiger auf keinen Punkt, wird um den Schwerpunkt der angezeigten
Punkte gedreht. Das Zentrum wird beim Drücken der Taste festgelegt und bleibt während der Drehung fest; seine Lage im Bild wird nach jedem Drehschritt mit VTKs eigener Projektion geprüft und nachgeführt, es wandert also nicht. Solange gedreht wird, zeigt ein kleines Achsenkreuz (X rot, Y grün, Z blau, ca. 45 Pixel, immer im Vordergrund) das Drehzentrum.

## 360°-Ansicht eines Standpunkts
Andere Standpunkte erscheinen als Kugeln (`PanoramaWindow::StationMark`, gefüllt von `ViewerModule::refreshPanoStations`: Richtung und Entfernung zum Mittelpunkt der Ansicht im Weltsystem, Durchmesser und Farbe wie in der 3D-Ansicht). Schalter: Haken „Standpunkte“, Taste B, Kontextmenü; gespeichert unter `pano/showStations`. Doppelklick auf eine Kugel ruft `onStationActivated` und damit `showPanorama(index)` im selben Fenster auf.


- **Doppelklick auf die Kugel (Bubble)** eines Standpunkts oeffnet ein eigenes Fenster mit der 360°-Ansicht (Kugel-/equirektangulare Projektion). Im Fenster: linke Maustaste ziehen = umschauen, Mausrad = Zoom, Doppelklick = Ansicht zuruecksetzen, Esc = schliessen.
- Quelle: Hat die Datei ein Panoramabild (E57 `images2D`, Kugelprojektion, JPEG oder PNG), wird es beim Import dem Scan zugeordnet (ueber `associatedData3DGuid`), im Projekt gespeichert (Format 8) und angezeigt. Sonst wird das Panorama aus den Punkten des Standpunkts berechnet (RGB, sonst Intensitaet; 2048 x 1024, ab 6 Mio. Punkten 4096 x 2048; bei Octree-Scans werden bis zu 8 Mio. Punkte grob nach fein gelesen).
- Scans mit eingebettetem Bild haben im Projektbrowser darunter (aufklappbar) den Eintrag *360°-Bild*; Doppelklick oder Rechtsklick > *360°-Bild anzeigen* oeffnet dasselbe Fenster.
- Nicht unterstuetzt: Wuerfel-/Lochkamera-Bilder (Pinhole) und zylindrische Bilder. Das Bild ist nicht mit der 3D-Ansicht gekoppelt (Blickrichtung wird nicht uebernommen).

### 360°-Ansicht: Darstellungen und Reflektivität

Oben links im Fenster wählt man die Darstellung: **Kamera** (ausgegraut, wenn der Standpunkt kein Foto hat), **Scanpunkte RGB**,
**Scanpunkte Normalen**, **Scanpunkte Intensität** und **Scanpunkte Reflektivität (entfernungskorrigiert)**. Die Punktbilder werden
beim ersten Wählen einer Punkt-Darstellung aus den Punkten des Standpunkts berechnet (alle vier zusammen, Hintergrund-Thread);
Bildbreite 2048 / 4096 / 8192 Pixel je nach Punktzahl. Ohne Intensitätswerte sind Intensität und Reflektivität ausgegraut.
Die Normalen stammen aus dem Entfernungsbild.

**Reflektivität** = Intensität × Entfernung² (gleiches Material liefert dann in jeder Entfernung ähnliche Werte), Bereich 2 % bis
99,5 % der Werte, Darstellung in Graustufen (schwarz-weiß). Reflektierende Ziele (Papier- oder Folien-Targets) heben sich
dadurch ab. Dieselbe Darstellung gibt es im Hauptfenster unter Ansicht > Farbmodus > „Reflektivität (entfernungskorrigiert)“
(Befehl `view.color.reflectance`); sie braucht Intensität und Standpunktzuordnung der Punkte. Die einfache 1/r²-Korrektur berück-
sichtigt weder den Auftreffwinkel noch eine im Scanner schon eingebaute Entfernungskorrektur; ist die Intensität bereits
korrigiert, ist „Intensität“ die bessere Darstellung. Bei Octree-Szenen wird der Farbbereich bei jedem Nachladen neu bestimmt.

### Schärfe der 360°-Ansichten

Aus E57-Einzelbildern (Würfelseiten) zusammengesetzte Panoramen entstehen in voller Bildauflösung (Breite = 4 × Seitenbreite,
bis 12288 Pixel) und werden mit JPEG-Qualität 97 abgelegt. Schon importierte Projekte behalten ihr altes Panorama; zum Schärfen
die E57-Datei erneut importieren. Mehr Schärfe als die Kamera des Scanners liefert, ist nicht möglich. Für die Targeterkennung ist
die Punktintensität die bessere Grundlage.

## Hilfe (F1)

**F1** öffnet das Hilfefenster; steht der Fokus in einem Dialog oder Fenster mit eigenem Thema (Optionen, 360°-Ansicht, Zielvorlagen, Ziele erkennen, Kamerabild schärfen, Registrierung, Projektbrowser, Befehlszeile, 3D-Ansicht), erscheint gleich dieses Thema. Menü „Hilfe“: Hilfe anzeigen, Befehlsübersicht, Über PointForge. Befehlszeile: `help.show [topic]` (Kurznamen `handbuch`, `hilfefenster`).

- **Fenster:** links Inhaltsverzeichnis und Suchfeld, rechts das Thema; Zurück/Vor/Startseite in der Werkzeugleiste. Die Suche verlangt alle eingegebenen Wörter, ignoriert Groß-/Kleinschreibung und Umlaute und ordnet Treffer im Titel höher ein. Liegt ein modaler Dialog offen, wird das Hilfefenster ebenfalls modal, damit man es bedienen kann.
- **Inhalte:** Markdown-Dateien in `help/<sprache>/` (Quellordner `help/`, beim Build neben die EXE kopiert). Die Gliederung steht in `toc.txt` (je Zeile eine Themen-ID, zwei Leerzeichen je Ebene). Die erste Zeile eines Themas `# Titel` ist sein Titel; Querverweise: `[Text](topic:id)`. Das Thema „Befehlsübersicht“ (`befehle`) wird beim Öffnen aus der CommandRegistry erzeugt und enthält alle vorhandenen Befehle mit Menüpfad, Kurzname, Kürzel und Parametern. Fehlt die Sprache, wird Deutsch gezeigt; eine weitere Sprache ist ein weiterer Ordner `help/<code>/`.
- **Neue Themen/Dialoge:** Datei `help/de/<id>.md` anlegen und in `toc.txt` eintragen; für F1 im Dialog `setProperty("helpTopic", "<id>")` setzen (gilt auch für Kindfenster). `test_helpindex` prüft, dass jeder Verweis und jede Gliederungs-ID ein Thema hat.

## Oberfläche anpassen (wie die CUI in AutoCAD)

Menü, Ribbon und Kürzel sind anpassbar. Menü und Ribbon lesen ihre Befehle über `CommandRegistry::all()`; diese Liste legt die Anpassung des Benutzers (`UiCustomizationData`, Datei `%APPDATA%/PointForge/ui-layout.pfu`) über die Standardwerte der Befehle (`find()` liefert weiter die Standardwerte). Die Datei enthält nur Abweichungen; „zurücksetzen“ löscht Einträge. Dadurch gelten Anpassungen auch für später hinzugekommene Befehle, und Hilfe, Befehlszeile und Menü zeigen dasselbe.

- **Anpassbar je Befehl:** Name (`title`), Kürzel, Menüordner (`menu`, ohne den Befehlsnamen; `-` = kein Menüeintrag), Ribbon-Reiter (`tab`, `-` = nicht im Ribbon), Gruppe, Reihenfolge. Dazu Name und Reihenfolge der Ribbon-Reiter und die Reihenfolge der obersten Menüs.
- **Befehle:** `ui.list [filter]`, `ui.set <befehl> <feld> <wert>`, `ui.hide <befehl> [menu|ribbon|all]`, `ui.show`, `ui.reset [all|befehl]` (auch Menü Werkzeuge > Oberfläche zurücksetzen), `ui.tabtitle`, `ui.taborder`, `ui.menuorder`, `ui.export`, `ui.import`. Jeder Befehl speichert und baut Menü und Ribbon sofort neu auf (`MainWindow::refreshCommandUi`); die Anordnung der Fenster bleibt.
- **Feste Teile als Befehle:** `app.quit` (Datei/Beenden, Strg+Q), `view.projectbrowser`, `view.selectionbar`, `select.pick`, `select.window`, `select.target`, `select.clear` (Menü Bearbeiten/Auswahl). Die Auswahlleiste selbst ist weiter im Code aufgebaut, ruft aber dieselben Selektionsfunktionen auf.
- **Schutz:** `help.show` und `ui.reset` bleiben im Menü (`CommandRegistry::uiProtected`), die Befehlszeile geht immer. Doppelte Kürzel werden abgelehnt. Eine fehlerhafte Datei ändert beim Import nichts; beim Start werden lesbare Zeilen übernommen und der Fehler in der Statuszeile gemeldet.
- **Arbeitsbereiche (wie in AutoCAD):** benannte Anpassungen als Dateien `%APPDATA%/PointForge/workspaces/<Name>.pfu`, optional mit der Fensteranordnung (`QMainWindow::saveState`, Base64, Zeile `windowstate`). „Standard“ ist fest eingebaut (leere Anpassung, keine Datei, nicht löschbar). Auswahlfeld mit Knopf unten rechts in der Statusleiste; Befehle `ui.workspace [name]`, `ui.workspace.list`, `ui.workspace.save <name> [overwrite]`, `ui.workspace.delete <name>`; Menü Werkzeuge > Arbeitsbereich speichern unter … / löschen …. Die `ui.*`-Änderungen gehen in den aktiven Arbeitsbereich (`MainWindow::commitUiEdit`); am Standard entsteht automatisch „Eigenes Layout“. Beim Wechsel wird die gespeicherte Fensteranordnung hergestellt, beim Start gilt die zuletzt benutzte Anordnung (`window/state`) und der zuletzt benutzte Arbeitsbereich (`ui/workspace`). Die frühere Einzeldatei `ui-layout.pfu` wird einmalig als „Mein Layout“ übernommen (`CommandRegistry::migrateOldUi`).
- **Noch offen:** Bearbeitungsfenster mit Ziehen und Ablegen, eigene Symbolleisten, Symbole, Umbenennen von Arbeitsbereichen. Die Auswahlleiste über dem Ribbon ist fest.
- `test_uicustomization` prüft Datei hin und zurück (mit Fensteranordnung), Namen von Arbeitsbereichen, Wirkung auf die Platzierung (Umbenennen, Verschieben, Ausblenden, Schutz) und fehlerhafte Dateien.

## Eigenschaftenfenster (`pc::gui::PropertiesPanel`)

Andockbares Fenster rechts (Befehl `view.properties`, Strg+1, `libs/pc_gui/src/PropertiesPanel.cpp`), Vorbild: Eigenschaftenpalette in AutoCAD. Die Auswahl liefert `ProjectBrowser::selectedObjectsChanged(types, ids)` (Objektarten `scan`, `folder`, `view`, `viewgroup`, `viewall`, `section`, `cs`, `cadline`, `reggroup`, `other`; Zuordnung aus `kKindRole` in `emitSelectedObjects`). Je Art baut eine Seitenfunktion (`scanPage`, `viewPage`, `sectionPage`, ...) eine `Page` aus `Prop`-Zeilen (Kategorie, Beschriftung, Art `Info/Text/Number/Check/Choice`, Wert und Setzer-Funktion); fehlt der Setzer, ist die Zeile nur zur Anzeige. Eingabefelder sind `QLineEdit`/`QDoubleSpinBox` (ohne Pfeile, `keyboardTracking` aus)/`QCheckBox`/`QComboBox` als Item-Widgets des Baums; `commit` ruft den Setzer, danach wird die Seite neu gelesen (auch bei Ablehnung: alter Wert). Neuaufbau, entprellt (120 ms), bei Signalen von `DataManager`, `RegistrationManager`, `ViewManager`, `SectionManager`, `CoordinateSystemManager`, `CadManager`, `ProjectTree`; solange ein Eingabefeld Fokus hat, wird aufgeschoben. Scan: Lage ueber `RegistrationManager` (Standpunkt X/Y/Z = `applyWorldDelta`, Korrekturparameter = `setScanTransform` mit Winkeleinheit aus `registration/angleUnit`). Ausschnitt: Mitte/Groesse/Drehung ueber `ViewManager::updateBox`; die Punktzahl im Ausschnitt zaehlt `core::countPointsInBox` (`PointCount.h`, Hintergrund-Thread, Octree-Knoten ganz innen ohne Lesen, ganz aussen uebersprungen, nur Randknoten gelesen; Ergebnis je Quader/Daten-Signatur gemerkt, abbrechbar); Test `test_pointcount` (Qt-/Eigen-frei nicht gebaut: Eigen fehlt in der Entwicklungsumgebung, der Test wurde nur von Hand nachgerechnet). Neue Objektarten: Art im Projektbrowser melden, Seitenfunktion und Zeile in `pageFor` ergaenzen.

## Seitenleisten und mehrere Projektfenster

`pc::gui::DockSideBars` (`libs/pc_gui/src/DockSideBars.cpp`): zwei senkrechte, feste `QToolBar` (links/rechts, immer sichtbar, damit man darauf ablegen kann; Namen `DockSideBarLeft/Right`). Alle Docks werden mit `add` bekannt gemacht (Projektbrowser, Eigenschaften, zusaetzliche Projektfenster, `MainWindow::createDock`), haben aber **keinen** Eintrag. Qt dockt ein ueber einer Werkzeugleiste losgelassenes Fenster nicht an; `poll` (40 ms, Maustaste unter Windows per `GetAsyncKeyState`, weil das System schwebende Fenster in einer eigenen Schleife verschiebt) merkt sich ein an der Titelleiste gegriffenes schwebendes Fenster (`m_gripped`) und wertet das Loslassen aus: Zeiger ueber einer Leiste (`barAt`) -> `pinOwn` (eigener Eintrag, `QAction` mit Buchstabensymbol), das Fenster wird sofort angedockt und mit den anderen sichtbaren Fenstern dieser Seite als Reiter gestapelt (`layoutGroup`, keine Teilung der Ansicht); Zeiger ueber einem angehefteten Fenster (`pinnedAt`) -> `joinGroup` (kein eigener Eintrag, `m_primary` ordnet es dem Eintrag zu, `m_order` die Reihenfolge oben/unten, `layoutGroup` stellt die Fenster der Gruppe uebereinander); sonst, falls es angeheftet war, `unpin`. Klick auf den Eintrag (`toggle`) blendet alle Mitglieder der Gruppe ein bzw. aus; sie bleiben sichtbar, bis wieder auf den Eintrag geklickt wird. Die Reihenfolge der Eintraege aendert man per Ziehen (`DockSideBars::eventFilter` auf den Schaltflaechen: Maus druecken, mehr als `startDragDistance` bewegen -> Einfuegemarke `m_indicator` aus `dropBefore`; beim Loslassen wird der Klick unterdrueckt und `moveEntry` per `QTimer::singleShot(0)` ausgefuehrt, weil dabei die Schaltflaeche neu entsteht; `pinList` schreibt die Eintraege in Leistenreihenfolge, `restorePins` legt sie in Listenreihenfolge an). Die Zuordnung steht in `QSettings` (`ui/sidebarPins`, Eintraege `Dock|l/r|Primaerdock`) und wird nach `restoreState` mit `restorePins` angewendet (die Fenster werden dabei eingeklappt). Zusaetzliche Projektfenster: Einstellung `ui/projectWindows` (JSON `[[Name, [Basisknoten, ...]], ...]`, die aeltere Form mit einem Text statt der Liste wird weiter gelesen, Tabelle als Sonderfall in `OptionsDialog::Impl::makeProjectWindowsEditor`), `MainWindow::rebuildProjectWindows` legt `ProjectBrowser`-Instanzen mit `baseId` an (objectName `ProjectBrowserDock_<n>`). `ProjectBrowser::rebuild` hebt die Knoten mit den Basis-Kennungen (`baseIds`, mehrere moeglich; liegt einer unter einem anderen gewaehlten, zaehlt nur der obere) aus dem fertigen Baum und zeigt nur sie; `baseNodeChoices` liefert die waehlbaren Knoten (Wurzeln, Ordner, feste Sammelpunkte `root.view/registration/coordsys/classes/trash/sections`).

## Oberflaeche anpassen (`UiCustomizeDialog`)

Befehl `ui.customize` (Alias `cui`; Menue Werkzeuge, Statusleisten-Knopf "...", Rechtsklick-Menue). `libs/pc_gui/src/UiCustomizeDialog.cpp`: Kopf mit Arbeitsbereich (wechseln ueber `MainWindow::switchWorkspace`, speichern/loeschen ueber die Befehle `ui.workspace.save/delete`), Reiter "Fenster" (alle Docks aus `DockSideBars::docks()`: sichtbar, Position, Leiste; sofort wirksam ueber `setDockVisible/setPinned/addDockWidget`) und Reiter "Ribbon, Menue und Kuerzel" (Tabelle der Befehle aus `CommandRegistry::all()`; Aenderungen laufen ueber den Befehl `ui.set`, der Kuerzel prueft, im Arbeitsbereich speichert und Menue/Ribbon neu aufbaut). `MainWindow::createPopupMenu` liefert das Rechtsklick-Menue (Fensterliste, Arbeitsbereiche). Die Fensteranordnung eines Arbeitsbereichs (`UiCustomizationData::windowState`) ist jetzt `Base64(saveState())~Eintraege;der;Seitenleisten` (`windowStateBlob`, Lesen in `switchWorkspace`; alte Eintraege ohne "~" funktionieren weiter). Zusaetzliche Projektfenster stehen per `splitDockWidget` unter dem Projektbrowser (keine Reiter).

## Struktur

```text
libs/pc_base      Basistypen ohne Qt (statisch)
libs/pc_core      Datenmodell, Manager, CommandRegistry, ModuleManager, Plugin-Schnittstellen
libs/pc_io        Projektdatei: ProjectStore (SQLite .pcp plus Datendatei .pcpdata), ohne Qt, mit Tests
libs/pc_render    VTK-Anbindung, PointCloudView, Farbmodi
libs/pc_gui       Hauptfenster, Menueleiste, Ribbon, Projektbrowser, Fortschrittsdialog
app               main()
plugins/viewer    Viewer als Plugin (Pflichtmodul)
plugins/project   Neu, Oeffnen, Speichern (Pflichtmodul)
plugins/import      Befehl "Punktwolke importieren" (Pflichtmodul)
plugins/io_text   Import ASCII und PLY (Parser ohne Qt, mit Tests)
plugins/io_ptx_las   Import PTX und LAS (Leser ohne Qt, mit Test)
plugins/io_e57    Import E57 (libE57Format, Umrechnungen mit Tests)
samples           Beispieldateien zum Importieren
cmake             Hilfsfunktionen und Abhaengigkeitspruefung
```

Weitere Plugins (`io_e57`, `io_las`, `io_pcl`, `registration`, `feature`, `analysis`, `classification`, `ai`) legst du unter `plugins/<name>/` an. Die oberste `CMakeLists.txt` nimmt sie automatisch auf, sobald der Ordner existiert.

## Bekannte Luecken

- Dieses Geruest wurde nicht kompiliert, weil in der Entstehungsumgebung weder Qt noch VTK installiert werden konnten. Rechne beim ersten Bauen mit kleinen Anpassungen, am ehesten bei den vcpkg-Feature-Namen (`vtk[qt]`) und den VTK-Komponentennamen.
- Der E57-Import ist nicht gegen echte E57-Dateien getestet (in der Entstehungsumgebung gibt es weder Qt noch libE57Format). Die Umrechnungen (Pose, Kugelkoordinaten, Farbe, Intensitaet) sind getestet, das Lesen ueber libE57Format ist nach der Dokumentation geschrieben. Bei Compilerfehlern in `plugins/io_e57/src/E57Import.cpp` bitte `E57SimpleData.h` und `E57SimpleReader.h` aus `vcpkg_installed/.../include/E57Format` schicken.
- Das Ribbon zeigt nur Text, Symbole folgen mit den Icon-Ressourcen. Schnellzugriff, Projektbrowser und Eigenschaftenfenster fehlen noch (Meilenstein 4). Menueleiste und Ribbon bauen sich aus der CommandRegistry auf: neue Befehle erscheinen dort automatisch (Felder `menuPath`, `ribbonTab`, `ribbonGroup`, `order`, `shortcut`).
- Die Projektdatei speichert keinen Undo-Verlauf. Beim Speichern wird immer der ganze Bestand geschrieben (kein inkrementelles Speichern).
- `vcpkg.json` enthaelt eine feste `builtin-baseline`. Wenn du vcpkg spaeter aktualisieren willst, aendere sie mit `vcpkg x-update-baseline`.
- Das Skript nutzt `C:\vcpkg`, falls vorhanden (oder `PF_VCPKG_ROOT`), und nicht die vcpkg-Kopie von Visual Studio unter Program Files.
- Qt und VTK sind absichtlich schlank konfiguriert, weil das Bauen von OpenSSL auf dem Entwicklungsrechner abstuerzte (Perl: "Access violation"). Die optionalen Features `io-las` (PDAL/GDAL) und `algorithms` (PCL) koennen OpenSSL oder andere schwere Pakete wieder nachziehen. Schau dann vor dem langen Bau in die Paketliste, die vcpkg am Anfang ausgibt.

### Ziele im 360°-Bild und Prüfungen gegen Fehltreffer

- Die Ziele eines Standpunkts erscheinen als Ring mit Nummer im 360°-Bild (Kamerabild und Punktbilder), solange ihr Haken im Projektbrowser gesetzt ist (grün: erkannt, gelb: von Hand).
- Ein Treffer wird nur übernommen, wenn (1) der Vergleich mit der Vorlage die Schwelle erreicht, (2) um den Mittelpunkt vier einheitliche Felder liegen, diagonal gleich hell und benachbart deutlich verschieden, und das Umfeld (weißes Papier um das Muster) hell ist, (3) die Scanpunkte um das Ziel annähernd eben sind (Abweichung höchstens 2 cm) und (4) bei Fund durch nur einen Weg der Vergleich um 0,07 besser ist als die Mindestschwelle. Verworfene Treffer stehen im Ergebnisfenster unter „Details“.

Rechtsklick auf ein Ziel (im Projektbrowser unter Registrierung > Ziele oder auf die Marke im 360°-Bild): „360°-Ansicht des Standpunkts öffnen“ (das Fenster blickt auf das Ziel), „Standpunkt auswählen“, „Punktnummer eintragen …“, „Ziel löschen“.
Die Punktnummer (ohne Nummer die Ziel-Id) steht an jeder Zielkugel der 3D-Ansicht und an jeder Marke im 360°-Bild. Rechtsklick (ohne Ziehen) auf eine Zielkugel öffnet dasselbe Menü wie im 360°-Bild.

### Zielpunkte im Projektbrowser

Unter Registrierung > Ziele stehen Zielpunkte: alle Ziele mit gleicher Punktnummer bilden einen Zielpunkt, darunter je Standpunkt eine „360°-Ansicht“ (Doppelklick öffnet das 360°-Fenster, auf das Ziel gerichtet). Ziele ohne Nummer stehen einzeln als „Zielpunkt ohne Nummer“. Rechtsklick auf eine 360°-Ansicht: Standpunkt auswählen, Punktnummer eintragen, löschen. Rechtsklick auf den Zielpunkt: alle seine Standpunkte auswählen, Punktnummer für alle ändern, Zielpunkt löschen. Mehrere Zielpunkte oder Ansichten markieren (Strg/Umschalt) und mit Entf oder per Rechtsklick „Alle markierten löschen“ entfernen (mit Rückfrage). Der Haken schaltet die Ziele in der 3D-Ansicht.

### Kamerabild schärfen (mit Intensität)

Rechtsklick auf das 360°-Bild (oder auf den Eintrag „360°-Bild“ eines Scans im Projektbrowser): „Kamerabild schärfen (mit Intensität) …“. Ein drehender Scanner belichtet das Kamerabild während der Bewegung, die Unschärfe ist dann eine Streifen-Unschärfe in einer Richtung. PointForge misst zuerst die Breite starker Kanten im Kamerabild, waagerecht und senkrecht. Ist das Bild nur in einer Richtung deutlich unschärfer (Kanten dort mindestens 1,6-mal so breit), ergibt sich daraus die Länge der Streifen-Unschärfe; die Breite quer dazu ist die eigene Schärfe des Bilds. Aus den Scanpunkten entsteht außerdem ein Intensitätsbild (scharf, unabhängig vom Licht), dessen Kanten als Gegenprobe dienen: Widerspricht es der Richtung, wird nichts geschärft, stimmt es überein, mittelt PointForge beide Längen. Danach wird die Unschärfe mit Richardson-Lucy herausgerechnet (nur die Helligkeit, Farben bleiben) und geprüft, ob die Kanten tatsächlich schmaler geworden sind; sonst wird das Ergebnis verworfen. Findet sich keine deutliche Unschärfe, bleibt alles unverändert. Das Ergebnis wird als JPEG (Qualität 95) im Projekt gespeichert; das Original bleibt erhalten.

Ein reiner Vergleich mit der Intensität reicht nicht: schon wenige Pixel Versatz zwischen Kamera und Intensität (Parallaxe, Drehung) oder Rauschen im Intensitätsbild sähen wie eine Unschärfe der Kamera aus und führten zu Nachlaufkanten.

Im Projektbrowser steht unter „360°-Bild“ eines Scans „Original“ und, wenn vorhanden, „Verbessert (Richtung, Länge)“. Der Haken wählt das angezeigte Bild (genau eines). Doppelklick auf „360°-Bild“ zeigt das gewählte Bild; Rechtsklick auf „Verbessert“ löscht es. Die Ziele werden auf dem Bild gesucht, das gewählt ist, nicht auf dem Original: wer nach dem Schärfen Ziele erkennen lassen will, hat die bessere Vorlage dort.

#### Auswahl und Optionen der Schärfung

Beim Start fragt PointForge die Werte ab. Eine Voreinstellung füllt alle Felder: Automatisch (Streifen-Unschärfe messen), Waagerecht leicht/mittel/stark (6/10/16 px), Senkrecht mittel, Allseitig weich leicht/mittel/stark (Gauß-Sigma 1,5/2,5/3,5 px), Nur Kantenschärfung sanft/kräftig sowie Allseitig mittel mit Kantenschärfung. Alle Felder lassen sich ändern: Verfahren, Länge bzw. Sigma, Durchläufe, Stärke der Entfaltung, zusätzliche Kantenschärfung (Prozent und Radius), Erkennungsschwelle und Gegenprobe mit der Intensität (nur automatisch), Ergebnis prüfen. „Als Standard speichern“ legt die Werte unter Optionen > Kamerabild > Schärfung ab; dort kann man sie auch direkt einstellen.

#### Doppelbild (senkrechter Versatz)

Zeigen Kanten statt eines glatten Verlaufs eine Stufe (Schulter), ist das Kamerabild meist die Überlagerung zweier senkrecht gegeneinander versetzter Aufnahmen (z. B. überblendete Einzelfotos). Das ist keine Bewegungsunschärfe und wird mit „Doppelbild senkrecht“ behandelt: Die Autokorrelation der senkrechten Kanten hat bei dem Versatz eine Spitze. Daraus ergeben sich Versatz (3 bis 80 px), Anteil der zweiten Kopie (bis 45 %) und die Richtung (Kopie oberhalb oder unterhalb); die Richtung und der Anteil werden geprüft, indem das Herausrechnen die Spitze bei Versatz und doppeltem Versatz wirklich zum Verschwinden bringen muss. Herausgerechnet wird rekursiv spaltenweise, nur auf der Helligkeit. „Automatisch“ prüft zuerst auf ein Doppelbild und misst danach erst die Streifen-Unschärfe; „Doppelbild senkrecht (Versatz suchen)“ ist empfindlicher; „… (fester Versatz)“ nimmt Versatz und Anteil aus den Feldern (Anteil 0 = automatisch). Ergebnis prüfen verwirft das Ergebnis, wenn die Spitze nicht mindestens um 30 % kleiner wird.

Die festen Verfahren messen nichts und brauchen keine geladenen Scanpunkte. Allseitig weiche Bilder (Kanten waagerecht und senkrecht gleich breit, etwa durch geringe Auflösung oder Fokus) erkennt die automatische Messung nicht; dafür gibt es „Allseitig weich“ und die Kantenschärfung. Jede Schärfung ersetzt die vorhandene verbesserte Fassung; das Original bleibt.

## Koordinatensysteme (`core::CoordinateSystemManager`, Projektformat 21)

`ApplicationContext::coordinateSystems()`: Standardsystem `KS0000` (Identitaet, immer vorhanden, nicht aenderbar) und eigene Systeme (Ursprung in internen Koordinaten, Drehung `yawDeg` um Z,
`automatic`); `toLocal/toWorld` (lokal = Rz(-yaw) * (intern - Ursprung)), `setActive`, Signale `changed/activeChanged`. Interne Koordinaten bleiben unveraendert; das aktive System gilt
fuer Anzeige (Schnitte: Anlegen, Ausrichten, Fenster, Projektbrowser; Mauskoordinaten im Schnittfenster) und spaeter fuer den Export. Tabelle `coordinate_systems`, Meta `cs_counter`, `cs_active`.
Automatik `core::fitCoordinateSystem` (`CoordinateFit`, Qt-frei, `test_coordfit`): Boden/Decke aus dem Hoehenhistogramm, Wandrichtung aus der Schaerfe der u/v-Histogramme (Grobsuche 0..90 Grad,
Verfeinerung auf 0,01 Grad), Ursprung = linke untere Ecke auf dem Boden; Befehl `register.coordsystem`. `PointCloudView::setCoordinateAxes` zeichnet das Koordinatenkreuz als Ueberlagerung
(Optionen `view/showAxes`, `view/axesLength`, Befehl `view.axes.toggle`); `setVerticalSnapBase` rastet die Drehung senkrechter Ebenen relativ zum aktiven System ein. Befehle `cs.activate`, `register.coordsystem`.
Projektbrowser: Knoten „Koordinatensysteme“ (Doppelklick aktiviert, Rechtsklick bearbeiten/umbenennen/loeschen/automatisch/picken).
Seit Format 21 optional 3D: `pitchDeg`, `rollDeg` (R = Rz(yaw) Ry(pitch) Rx(roll), lokal = R^T (intern - Ursprung); Spalten `pitch`, `roll`). Picken: `PointCloudView::setPointPickMode` (Klick ohne Ziehen -> `pointPicked`,
Esc -> `pickCancelled`), `ViewerModule::startCoordinatePick`, Befehle `cs.pick2d` (Ursprung + X-Punkt, `core::frameFromPoints2D`) und `cs.pick3d` (Ursprung, X-Punkt, Punkt in der XY-Ebene, `frameFromPoints3D`),
mit Parametern x0..z2 auch ohne Ansicht. Schnitte und `setVerticalSnapBase` nutzen bei geneigten Systemen nur die Drehung um Z. `PointCloudView::setViewFrame` (Achsen des aktiven Systems) richtet Ansichtswuerfel (Anzeige und Klick), Hochrichtung der Ansichten und `ViewerModule::setViewAxis` aus; `setHorizon(..., yaw, pitch, roll)` legt die Horizontflaeche per Actor-Matrix in die XY-Ebene des Systems.


## Klassifizierung (Reiter Punkte, Plugin `classification`)

`core::Classifier` (`Classification.h`, Qt- und Eigen-frei, `test_classification`): Klassen nach LAS (0, 2 Boden, 5 Vegetation, 6 Bauten, 64 Ueberirdisch), `classBit` fuer Masken. Drei Durchlaeufe ueber blockweise gelieferte
Punkte: (1) Bodenkarte (Rasterzellen-Minimum, leere Zellen per Abstandstransformation gefuellt, progressiver morphologischer Filter mit Fenstern 1, 2, 4 .. maxBuilding/2 Zellen, Hoehenschwelle
`tan(slope) * dr * cell + tol`, max 3 m; als Objekt markierte Zellen erhalten die geoeffnete Hoehe, Punkt ist Boden bis `tol + halbe Hoehendifferenz der vier Nachbarzellen`); (2) Voxelstatistik der Punkte ueber dem
Boden (offene Adressierung, Kovarianz in Float um die Voxelmitte, `maxVoxels` als Speicherschutz); Form aus Eigenwerten (`eigen3`, Smith): Streuung s3/s1 >= 0,25 (oder >= 60 % gruen bei Streuung >= 0,1 und nicht flaechig) = Vegetation, flaechig (s2-s3)/s1 >= 0,35 mit Normale
fast waagerecht (|nz| < 0,3) = Bauten (Wand), waagerechte Flaechen (|nz| >= 0,85) ab 2,5 m ueber Boden, schraege ab 1 m = Bauten (Dach); Vegetation/Ueberirdisch unter einem Dach (Dachvoxel mind. 1 m darueber in derselben Spalte) = Bauten; Rest Ueberirdisch; Glaettung ueber die 26 Nachbarvoxel; (3) Zuordnung je Punkt. `separate = false` ueberspringt (2).
`classifyOctree` (`ClassificationRun.h`) liest ueber `OctreeFile::openReader` und schreibt die Klassen in Knotenreihenfolge in eine Zusatzdatei `<name>.pfo.pfc` (Kopf `PFCLS001` + Punktzahl, 1 Byte je Punkt),
die `OctreeFile::replaceClasses` atomar uebernimmt. `OctreeFile::readClasses(node)` liest sie (eigener Dateizugriff und Sperre, nicht im Knoten-Cache), `hasClasses`, `discardClasses`; `storeAt` nimmt die Zusatzdatei beim Speichern mit,
der Projekt-Speicherlauf loescht verwaiste `.pfc`. `readAllNodes` fuellt `PointCloudChunk::classId` fuer Speicherkopien (`distributeClasses` teilt die Zusatzdatei auf vorhandene Bloecke auf).
Anzeige: `ColorMode::Class` (Ansicht > Farbmodus), `BuildParams::hiddenClasses` (Punkte ohne Zelle) und `classColors` (Einstellungen `view/classColor*`, `PointCloudView::setClassColors`), Projektbrowser-Knoten „Klassen“ (Farbfeld per Doppelklick, Haken = `view/showClass*`) und Farbfelder vor den Scans (`ScanStationManager::setColor`), `ViewerModule::classesNeeded()` laedt `classId` in beide Szenenpfade (Speicher und LOD) nur bei Bedarf; Einstellungen `view/showClass*`, Befehle
`points.show.*`, `view.color.class`; Signal `DataManager::datasetClassesChanged` (Neuaufbau, Projekt geaendert). Scans nur im Speicher werden vor dem Klassifizieren per `project.convert` zu Octrees.
Gemeinsame Klassifizierung: `classifyOctrees` (`ClassifyInput{reader, target, toWorld}`) fuettert alle gewaehlten Scans in Projektkoordinaten (Datensatz-Transformation, Bloecke als double-Ursprung + float-Offsets) in EINEN `Classifier`; Zwischendecken/Obergeschosse sind so keine Bodenpunkte. Boden unter einem Dach (>= 2 m bis zum Dachvoxel der Spalte) wird Bauten; Glaettung zweimal. `classifyOctree` = Sonderfall mit einem Scan. Test `test_classification` (Gelaende, Haus, Satteldach, Innenraum, Mast).
Grenzen: Z muss oben sein; ohne Transformation (nicht registriert) liegen Scans in ihren Dateikoordinaten; Messen/Schnitte/Export ignorieren die Klassen; eine Datei pro Scan in Bloecken ist nicht auf mehrere Rechner verteilt.

## Ribbon: schmale Fenster

`RibbonBar` legt jeden Reiter in eine `QScrollArea` (waagerechte, 10 px hohe Bildlaufleiste nur bei Bedarf, Mausrad scrollt waagerecht), damit die Summe aller Schaltflaechen keine Mindestbreite des Hauptfensters mehr erzwingt. Hoehe der Leiste 114 px. Rechts neben den Reitern sitzt ein Pfeil „»  ▾“ (`RibbonBar::fillMoreMenu`): sein Menue listet die Befehle des aktuellen Reiters, die bei der Fensterbreite abgeschnitten sind (nach Gruppen, mit Haken/Aktiv-Zustand).

## Punkte auswählen, löschen, Klasse zuweisen (Reiter Punkte, Plugin `classification`)

Auswahl = Gebiet statt Punktliste: `core::PointSelection` (`ApplicationContext::pointSelection()`) hält konvexe Volumen aus Ebenen `a*x+b*y+c*z+d >= 0` in Projektkoordinaten (`core::SelVolume`, `PointEdit.h`, Qt-frei). Fenster: `PointCloudView` Auswahlmodus 3 zieht ein Rechteck auf und liefert aus `viewProj` vier Seitenebenen plus `w > 0` (`pointWindowSelected`, gilt für Zentral- und Parallelprojektion; Ebenenformel gegen Projektion geprueft); Quader: `volumeFromBox(ClipRegion)` (sechs Ebenen, Drehung um Z) aus dem Begrenzungsquader bzw. aktiven Ausschnitte. Der Viewer rechnet Szene <-> Welt (`m_ref`), `BuildParams::selection` faerbt Punkte darin orange (`updateSelectionVolumes`).
Markierungen im Klassenbyte der Zusatzdatei `.pfc`: Bit 7 (`kTrashFlag`) = Papierkorb, die Klasse bleibt in den unteren 7 Bit; `0xFF` (`kPurgedByte`) = endgueltig geloescht (Klasse 127 wird nie vergeben). `classBit` liefert 6 (`kTrashBit`) fuer beide; `PointCloudView::prepare` blendet Bit 6 immer aus, `ViewerModule::classesNeeded()` ist wahr, sobald ein Scan Papierkorb-Punkte hat. `OctreeFile::classByteCounts` zaehlt sie (einmal pro Datei, gemerkt), `releaseClasses` gibt den Zugriff eines zweiten Lesers frei (Windows kann sonst die Zusatzdatei nicht ersetzen).
`core::editOctrees` (`PointEdit.cpp`, Test `test_pointedit`): `EditOp` Trash, Restore, Purge, SetClass, ClearClasses ueber `ClassifyInput` (Leser, Ziel, Transformation); Knoten, deren Wuerfel (8 Ecken, in Welt) ausserhalb jedes Volumens liegt, werden nicht gelesen; neue Zusatzdatei als `.tmp`, erst nach Erfolg uebernommen. `classifyOctrees` laesst als geloescht markierte Punkte aus und bewahrt ihre Markierung. Befehle (`PointEditCommands.cpp`): `points.delete`, `points.setclass`, `points.trash.restore`, `points.trash.empty`; Viewer: `points.select.window/box/clear`. Projektbrowser: Knoten „Papierkorb“ (`kKindTrashRoot/kKindTrash`). `core::mergeMissingPoints` (`PointEdit.cpp`, im Test `test_pointedit`): vorhandener Octree (mit Klassen) plus Originalpunkte, die per Positionsschluessel (0,1 mm, sortierter Hash-Vektor, Duplikate einzeln gezaehlt) fehlen, neu gebaut; Befehl `points.reload.missing` (Plugin `import`, `reloadOriginals(..., missingOnly)`). `points.reload` (Plugin `import`): `DataManager::replacePoints` ersetzt Punkte/Octree eines Datensatzes aus der Quelldatei (Zuordnung Original-ID, Name, Reihenfolge; Transformation bleibt).
`core::compactOctree` (Papierkorb leeren): liest alle Knoten, behaelt Punkte ohne Papierkorb-Bit samt Klassen und baut mit `buildOctree` neu (`buildOctree` schreibt die Klassen-Zusatzdatei mit, wenn die Chunks `classId` tragen); `DataManager::replacePoints` tauscht den Octree aus (Speicherbedarf wie beim Import). Loeschvorgaenge: `core::TrashLog` (`ApplicationContext::trashLog()`) legt je `points.delete` einen Vorgang `delN` an (je Scan Punktzahl und Auswahlvolumen in Dateikoordinaten via `volumeToLocal`, bleibt bei verschobenem Scan gueltig); gespeichert als JSON im Meta-Schluessel `trash_log` (kein Formatwechsel). `points.trash.restore` mit `deletion=delN[, scan=D0001]` stellt per `EditParams.volumesAreLocal` + `exclude` (Volumina frueherer Vorgaenge) nur diesen Vorgang wieder her; Browser: `kKindTrashDeletion/kKindTrashDelScan`, Knoten „Ohne Zuordnung“ fuer nicht protokollierte Punkte. Kein endgueltiges Loeschen je Vorgang (`compactOctree` entfernt alle Papierkorb-Punkte eines Scans). Grenzen: Schnitte, Messen, ICP und Export ignorieren den Papierkorb; kein Rueckgaengig (der Papierkorb ist die Rueckgaengig-Funktion); Auswahl wirkt in der ganzen Tiefe.

## CAD-Linien aus Schnitten (Projektformat 22)

`core::CadManager` (`ApplicationContext::cad()`): `CadLine` (id `L0001`, Name „LINIE n“, Layer, Schnitt-ID, geschlossen, automatisch, 3D-Punkte in Projektkoordinaten); Speicherung in Tabelle `cad_lines` (Punkte als BLOB), Meta `cad_counter`, `ProjectModule` schreibt/liest, `new project` leert. `core::traceLine` (`LineTrace.cpp`, Test `test_linetrace`, Qt-frei): Gitter, Start am Klick (24 Richtungen, beste und weiteste Gegenrichtung), Spurverfolgung in Schritten von 2 x Halbbreite mit Richtungsfaecher (+-90 Grad in 15-Grad-Schritten, Schwelle aus mittlerer Dichte), Querverfeinerung auf den Schwerpunkt, Luecken bis `gap`, Schleifenschluss, Ende bis zum letzten Punkt verlaengert, Douglas-Peucker, Ecken aus Geradenanpassung der Teilstuecke (ohne Eckbereich) neu geschnitten, kurze Zwischenstuecke zu einer Ecke vereinigt, Kollineare Punkte entfernt. Viewer: `SectionCad` (`plugins/viewer/src/SectionCad.cpp`) ist das gemeinsame Werkzeug (Knopfleiste, Zeichnen, automatisch, Darstellung); jedes Schnittfenster liefert die Abbildung Bildschirm/Ebene/Projektkoordinaten und `collectPlane` (Punkte der Scheibe im Ausschnitt, nur sichtbare Scans). Bearbeiten (`SectionCad::Edit`): Trefferpruefung in Bildschirmpixeln (`hitTest`: Stuetzpunkt 8 px vor Strecke 6 px), Ziehen mit Vorschau und `CadManager::setPoints` beim Loslassen, Einfuegen per Doppelklick/Menue, Entf loescht Stuetzpunkt (mind. 2) bzw. Linie. Projektbrowser: `addCadRoot()` haengt Layer > Linien (`kKindCadLayer/Line`) an den vorhandenen Knoten `CAD (Objekte)` (`ProjectTree` Kategorie Cad, Id `root.cad`); es gibt keinen zweiten CAD-Knoten.


## Ribbon mit Symbolen (Versuch)

`RibbonBar` kennt Symbole als Qt-Ressource (`libs/pc_gui/resources/pc_gui.qrc`, Praefix `:/pc/icons/`, 64-px-PNG mit Transparenz, aus der Symboltafel des Benutzers zugeschnitten). Option `ui/ribbonIcons` (Standard an, Optionen > Darstellung > Ribbon). Fuer den Reiter `view` legt die Tabelle `kViewLayout` (RibbonBar.cpp) Gruppe, Reihenfolge, gross/klein, Symbol je Schaltzustand (`checkedIcon`/`uncheckedIcon`) und Kurztext fest; `kColorLayout` fasst alle `view.color.*` zu einem Aufklappknopf (`QToolButton` mit `QMenu`, zeigt Symbol und Namen des gewaehlten Modus, `updateStates()`). Kleine Knoepfe stehen zu dritt untereinander. Nicht in der Tabelle stehende Befehle des Reiters behalten ihre Gruppe und stehen hinten (Reihenfolge + 1000). Neu: Befehl `view.stations.toggle` (Einstellung `view/stationSpheres`). Die Symbole der Farbmodi, Standpunkte, Horizontalflaechen, Punkte ohne Normale, Koordinatenkreuz/-gitter, Standardansichten, Perspektive, Rotation und Regenerieren sind enthalten; fuer andere Reiter gibt es noch keine.

Begrenzungsquader (freier Quader ohne gespeicherte Ansicht): `ViewManager::beginFreeBox` merkt die bisher aktiven Ansichten und zeigt den Quader mit den Ausmassen der gerade angezeigten Ansicht (Gesamt: ganze Szene, mehrere Ausschnitte: Quader um alle, vom `view.clip.edit` berechnet; frueher: zuletzt benutzte Groesse) (`lastFreeBox`, nur im Arbeitsspeicher; `clear`/`restore` vergessen sie); `endFreeBox` (zweiter Aufruf von `view.clip.edit`) blendet ihn aus und stellt die vorherige Ansicht wieder her. `activate`/`setActive`/`showAll` beenden die Sitzung ohne Wiederherstellung. Test `test_viewmanager` (QtTest, nicht gebaut).

### Schnitt-Farben, Normalenfarben und Blickrichtung (Optionen)

`view/sectionColorH/V` (feste Farbe waagerechte/senkrechte Schnitte, `ViewerModule::sectionColor`), `view/sectionNormalH/V` (Bool, je Schnittart): Die Ebene bekommt die Farbe der Normalen (`view/normalColor0..5`, Reihenfolge +X, -X, +Y, -Y, +Z, -Z, Mischung nach dem Quadrat des Richtungsanteils), die in die Blickrichtung des Schnitts zeigt: waagerecht -Z (von oben), senkrecht n = (-sin a, cos a); `Section::flipped` kehrt sie um (`SectionManager::setFlipped`, Befehl `section.flip id=…`, Browser-Menue, Haken "von hinten" im senkrechten Schnittfenster ist daran gekoppelt). Gespeichert im Projekt-Meta-Schluessel `section_flipped` (Id-Liste, kein Formatwechsel). Ansichtsboxen: `view/viewBoxColor`, `view/viewBoxActiveColor`, `view/viewBoxSelectedColor`, `view/viewBoxLineWidth` (Fenster "3D Auswahl" und Rastervorschau, `ClipOverviewWindow::redrawBoxes`, `ViewerModule::setGridPreview`).

Blickrichtungs-Pfeile: `PointCloudView::SectionPlane/VerticalPlane::viewDir` + `arrowLen` (Anteil der kuerzeren Seite), `fillCornerArrows` (Spitze auf der Ecke, Schaft gegen die Blickrichtung); Optionen `view/sectionArrows` (Bool) und `view/sectionArrowLength` (%). `ViewerModule::updateSectionPlanes` setzt die Richtung (waagerecht -Z bzw. +Z bei `flipped`, senkrecht n = (-sin a, cos a)).

Schnittfenster: ein Fenster je Schnittart (`m_sectionDocks["kind0"/"kind1"]`, Dock `section_kind<N>`), `showSection` ruft bei vorhandenem Fenster `SectionWindow::setSection` / `VerticalSectionWindow::setSection`. Quelle "aus Ansicht" = `PointCloudView::visibleChunk()` (ohne `m_hiddenMask`-Punkte: Horizontalflaechen, ohne Normale, Klassen, Papierkorb); `visibilityFilterChanged` -> `ViewerModule::refreshSectionWindows` (300 ms). Volle Aufloesung (aus allen Scans) ignoriert Horizontal-/Normalenfilter.
