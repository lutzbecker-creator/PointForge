# -*- coding: utf-8 -*-
"""Zielpunkte als CSV: schreibt die Koordinaten aller Ziele (Zielmarken) des Projekts in eine CSV-Datei.

Aufruf in PointForge:  py.run zielpunkte_csv      (Datei in %APPDATA%/PointForge/scripts ablegen)

Ein Fenster fragt ab:
  - Koordinaten:   Welt (mit der Registrierung der Scans), Scankoordinaten oder beide
  - nur Ziele mit Punktnummer (die Nummer, die beim Erkennen bzw. von Hand eingetragen wurde)
  - Trennzeichen (Semikolon, Komma, Tabulator) und Dezimalzeichen (Komma oder Punkt)
  - Nachkommastellen und Zieldatei

Ausgabe:
  - einzeln:   eine Zeile je erkanntem Ziel (alle Spalten unten)
  - gemittelt: eine Zeile je Punktnummer mit den gemittelten Weltkoordinaten aller Ziele dieser Nummer (ein Ziel je Scan);
               Spalten nur Punktnummer, X, Y, Z. Ziele ohne Punktnummer fehlen dann (sie lassen sich nicht zuordnen).

Spalten (einzeln): Punktnummer, Ziel-ID, X, Y, Z (Welt), X_Scan, Y_Scan, Z_Scan, Scan, Standpunkt, Vorlage, Entfernung_m,
Eindeutigkeit, Verfahren (Punkte / Kamera / Punkte+Kamera / von Hand), Abweichung_mm.
Die Datei wird mit UTF-8-Kennung geschrieben, damit Excel die Umlaute richtig zeigt.

Welt-Koordinaten sind die Mittelpunkte der Ziele im Projektsystem mit der WIRKSAMEN Registrierung der Scans zum Zeitpunkt
des Aufrufs. Nach einer Registrierung also noch einmal ausfuehren.

Ohne Fenster (tkinter fehlt oder Bedienung ohne Oberflaeche): die Werte unter EINSTELLUNGEN aendern.
"""
import csv
import os
import time

# ---- EINSTELLUNGEN (gelten, wenn kein Fenster angezeigt werden kann) --------------------------------------
EINSTELLUNGEN = {
    "ausgabe": "einzeln",      # "einzeln" (je Ziel eine Zeile) oder "gemittelt" (je Punktnummer eine Zeile: Punktnummer, X, Y, Z)
    "koordinaten": "welt",     # "welt", "scan" oder "beide"
    "nur_nummeriert": False,   # True: nur Ziele mit Punktnummer
    "trenner": ";",            # ";", "," oder "\t"
    "dezimal": ",",            # "," oder "."
    "stellen": 4,              # Nachkommastellen der Koordinaten
    "datei": None,             # None = Ordner scripts, Name mit Zeitstempel
}

KOPF_WELT = ["X", "Y", "Z"]
KOPF_SCAN = ["X_Scan", "Y_Scan", "Z_Scan"]


def _standardpfad():
    basis = os.environ.get("APPDATA") or os.path.expanduser("~")
    ordner = os.path.join(basis, "PointForge", "scripts")
    try:
        os.makedirs(ordner, exist_ok=True)
    except OSError:
        ordner = os.path.expanduser("~")
    return os.path.join(ordner, "zielpunkte_%s.csv" % time.strftime("%Y%m%d_%H%M%S"))


def _verfahren(t):
    if t.get("manual"):
        return "von Hand"
    if t.get("by_points") and t.get("by_camera"):
        return "Punkte+Kamera"
    if t.get("by_points"):
        return "Punkte"
    if t.get("by_camera"):
        return "Kamera"
    return ""


def _zahl(x, stellen, dezimal):
    s = "%.*f" % (stellen, x)
    return s.replace(".", dezimal) if dezimal != "." else s


def _sortschluessel(t):
    """Zuerst Ziele mit Zahl als Nummer (nach Wert), dann Ziele mit Textnummer, zuletzt die ohne Nummer (nach ID)."""
    nr = (t.get("number") or "").strip()
    if not nr:
        return (2, 0.0, "", t.get("id", ""))
    try:
        return (0, float(nr.replace(",", ".")), nr, t.get("id", ""))
    except ValueError:
        return (1, 0.0, nr.lower(), t.get("id", ""))


def zeilen(ziele, koordinaten="welt", nur_nummeriert=False, stellen=4, dezimal=","):
    """Kopfzeile und Datenzeilen als Listen von Texten."""
    welt = koordinaten in ("welt", "beide")
    scan = koordinaten in ("scan", "beide")
    kopf = ["Punktnummer", "Ziel-ID"] + (KOPF_WELT if welt else []) + (KOPF_SCAN if scan else []) + \
           ["Scan", "Standpunkt", "Vorlage", "Entfernung_m", "Eindeutigkeit", "Verfahren", "Abweichung_mm"]
    daten = []
    for t in sorted(ziele, key=_sortschluessel):
        nr = (t.get("number") or "").strip()
        if nur_nummeriert and not nr:
            continue
        z = [nr, t.get("id", "")]
        if welt:
            z += [_zahl(v, stellen, dezimal) for v in t["world"]]
        if scan:
            z += [_zahl(v, stellen, dezimal) for v in t["local"]]
        dev = t.get("deviation", -1.0)
        z += [t.get("scan", ""), t.get("station", ""), t.get("template", ""),
              _zahl(t.get("range", 0.0), 3, dezimal), _zahl(t.get("score", 0.0), 2, dezimal), _verfahren(t),
              _zahl(dev * 1000.0, 1, dezimal) if dev is not None and dev >= 0 else ""]
        daten.append(z)
    return kopf, daten


