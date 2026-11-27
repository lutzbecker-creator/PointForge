# Projekte speichern und öffnen

Befehle im Menü „Datei“ und im Ribbon Start > Projekt: **Neues Projekt** (Strg+N), **Projekt öffnen** (Strg+O), **Projekt speichern** (Strg+S), **Speichern unter** (Strg+Umschalt+S) und **PointForge-Projekt importieren …**.

## Dateien eines Projekts

Ein Projekt besteht aus mehreren Teilen, die **immer zusammen bleiben** müssen:

- `<name>.pcp`: Metadaten, Standpunkte, Registrierung, Zielmarken, Vorlagen, Bilder (SQLite).
- `<name>.pcpdata`: die Punktdaten.
- `<name>.pcplod`: Ordner mit den Octree-Dateien großer Scans.

Zum Verschieben oder Kopieren alles mitnehmen. Eine Datendatei aus einem anderen Speicherstand wird erkannt und abgelehnt.

## PointForge-Projekt importieren

Datei > **PointForge-Projekt importieren …** (Befehl `project.import`) übernimmt Scans aus einer anderen `.pcp`-Datei in das **offene** Projekt, zum Beispiel wenn zwei Teilprojekte zusammen registriert werden sollen. Das Projekt, in das importiert wird, bleibt sonst unverändert.

1. Projektdatei wählen. Der Octree-Ordner (`<name>.pcplod`) muss neben der Datei liegen, sonst fehlen die Punkte großer Scans (Meldung).
2. Im Fenster die gewünschten Scans anhaken (Standard: alle).
3. Optional mitnehmen: **Zielpunkte** der Scans (samt Nummern, mit Vorlagen) und **Sollkoordinaten** (nur Nummern, die es im offenen Projekt noch nicht gibt; vorhandene bleiben unverändert).

Übernommen werden je Scan: Punkte, Name, Standpunkt mit Position, 360°-Bild (auch das verbesserte) und der Zwischenspeicher der Intensitätsbilder, die **aktuelle Lage** und der Schalter „Horizontale beibehalten“. Die Lage aus dem anderen Projekt (mit dessen Registrierung) gilt im offenen Projekt als **Importlage**; „Auf Importlage“ geht also dorthin zurück, nicht zur Lage vor der dortigen Registrierung. Registriergruppen, Festhaltungen, Schnitte, Ansichten, Berichte und die Ordner des Projektbaums werden nicht übernommen. Die Scans erscheinen im offenen Projekt als neue Datensätze und Standpunkte mit neuen Nummern.

Skript oder Befehlszeile: `project.import file=D:\Daten\Halle-2.pcp` (Parameter `targets=nein`, `control=nein`; ohne Auswahlfenster werden alle Scans übernommen).

## Gut zu wissen

- Beim Öffnen wird nichts neu gelesen oder umgerechnet; der Import nach einem Neustart entfällt.
- Der Titel zeigt `*` bei ungespeicherten Änderungen. Beim Schließen sowie bei Neu und Öffnen wird nachgefragt.
- Gespeichert wird zuerst in temporäre Dateien und erst danach ersetzt. Bei einem Fehler bleibt das alte Projekt unverändert.
- Der Verlauf für Rückgängig wird nicht gespeichert.
- Ältere Projekte lassen sich weiter öffnen.

## Zuletzt benutzte Projekte

Unten im Menü **Datei** stehen die **fünf zuletzt benutzten Projekte** (neueste oben). Ein Klick öffnet das Projekt (mit der Rückfrage zu ungespeicherten Änderungen). Gemerkt wird, was zuletzt geöffnet oder gespeichert wurde; Einträge, deren Datei es nicht mehr gibt, sind grau bzw. verschwinden nach einem Öffnungsversuch. In der Befehlszeile: `openrecent file="…"`.
