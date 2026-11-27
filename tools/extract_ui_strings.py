#!/usr/bin/env python3
"""Sammelt die deutschen Oberflaechentexte (Befehle, Menues, Ribbon, Einstellungen) aus dem Quelltext.

Aufruf:  python tools/extract_ui_strings.py            -> schreibt/aktualisiert translations/pointforge_en.ts
         python tools/extract_ui_strings.py --list      -> nur die Texte ausgeben

Bereits uebersetzte Texte der .ts-Datei bleiben erhalten; neue erscheinen als "unfinished" ohne Uebersetzung.
"""
import re, sys, os, html
import xml.etree.ElementTree as ET

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIT = r'"(?:[^"\\]|\\.)*"'
STR = rf'(?:QStringLiteral\(\s*(?:{LIT}\s*)+\)|QString::fromUtf8\(\s*(?:{LIT}\s*)+\))'
FIELD = re.compile(rf'\.(title|tooltip|ribbonGroup|category|menuPath|description)\s*=\s*({STR})')
CHOICES = re.compile(r'\.choices\s*=\s*\{(.*?)\};', re.S)
CATEGORY = re.compile(rf'addCategory\(\s*({STR})\s*(?:,\s*({STR}))?')
ONE = re.compile(rf'QStringLiteral\(\s*((?:{LIT}\s*)+)\)')
LITS = re.compile(LIT)

# Aufrufe/Tabellen der Form add("befehl.id", "Titel", "Tooltip", "Gruppe", ...) bzw. {"einstellung/key", "Titel", "Hinweis", ...}:
# die folgenden Textargumente sind Oberflaechentexte (bis zum ersten Argument, das kein Text ist).
CALLTAB = re.compile(rf'(?:\badd\w*\s*\(|\{{)\s*"[a-z][\w]*[./][\w./]*"\s*,((?:\s*(?:{LIT}\s*)+,?)+)')
LIT_GROUP = re.compile(rf'((?:{LIT}\s*)+)')

TOPS = {'Datei', 'Bearbeiten', 'Ansicht', 'Werkzeuge', 'Hilfe', 'Registrieren', 'Analyse'}

def looks_like_ui(s):
    if len(s) < 2 or not any(c.isalpha() for c in s):
        return False
    if re.fullmatch(r'[A-Za-z0-9+_.]+', s) and ('+' in s or '.' in s or s.islower()):
        return False                      # Tastenkuerzel, IDs, Kleinschreibung ohne Leerzeichen
    return True

def unquote(chunk):
    out = ''
    for m in LITS.finditer(chunk):
        s = m.group(0)[1:-1]
        s = re.sub(r'\\(.)', lambda k: {'n': '\n', 't': '\t', '"': '"', '\\': '\\', "'": "'"}.get(k.group(1), k.group(1)), s)
        out += s
    return out

def strings_in(expr):
    m = ONE.search(expr)
    return unquote(m.group(1)) if m else None

def collect():
    found = {}
    for base, _, files in os.walk(ROOT):
        if '/tests' in base.replace('\\', '/') or 'pf_test_dir' in base or '/tools' in base.replace('\\', '/'):
            continue
        for f in files:
            if not f.endswith(('.cpp', '.h')):
                continue
            path = os.path.join(base, f)
            text = open(path, encoding='utf-8').read()
            rel = os.path.relpath(path, ROOT).replace('\\', '/')
            def add(s, line):
                if s and any(c.isalpha() for c in s):
                    found.setdefault(s, (rel, line))
            for m in FIELD.finditer(text):
                kind, expr = m.group(1), m.group(2)
                if kind == 'description':
                    continue            # Parameterbeschreibungen der Befehlszeile: spaeter
                s = strings_in(expr)
                line = text.count('\n', 0, m.start()) + 1
                if s is None:
                    continue
                if kind in ('menuPath', 'category'):
                    for part in s.split('/'):
                        add(part.strip(), line)
                else:
                    add(s, line)
            for m in CALLTAB.finditer(text):
                line = text.count('\n', 0, m.start()) + 1
                for g in LIT_GROUP.finditer(m.group(1)):
                    t = unquote(g.group(1))
                    if '/' in t and t.split('/')[0] in TOPS:
                        for part in t.split('/'):          # Menuepfad "Datei/Neues Projekt"
                            if looks_like_ui(part):
                                add(part, line)
                    elif looks_like_ui(t):
                        add(t, line)
            for m in CHOICES.finditer(text):
                line = text.count('\n', 0, m.start()) + 1
                for e in ONE.finditer(m.group(1)):
                    add(unquote(e.group(1)), line)
            for m in CATEGORY.finditer(text):
                line = text.count('\n', 0, m.start()) + 1
                path_ = strings_in(m.group(1))
                for part in (path_ or '').split('/'):
                    add(part.strip(), line)                  # Kategoriepfad: je Segment
                if m.group(2):
                    add(strings_in(m.group(2)), line)        # Hinweistext
    # feste Texte der Oberflaeche
    for s in FIXED:
        found.setdefault(s, ('(fest)', 0))
    return found

