# Fehlersuche

## Ziele werden nicht erkannt

- Prüfe die **Vorlage**: Papierformat und Maße müssen stimmen (siehe [Zielvorlagen](topic:zielmarken-vorlagen)). Unplausible Vorlagen sind im Startfenster markiert.
- Wähle im Startfenster **empfindlicher** oder beide Wege (Scanpunkte und Kamera).
- Mit „Details“ im Ergebnisfenster siehst du, bei welcher Stufe Kandidaten ausgeschieden sind.
- Kleine, weit entfernte oder stark schräg gesehene Marken sind schwer zu finden; setze sie dann von Hand (Rechtsklick im 360°-Fenster > „Passpunkt setzen“).

## Zu viele Ziele (Fehltreffer)

Fehltreffer, zum Beispiel an Fensterkreuzen, löschst du mit Rechtsklick > „Ziel löschen“ oder Entf im Projektbrowser. Treffer, die nur ein Weg gefunden hat, sind weniger sicher als bestätigte.

## Das Kamerabild ist unscharf oder doppelt

Das steckt meist schon in den Scandaten, siehe [Kamerabild schärfen](topic:kamerabild-schaerfen). Die Zielerkennung über die Scanpunkte (Intensität) ist davon unabhängig.

## Die Ansicht ist leer oder ruckelt

- Die Zahl der gezeichneten Punkte ist begrenzt (Optionen > Darstellung > Punktwolke und Leistung). Ein kleineres Punktbudget macht die Ansicht flüssiger.
- Große Szenen werden im Hintergrund aufgebaut; warte auf „Ansicht wird aufgebaut … 100 %“.
- Ist ein Ausschnitt aktiv, zeigt die Ansicht nur dessen Bereich; „Gesamt“ im Projektbrowser zeigt alles.

## Das Projekt lässt sich nicht öffnen

Alle Dateien des Projekts müssen zusammen liegen (`.pcp`, `.pcpdata`, Ordner `.pcplod`), siehe [Projekte](topic:projekte).

## Rückmeldung

Teile bei Problemen die Meldung aus dem Protokoll der [Befehlszeile](topic:befehlszeile) und die Schritte davor mit.

## Das Programm reagiert bei großen Projekten träge (Leistungsprotokoll)

Um zu sehen, wo die Zeit bleibt, gibt es ein Leistungsprotokoll:

1. **Optionen > Entwicklung > Leistungsprotokoll schreiben** einschalten. „Nur Schritte länger als“ (Standard 20 ms) blendet Kurzes aus.
2. Die gewohnte Arbeit ausführen, zum Beispiel einen Schnitt anlegen, ziehen oder den Ausschnitt wechseln.
3. Die Datei `perf.log` im Benutzerdaten-Ordner von PointForge (`%APPDATA%\PointForge\PointForge` unter Windows; der Pfad steht beim Start in der Befehlszeile) weitergeben.

Jede Aktion beginnt mit einer Kopfzeile (`---- Aktion A7: …`) mit dem Arbeitsspeicher des Programms. Die folgenden Zeilen zeigen die Schritte der Aktion: Zeit seit Aktionsbeginn, ob der Schritt in der Oberfläche (GUI) oder im Hintergrund lief, Dauer, Einzelheiten (Punkt- und Knotenzahlen) und den Arbeitsspeicher. Zeilen mit `!!!` bedeuten, dass die Oberfläche so lange nicht reagiert hat. Schritte im Namen „(GUI)“ blockieren die Bedienung; Hintergrundschritte nicht.

Zeilen „Browser-Neuaufbau angefordert“ nennen das Fenster und das auslösende Signal.

Im Normalbetrieb bitte wieder ausschalten.
