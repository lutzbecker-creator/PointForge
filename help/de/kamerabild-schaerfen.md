# Kamerabild schärfen

Rechtsklick auf das 360°-Bild (oder auf „360°-Bild“ eines Scans im Projektbrowser) > „Kamerabild schärfen (mit Intensität) …“. Das Ergebnis erscheint als **Verbessert** unter dem 360°-Bild des Scans neben dem **Original**, das erhalten bleibt. Ein Haken wählt, welches Bild angezeigt wird (genau eines). Eine frühere verbesserte Fassung wird ersetzt. Rechtsklick auf „Verbessert“ löscht es.

Die Zielerkennung läuft auf dem Bild, das gewählt ist.

## Voreinstellungen im Startfenster

Eine Voreinstellung füllt alle Felder; alle lassen sich ändern. „Diese Werte als Standard speichern“ legt sie unter Optionen > Kamerabild > Schärfung ab.

- **Automatisch:** prüft zuerst auf ein senkrechtes Doppelbild, misst dann die Kantenbreite waagerecht und senkrecht. Ist das Bild nur in einer Richtung deutlich unschärfer (Kanten dort mindestens 1,6-mal so breit), wird diese Streifen-Unschärfe herausgerechnet.
- **Waagerecht / Senkrecht (6, 10, 16 px):** feste Streifenlänge, ohne Messung.
- **Allseitig weich (Sigma 1,5 / 2,5 / 3,5 px):** gleichmäßige Weichheit herausrechnen.
- **Nur Kantenschärfung (sanft, kräftig):** einfache Schärfung ohne Entfaltung.
- **Doppelbild senkrecht:** siehe unten.

## Felder

Verfahren, Länge bzw. Sigma bzw. Versatz, Anteil des Zweitbilds, Durchläufe, Stärke der Entfaltung, zusätzliche Kantenschärfung (Prozent, Radius), Erkennungsschwelle und Gegenprobe mit der Intensität (nur automatisch), „Ergebnis prüfen“.

## Doppelbild

Zeigen Kanten statt eines glatten Verlaufs eine **Stufe**, liegt eine zweite, versetzte Kopie im Bild (zum Beispiel überblendete Einzelfotos). „Doppelbild senkrecht (Versatz suchen)“ bestimmt Versatz, Anteil und Richtung selbst; „(fester Versatz)“ nimmt sie aus den Feldern (Anteil 0 = automatisch). „Ergebnis prüfen“ verwirft das Ergebnis, wenn die Doppelkanten nicht um mindestens 30 % schwächer werden.

## Grenzen

- Steckt die Unschärfe schon in den Daten (auch ein anderes Programm zeigt sie), lässt sich nur wenig gewinnen. Fehlende Auflösung lässt sich nicht herausrechnen.
- Zu starke Werte erzeugen Doppelkanten; immer Original und Verbessert vergleichen.
- Der allseitige Modus dauert bei großen Bildern etwa eine halbe Minute.
- Die Schärfung braucht keine geladenen Scanpunkte, außer bei „Automatisch“ mit Gegenprobe.