def zeilen_gemittelt(ziele, stellen=4, dezimal=","):
    """Kopfzeile und Datenzeilen: je Punktnummer der Mittelwert der Weltkoordinaten aller Ziele mit dieser Nummer.
    Rueckgabe: kopf, daten, anzahl_ohne_nummer. Nummern werden ohne Beachtung von Gross-/Kleinschreibung und Leerzeichen
    am Rand zusammengefasst."""
    gruppen = {}
    ohne = 0
    for t in sorted(ziele, key=_sortschluessel):
        nr = (t.get("number") or "").strip()
        if not nr:
            ohne += 1
            continue
        g = gruppen.setdefault(nr.lower(), {"nr": nr, "summe": [0.0, 0.0, 0.0], "n": 0})
        for i in range(3):
            g["summe"][i] += float(t["world"][i])
        g["n"] += 1
    daten = []
    for g in sorted(gruppen.values(), key=lambda g: _sortschluessel({"number": g["nr"]})):
        daten.append([g["nr"]] + [_zahl(v / g["n"], stellen, dezimal) for v in g["summe"]])
    return ["Punktnummer", "X", "Y", "Z"], daten, ohne


def ausfuehren(koordinaten="welt", nur_nummeriert=False, trenner=";", dezimal=",", stellen=4, datei=None, protokoll=print,
               ausgabe="einzeln"):
    if not hasattr(pf, "targets"):
        raise RuntimeError("Diese PointForge-Version kennt pf.targets() noch nicht. Bitte PointForge aktualisieren.")
    ziele = pf.targets()
    if not ziele:
        protokoll("Das Projekt enthaelt keine Ziele (Registrieren > Ziele erkennen).")
        return None
    if trenner == dezimal:
        raise ValueError("Trennzeichen und Dezimalzeichen duerfen nicht gleich sein.")
    if ausgabe == "gemittelt":
        kopf, daten, ohne_nr = zeilen_gemittelt(ziele, stellen, dezimal)
        if not daten:
            protokoll("Keine Ziele mit Punktnummer vorhanden (%d Ziele ohne Nummer)." % len(ziele))
            return None
        pfad = datei or _standardpfad()
        with open(pfad, "w", newline="", encoding="utf-8-sig") as f:
            w = csv.writer(f, delimiter=trenner)
            w.writerow(kopf)
            w.writerows(daten)
        protokoll("%d Punkte gemittelt aus %d Zielen geschrieben: %s" % (len(daten), len(ziele) - ohne_nr, pfad))
        if ohne_nr:
            protokoll("Hinweis: %d Ziele ohne Punktnummer wurden nicht ausgegeben." % ohne_nr)
        return pfad
    kopf, daten = zeilen(ziele, koordinaten, nur_nummeriert, stellen, dezimal)
    if not daten:
        protokoll("Keine Ziele mit Punktnummer vorhanden (%d Ziele ohne Nummer)." % len(ziele))
        return None
    pfad = datei or _standardpfad()
    with open(pfad, "w", newline="", encoding="utf-8-sig") as f:
        w = csv.writer(f, delimiter=trenner)
        w.writerow(kopf)
        w.writerows(daten)
    ohne = sum(1 for t in ziele if not (t.get("number") or "").strip())
    protokoll("%d Ziele geschrieben: %s" % (len(daten), pfad))
    if ohne and not nur_nummeriert:
        protokoll("Hinweis: %d Ziele haben keine Punktnummer." % ohne)
    return pfad


