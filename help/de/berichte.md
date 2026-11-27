# Berichte

Beim **Anwenden** einer Registrierung (Best-Fit) legt PointForge einen **PDF-Bericht** im Projekt ab. Er steht im Projektbrowser unter **Registrierung > Berichte** und wird mit dem Projekt gespeichert. Eine Vorschau erzeugt keinen Bericht.

## Bedienung

- **Doppelklick** öffnet den Bericht im Standardprogramm für PDF-Dateien.
- **Rechtsklick:** Bericht öffnen, **Speichern unter …** (als PDF-Datei), **Umbenennen …**, **Bericht löschen**.
- Der Name lautet „Registrierung“ mit Datum und Uhrzeit, bei Verwendung von Sollkoordinaten mit dem Zusatz „(Sollkoordinaten)“.
- Ein Bericht bleibt auch dann im Projekt, wenn du die Registrierung mit Strg+Z zurücknimmst; er beschreibt, was damals angewendet wurde. Bei Bedarf löschen.

## Inhalt

- **Projekt und Verfahren:** Projektname, Koordinatensystem, Datum, gewählte Verfahren (Zielpunkte, Sollkoordinaten, Punktwolken/ICP) und ihre Einstellungen (Ausreißer-Grenze, ICP-Parameter).
- **Ergebnis der Zielpunkt-Ausgleichung:** Zahl der Scans, Zielpunkte und Beobachtungen, Restfehler untereinander, bei Sollkoordinaten RMS (3D, X, Y, Lage, Höhe), größter Restfehler, Standardabweichung gesamt und je Richtung (σX, σY, σZ) und mittlerer Restfehler der Transformationspunkte und der Passpunkte (Kontrolle).
- **Zielpunkte und Passpunkte:** je Punkt Scans, Art, Sollkoordinaten, Lage nachher, Restfehler dX, dY, dZ und 3D in mm sowie Hinweise (nicht verwendet, Ausreißer, kein Ziel gefunden).
- **Scans:** Lage der Standpunkte vorher und nachher, Verschiebung und Drehung, Status (festgehalten, bewegt, unverändert).
- **Zielpunkte je Scan:** benutzte Zielpunkte, davon Sollpunkte, Restfehler.
- **Punktwolken (ICP):** Überlappung, Restabstand, Verschiebung und Drehung je Scan.
- **Hinweise:** Ausgeschlossene Ausreißer, nicht veränderte Scans (Neigung gesperrt), doppelte Nummern.

Winkel stehen in der unter Optionen eingestellten Einheit (gon oder Grad), Koordinaten in Metern, Restfehler in Millimetern. Das PDF ist DIN A4 quer.

Siehe auch: [Best-Fit](topic:best-fit), [Sollkoordinaten](topic:sollkoordinaten).