# Texte, die im Quelltext nicht als Zuweisung an ein Befehls-/Einstellungsfeld stehen (Fensterleisten, Dialoge, ...)
FIXED = (
    'Start', 'Ansicht', 'Datei', 'Bearbeiten', 'Werkzeuge', 'Hilfe', 'Registrieren', 'Analyse', 'Projektbrowser', 'Beenden',
    'Auswahl', 'Scan picken', 'Scans per Fenster', 'Standpunkt (Bubble)', 'Gesamter Scan', 'Teilscan', 'Auswahl aufheben',
    'Scans durch Anklicken auswählen (Umschalt: hinzufügen, Strg: umschalten)',
    'Mit gedrückter Taste ein Fenster aufziehen; Auswahl je nach Feld rechts: Standpunkt, gesamter Scan oder Teilscan (Umschalt: hinzufügen, Strg: umschalten)',
    'Was gewählt wird:\nStandpunkt: über die Kugel (Bubble) des Standpunkts\nGesamter Scan: beim Fenster muss der ganze Scan im Fenster liegen\nTeilscan: beim Fenster genügt ein Teil des Scans\nBeim Picken unterscheidet die Auswahl nur zwischen Kugel und Scan-Punkt.',
    'Alle gewählten Scans abwählen', '  Keine Scans gewählt', '  %1 Scan gewählt', '  %1 Scans gewählt',
    'Optionen', 'Einstellung suchen …', 'Hier gibt es noch keine Einstellungen.', '* wirkt erst nach einem Neustart von PointForge',
    'Die Datei enthält keine bekannten Einstellungen.', '%1 Einstellungen geladen. Mit „OK“ oder „Übernehmen“ werden sie wirksam.',
    'Einige Änderungen wirken erst nach einem Neustart von PointForge.',
    'Registrierung', 'Gruppen', 'Scans', 'Ziele', 'Noch keine Ziele', 'Gruppentransformation bearbeiten …', 'Alle aufklappen', 'Alle zuklappen',
    'Transformation bearbeiten …',
    'Haken: erkannte Ziele in der 3D-Ansicht zeigen', 'Haken: die Ziele dieses Scans in der 3D-Ansicht zeigen',
    'Ziele erkennen', 'Punkte + Kamera', 'nur Punkte', 'nur Kamera', 'Doppelklick: Punktnummer eintragen. Rechtsklick: Ziel löschen',
    'Entfernung', 'Ebene, Rauheit', 'Punktnummer', 'Punktnummer des Ziels (wie auf dem Papier):', 'Punktnummer eintragen …', 'Ziel löschen',
    'Sucht Zielmarken (Papiertargets) nach der Vorlage in den gewählten Standpunkten (ohne Auswahl: in allen), im Reflektivitätsbild der Scanpunkte und im Kamerabild',
    'Vorlagen', 'Vorlage einlesen …', 'Vorlage bearbeiten …', 'Vorlage löschen',
    'Bilder von Zielmarken, nach denen gesucht wird. Rechtsklick: Vorlage einlesen',
    'Doppelklick öffnet die Vorlage zum Bearbeiten',
    
    'Papierformat:', 'Eigene Maße', 'Breite:', 'Höhe:', '1. Mittelpunkt setzen/korrigieren (dort berühren sich die schwarzen Felder)', '2. Feldkante ziehen (nur wenn die automatische Erkennung falsch liegt)', 'Mausrad: zoomen · rechte oder mittlere Maustaste ziehen: verschieben · Doppelklick mit der rechten Taste: ganzes Bild', 'Achtung: Das Seitenverhältnis des Bildes passt nicht zu Breite und Höhe des Blatts (%1 : %2 mm je Pixel). Bild auf das Blatt zuschneiden oder die Maße ändern.', 'Das Schachbrettmuster wurde nicht automatisch gefunden: bitte Mittelpunkt setzen und eine Feldkante ziehen.', 'Muster automatisch erkannt (Mittelpunkt und Feldkante); bei Bedarf Mittelpunkt korrigieren.',
    'Muster neu suchen', 'Sucht das Schachbrettmuster im Vorlagenbild noch einmal automatisch (setzt Mittelpunkt und Feldkante neu)', 'Achtung: Die Feldkante wirkt unplausibel (unter 5 mm oder über 1 m). Bitte Papierformat, Mittelpunkt und Feldkante prüfen.',
    'Noch keine Referenzscans – Rechtsklick auf einen Scan: festhalten',
    'Passpunkt (von Hand)',
    'Zielvorlage einlesen', 'Zielvorlage bearbeiten', 'Bilddatei wählen …', 'Name der Vorlage',
    
    '3. Nummernfeld aufziehen (optional)', 'Noch kein Bild geladen', 'Kantenlänge eines schwarzen Feldes in Wirklichkeit:',
    'Bilddatei der Zielvorlage', 'Bilder (*.png *.jpg *.jpeg *.bmp *.tif *.tiff);;Alle Dateien (*)',
    'Die Datei lässt sich nicht öffnen.',
    'Das Bild lässt sich nicht lesen. Unterstützt: PNG, JPEG, BMP, TIFF. Eine PDF-Datei bitte vorher als Bild speichern.',
    'Bild', 'Feldkante: %1 Pixel', 'Feldkante im Bild', 'Größe: %1 mm', 'wirkliche Größe', 'Nummernfeld', 'Nummernfeld (optional)',
    'Maßstab: %1 mm je Bildpixel',
    'Es ist noch kein Bild geladen.',
    'Die Kantenlänge eines Feldes im Bild fehlt (zwei Punkte an den Kanten eines schwarzen Feldes anklicken).',
    'Die wirkliche Kantenlänge eines Feldes fehlt.', 'Das Nummernfeld ist leer.',
    'Der Mittelpunkt des Musters ist noch nicht gesetzt (Schritt 1).',
    'Bild einer Zielmarke (z. B. Papiertarget) einlesen und Mittelpunkt, Feldgröße und Nummernfeld angeben', 'Ziele',
    'Ausgewählte Scans löschen', 'Referenzscans', ' · fixiert', 'Festhaltung aufheben', 'Festhaltung der Gruppe aufheben',
    'Gruppe festhalten', 'Festhalten (Referenz)', 'Festgehalten',
    'Die gewählten Scans festhalten: sie bleiben bei Gizmo, Transformationsfenster und Registrierung an ihrem Platz',
    'Die Festhaltung der gewählten Scans aufheben',
    'Festgehaltene Scans bleiben bei der Registrierung an ihrem Platz. Festhalten: Rechtsklick auf einen Scan oder seine Registrierung.',
    'Festgehalten. Rechtsklick: Festhaltung aufheben; Doppelklick öffnet die Transformation.',
    'Scan oder Gruppe ist festgehalten und lässt sich nicht ändern. Die Festhaltung hebt man im Projektbrowser auf (Rechtsklick).',
    'Referenzscan, Gruppen und Ziele für die Registrierung der Scans',
    'Gruppen von Scans, die gemeinsam bewegt werden', 'Doppelklick öffnet die Gruppentransformation',
    'Erkannte Zielmarken (Papiertargets, Kugeln)',
)