def _fenster():
    """Eingabefenster. Liefert ein Dict oder None (abgebrochen). Wirft eine Ausnahme, wenn kein Fenster moeglich ist."""
    import tkinter as tk
    from tkinter import filedialog, ttk

    root = tk.Tk()
    root.title("Zielpunkte als CSV")
    root.resizable(False, False)
    try:
        root.attributes("-topmost", True)
    except tk.TclError:
        pass
    ziele = pf.targets() if hasattr(pf, "targets") else []
    anzahl = len(ziele)
    nummeriert = sum(1 for t in ziele if (t.get("number") or "").strip())

    rahmen = ttk.Frame(root, padding=12)
    rahmen.grid(sticky="nsew")
    ttk.Label(rahmen, text="%d Ziele im Projekt, davon %d mit Punktnummer." % (anzahl, nummeriert)).grid(
        row=0, column=0, columnspan=3, sticky="w", pady=(0, 8))

    ttk.Label(rahmen, text="Ausgabe:").grid(row=1, column=0, sticky="w")
    ausgabe = tk.StringVar(value=EINSTELLUNGEN["ausgabe"])
    ttk.Radiobutton(rahmen, text="Je Ziel eine Zeile (alle Spalten)", value="einzeln", variable=ausgabe).grid(row=1, column=1, columnspan=2, sticky="w")
    ttk.Radiobutton(rahmen, text="Gemittelt: je Punktnummer eine Zeile (Punktnummer, X, Y, Z)", value="gemittelt", variable=ausgabe).grid(
        row=2, column=1, columnspan=2, sticky="w")

    ttk.Label(rahmen, text="Koordinaten:").grid(row=3, column=0, sticky="w", pady=(8, 0))
    koord = tk.StringVar(value=EINSTELLUNGEN["koordinaten"])
    for i, (wert, text) in enumerate((("welt", "Welt (mit Registrierung)"), ("scan", "Scankoordinaten"), ("beide", "beide"))):
        ttk.Radiobutton(rahmen, text=text, value=wert, variable=koord).grid(row=3 + i, column=1, columnspan=2, sticky="w", pady=(8, 0) if i == 0 else 0)

    nur = tk.BooleanVar(value=EINSTELLUNGEN["nur_nummeriert"])
    ttk.Checkbutton(rahmen, text="Nur Ziele mit Punktnummer", variable=nur).grid(row=7, column=0, columnspan=3, sticky="w", pady=(8, 0))

    ttk.Label(rahmen, text="Trennzeichen:").grid(row=8, column=0, sticky="w", pady=(8, 0))
    trenner = tk.StringVar(value={";": "Semikolon", ",": "Komma", "\t": "Tabulator"}.get(EINSTELLUNGEN["trenner"], "Semikolon"))
    ttk.Combobox(rahmen, textvariable=trenner, values=("Semikolon", "Komma", "Tabulator"), state="readonly", width=12).grid(
        row=8, column=1, sticky="w", pady=(8, 0))

    ttk.Label(rahmen, text="Dezimalzeichen:").grid(row=9, column=0, sticky="w")
    dezimal = tk.StringVar(value="Komma" if EINSTELLUNGEN["dezimal"] == "," else "Punkt")
    ttk.Combobox(rahmen, textvariable=dezimal, values=("Komma", "Punkt"), state="readonly", width=12).grid(row=9, column=1, sticky="w")

    ttk.Label(rahmen, text="Nachkommastellen:").grid(row=10, column=0, sticky="w")
    stellen = tk.IntVar(value=int(EINSTELLUNGEN["stellen"]))
    ttk.Spinbox(rahmen, from_=0, to=8, textvariable=stellen, width=5).grid(row=10, column=1, sticky="w")

    ttk.Label(rahmen, text="Datei:").grid(row=11, column=0, sticky="w", pady=(8, 0))
    datei = tk.StringVar(value=EINSTELLUNGEN["datei"] or _standardpfad())
    ttk.Entry(rahmen, textvariable=datei, width=52).grid(row=11, column=1, sticky="we", pady=(8, 0))

    def waehlen():
        p = filedialog.asksaveasfilename(parent=root, title="CSV speichern", defaultextension=".csv",
                                         initialfile=os.path.basename(datei.get()), initialdir=os.path.dirname(datei.get()) or None,
                                         filetypes=[("CSV-Dateien", "*.csv"), ("Alle Dateien", "*.*")])
        if p:
            datei.set(p)

    ttk.Button(rahmen, text="…", width=3, command=waehlen).grid(row=11, column=2, padx=(4, 0), pady=(8, 0))

    ergebnis = {}

    def start():
        ergebnis.update(
            ausgabe=ausgabe.get(), koordinaten=koord.get(), nur_nummeriert=bool(nur.get()),
            trenner={"Semikolon": ";", "Komma": ",", "Tabulator": "\t"}[trenner.get()],
            dezimal="," if dezimal.get() == "Komma" else ".", stellen=max(0, min(8, int(stellen.get()))), datei=datei.get().strip() or None)
        root.destroy()

    knoepfe = ttk.Frame(rahmen)
    knoepfe.grid(row=12, column=0, columnspan=3, sticky="e", pady=(12, 0))
    ttk.Button(knoepfe, text="Schreiben", command=start).grid(row=0, column=0, padx=4)
    ttk.Button(knoepfe, text="Abbrechen", command=root.destroy).grid(row=0, column=1, padx=4)
    root.bind("<Return>", lambda _e: start())
    root.bind("<Escape>", lambda _e: root.destroy())
    root.mainloop()
    return ergebnis or None


def main():
    protokoll = pf.log
    try:
        w = _fenster()
    except Exception as ex:          # tkinter fehlt oder kein Fenster moeglich
        protokoll("Kein Eingabefenster (%s). Es gelten die EINSTELLUNGEN am Anfang des Skripts." % ex)
        w = dict(EINSTELLUNGEN)
    if not w:
        protokoll("Abgebrochen.")
        return
    ausfuehren(w["koordinaten"], w["nur_nummeriert"], w["trenner"], w["dezimal"], w["stellen"], w["datei"], protokoll, w.get("ausgabe", "einzeln"))


if __name__ == "__main__":
    main()
