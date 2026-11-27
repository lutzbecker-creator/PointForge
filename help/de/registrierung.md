# Registrierung

Registrieren heißt, die Scans (Standpunkte) in ein gemeinsames Koordinatensystem zu bringen. Die Befehle stehen im Ribbon-Reiter **Registrieren**. Die Originalpunkte bleiben immer unverändert; gespeichert wird nur die Lage.

## Registrierung je Scan

Im [Projektbrowser](topic:projektbrowser) steht unter jedem Scan ein Eintrag „Registrierung (…)“ mit den Standpunktkoordinaten, der Gruppe und den Transformationsparametern. Doppelklick oder Kontextmenü öffnet das **Transformationsfenster**:

- **Art:** *Starr, 6 Parameter* oder *4 Parameter (Lage und Höhe)*.
- Parameter eintragen, Vorschau der neuen Standpunktkoordinaten, **Anwenden** oder **Zurücksetzen**.
- Winkeleinheit (Gon oder Grad) unter Optionen > Registrierung.
- **Horizontale beibehalten (keine Neigung):** Standard an. Dann sind ω und φ gesperrt, und die grauen Ringe des Gizmos ändern nichts. Mit „Neigung zulassen“ wird der Schalter für diesen Scan abgeschaltet.
- **Scan mit ausgefallenem Kompensator:** Rechtsklick auf den Scan (oder mehrere markierte Scans) im Projektbrowser und **Neigung zulassen (Kompensator ausgefallen)**; dasselbe als Befehl `register.tilt` (Gegenstück `register.level`, Parameter `scans`). Danach darf sich der Scan bei Gizmo, Transformationsfenster, Best-Fit und ICP auch um X und Y drehen (Best-Fit braucht für ihn mindestens 3 gemeinsame Zielpunkte, nicht auf einer Geraden). Alle anderen Scans bleiben horizontal. Der Schalter wird im Projekt gespeichert und lässt sich mit Strg+Z zurücknehmen.

Die Parameter sind eine Korrektur auf der Lage beim Import. Wirksame Lage = Gruppe · Korrektur · Importlage.

## Referenzscans festhalten

Rechtsklick auf einen Scan > **Festhalten (Referenz)**. Festgehaltene Scans bleiben bei Gizmo, Transformationsfenster und Befehlen an ihrem Platz. So registrierst du Teilbereiche einzeln, hältst sie fest und hängst weitere Scans an. Auch ganze Gruppen lassen sich festhalten.

## Weitere Themen

- [Gizmo und Registriergruppen](topic:gizmo-gruppen)
- [Best-Fit-Registrierung](topic:best-fit): Scans über Zielpunkte oder Punktwolken aufeinander ausrichten
- [Zielmarken](topic:zielmarken): Vorlagen, automatische Erkennung, Passpunkte, Zielpunkte

## Grenzen

Der [Best-Fit](topic:best-fit) ist eingebaut: über Zielpunkte und/oder direkt über die Punktwolken (ICP), jeweils mit und ohne festgehaltene Scans.