def main():
    found = collect()
    if '--list' in sys.argv:
        for s in sorted(found):
            print(s.replace('\n', '\\n'))
        print(len(found), 'Texte', file=sys.stderr)
        return
    ts_path = os.path.join(ROOT, 'translations', 'pointforge_en.ts')
    existing = {}
    if os.path.exists(ts_path):
        for msg in ET.parse(ts_path).getroot().iter('message'):
            src = msg.findtext('source')
            tr = msg.find('translation')
            if src is not None and tr is not None and tr.text and tr.get('type') != 'unfinished':
                existing[src] = tr.text
    os.makedirs(os.path.dirname(ts_path), exist_ok=True)
    with open(ts_path, 'w', encoding='utf-8') as f:
        f.write('<?xml version="1.0" encoding="utf-8"?>\n<!DOCTYPE TS>\n<TS version="2.1" language="en_US" sourcelanguage="de_DE">\n<context>\n    <name>UI</name>\n')
        for s in sorted(found):
            loc = found[s]
            f.write('    <message>\n')
            f.write(f'        <location filename="../{loc[0]}" line="{loc[1]}"/>\n')
            f.write(f'        <source>{html.escape(s, quote=False)}</source>\n')
            if s in existing:
                f.write(f'        <translation>{html.escape(existing[s], quote=False)}</translation>\n')
            else:
                f.write('        <translation type="unfinished"></translation>\n')
            f.write('    </message>\n')
        f.write('</context>\n</TS>\n')
    todo = sum(1 for s in found if s not in existing)
    print(f'{len(found)} Texte, {todo} ohne Uebersetzung -> {ts_path}')

if __name__ == '__main__':
    main()
