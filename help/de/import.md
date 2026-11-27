# Punktwolken importieren

Datei > Punktwolke importieren (Strg+I). Es gibt einen Befehl für alle Formate; mehrere Dateien auf einmal sind möglich. Jede Datei (bei E57 jeder 3D-Scan der Datei) wird ein eigener **Scannerstandpunkt** mit eigener Kennung (S0001, S0002, …) und eigener Farbe.

## Formate

| Format | Endungen | Hinweis |
| --- | --- | --- |
| E57 | `.e57` | Pose, Farbe, Intensität, Kugelkoordinaten; 360°-Bilder werden dem Scan zugeordnet |
| PLY | `.ply` | ascii und binär; x y z, red green blue, intensity; Flächen werden ignoriert |
| ASCII | `.xyz .txt .asc .pts .csv .xyzrgb` | Trennzeichen, Kopfzeilen, Dezimalkomma und Kommentare werden erkannt |
| PTX | `.ptx` | Leica/FARO-Austauschformat: mehrere Scans in einer Datei, jeder mit Scannerposition und Lage; Intensität und RGB; ungültige Punkte (0 0 0) werden übersprungen |
| LAS | `.las` | Versionen 1.0 bis 1.4, Punktformate 0 bis 10; Intensität und RGB; keine komprimierten `.laz` (Meldung mit Hinweis) |

## Leica (BLK) und FARO

Die eigenen Formate der Hersteller, **Leica `.blk`** (BLK360, BLK ARC, BLK2GO …) und **FARO `.fls`/`.fws`/`.fpr`**, lassen sich ohne SDK der Hersteller nicht lesen. Das FARO-SDK wird nicht mehr weiterentwickelt und Leica gibt für `.blk` keines frei. Beide Hersteller-Programme exportieren aber offene Formate, die PointForge liest:

- **Leica:** In Cyclone REGISTER 360 (PLUS) das Projekt oder die Setups als **E57** oder **PTX** exportieren (auch LAS).
- **FARO:** In SCENE die Scans als **E57** oder **PTX** exportieren.

Bei **E57** und **PTX** bleiben Standpunkte und Lage der einzelnen Scans erhalten: jeder Scan wird ein eigener Standpunkt. Bei **LAS** (eine Datei, meist schon zusammengefügt) entsteht ein einziger Standpunkt. Bei PTX gilt als Standpunkt die Scannerposition aus dem Kopf des Scans.

## ASCII-Dateien

Ohne Kopfzeile gilt: 3 Spalten = X Y Z, 4 oder 5 = X Y Z und Intensität, 6 = X Y Z und RGB (nur wenn Spalte 4 bis 6 ganze Zahlen von 0 bis 255 sind), 7 und mehr = X Y Z, Intensität, R G B. Mit Kopfzeile (`X Y Z R G B Intensity`) gelten die Namen. Die erkannte Belegung steht nach dem Import in der Statuszeile.

## Große Scans

Scans ab einer Schwelle (Optionen > Import, Standard 5 Millionen Punkte) werden in einen **Octree** auf der Festplatte umgewandelt. Die Ansicht lädt dann nur, was sichtbar und noch nicht dicht genug ist. Beim Speichern wandern die Octree-Dateien in den Ordner `<name>.pcplod`.

## Koordinaten

Große Koordinaten (Landeskoordinaten) bleiben auf Millimeter genau, weil jede Datei einen eigenen Ursprung bekommt. Die Pose eines E57-Scans wird als Transformation gespeichert; die Originalpunkte bleiben unverändert.

## Grenzen

Bilder aus E57-Dateien: unterstützt sind Kugelprojektion und zusammengesetzte Würfelbilder; Lochkamera- und zylindrische Bilder werden nicht unterstützt.
