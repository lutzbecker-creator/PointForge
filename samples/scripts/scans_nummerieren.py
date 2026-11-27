# -*- coding: utf-8 -*-
"""Scans nummerieren: benennt alle oder die gewaehlten Scans neu durch, mit Praefix und laufender Nummer (z. B. Scan_001, Scan_002 ...).

Aufruf in PointForge:  py.run scans_nummerieren      (Datei in %APPDATA%/PointForge/scripts ablegen)

Ein Fenster fragt ab:
  - Praefix (z. B. "Scan_"), Startnummer, Anzahl der Stellen (mit fuehrenden Nullen), Schrittweite, Suffix (optional)
  - Welche Scans: nur die im Viewer/Projektbrowser GEWAEHLTEN (Standard, wenn etwas gewaehlt ist) oder ALLE
  - Reihenfolge: wie im Projekt, nach bisherigem Namen (natuerlich sortiert: Scan2 vor Scan10) oder nach Standpunkt
Eine Vorschau (alt -> neu) aktualisiert sich bei jeder Eingabe. "Umbenennen" setzt die Namen; sie erscheinen sofort im
Projektbrowser und in allen Fenstern (Zielpunkte, Schnitte, Gruppen ...).

Hinweis: Das Umbenennen laesst sich nicht mit Strg+Z zuruecknehmen. Das Protokoll (Befehlszeile) listet alt -> neu,
so dass sich die alten Namen wiederherstellen lassen. Die Scan-IDs (D0001 ...) aendern sich nicht.

Ohne Fenster (tkinter fehlt): die Werte unter EINSTELLUNGEN aendern.
"""
import re

# ---- EINSTELLUNGEN (gelten, wenn kein Fenster angezeigt werden kann) --------------------------------------
EINSTELLUNGEN = {
    "praefix": "Scan_",
    "start": 1,
    "stellen": 3,          # 3 -> 001, 002, ...
    "schritt": 1,
    "suffix": "",
    "auswahl": "gewaehlt", # "gewaehlt" (nur gewaehlte; wenn keiner gewaehlt ist: alle) oder "alle"
    "reihenfolge": "projekt",   # "projekt", "name" oder "standpunkt"
}


def _natuerlich(text):
    """Sortierschluessel, der Zahlen im Text als Zahlen vergleicht (Scan2 vor Scan10)."""
    return [int(t) if t.isdigit() else t.lower() for t in re.split(r"(\d+)", text or "")]


def waehle(scans, auswahl, reihenfolge):
    """Liefert die Scans (Liste von dicts aus pf.scans()) in der Reihenfolge, in der sie nummeriert werden."""
    if auswahl == "gewaehlt":
        gew = [s for s in scans if s.get("selected")]
        liste = gew if gew else list(scans)
    else:
        liste = list(scans)
    if reihenfolge == "name":
        liste.sort(key=lambda s: _natuerlich(s.get("name", "")))
    elif reihenfolge == "standpunkt":
        liste.sort(key=lambda s: (_natuerlich(s.get("station", "")), _natuerlich(s.get("id", ""))))
    return liste


def neue_namen(liste, praefix, start, stellen, schritt, suffix):
    """Liste der neuen Namen, gleiche Reihenfolge wie liste."""
    out = []
    nr = int(start)
    for _ in liste:
        out.append("%s%0*d%s" % (praefix, max(0, int(stellen)), nr, suffix))
        nr += int(schritt)
    return out


def _sauber(name):
    # Anfuehrungszeichen wuerden die Befehlszeile stoeren
    return name.replace('"', "").strip()


def ausfuehren(praefix, start, stellen, schritt, suffix, auswahl, reihenfolge, protokoll=print):
    scans = pf.scans()
    if not scans:
        protokoll("Das Projekt enthält keine Scans.")
        return 0
    liste = waehle(scans, auswahl, reihenfolge)
    namen = [_sauber(n) for n in neue_namen(liste, praefix, start, stellen, schritt, suffix)]
    fremd = {s["name"] for s in scans if s not in liste}
    doppelt = [n for n in namen if n in fremd]
    if doppelt:
        protokoll("Achtung: %d neue Namen gibt es schon bei nicht umbenannten Scans (z. B. %s)." % (len(doppelt), doppelt[0]))
    fertig = 0
    for s, neu in zip(liste, namen):
        if not neu:
            continue
        ok, meldung = pf.try_run('scan.rename id=%s name="%s"' % (s["id"], neu))
        if ok:
            protokoll("%s: %s -> %s" % (s["id"], s.get("name", ""), neu))
            fertig += 1
        else:
            protokoll("%s: Fehler: %s" % (s["id"], meldung))
    protokoll("%d von %d Scans umbenannt." % (fertig, len(liste)))
    return fertig


def _fenster():
    """Zeigt das Eingabefenster. Liefert dict mit den Werten oder None bei Abbruch."""
    import tkinter as tk
    from tkinter import ttk

    e = EINSTELLUNGEN
    alle = pf.scans()
    hat_auswahl = any(s.get("selected") for s in alle)
    ergebnis = {}
    root = tk.Tk()
    root.title("PointForge: Scans nummerieren")
    try:
        root.attributes("-topmost", True)
    except Exception:
        pass
    frm = ttk.Frame(root, padding=12)
    frm.grid(sticky="nsew")

    v_pre = tk.StringVar(value=e["praefix"])
    v_start = tk.StringVar(value=str(e["start"]))
    v_stellen = tk.StringVar(value=str(e["stellen"]))
    v_schritt = tk.StringVar(value=str(e["schritt"]))
    v_suf = tk.StringVar(value=e["suffix"])
    v_aus = tk.StringVar(value="gewaehlt" if (e["auswahl"] == "gewaehlt" and hat_auswahl) else "alle")
    v_reihe = tk.StringVar(value=e["reihenfolge"])
    meldung = tk.StringVar(value="")

    zeilen = [("Präfix:", v_pre), ("Startnummer:", v_start), ("Stellen (führende Nullen):", v_stellen),
              ("Schrittweite:", v_schritt), ("Suffix (optional):", v_suf)]
    for i, (text, var) in enumerate(zeilen):
        ttk.Label(frm, text=text).grid(row=i, column=0, sticky="w", pady=2)
        ttk.Entry(frm, textvariable=var, width=14).grid(row=i, column=1, sticky="w", padx=(8, 0))

    ttk.Label(frm, text="Welche Scans:").grid(row=5, column=0, sticky="w", pady=(8, 0))
    f1 = ttk.Frame(frm)
    f1.grid(row=5, column=1, sticky="w", padx=(8, 0), pady=(8, 0))
    gew_text = "Nur gewählte (%d)" % sum(1 for s in alle if s.get("selected"))
    rb = ttk.Radiobutton(f1, text=gew_text, variable=v_aus, value="gewaehlt")
    rb.grid(row=0, column=0, sticky="w")
    if not hat_auswahl:
        rb.state(["disabled"])
    ttk.Radiobutton(f1, text="Alle (%d)" % len(alle), variable=v_aus, value="alle").grid(row=1, column=0, sticky="w")

    ttk.Label(frm, text="Reihenfolge:").grid(row=6, column=0, sticky="w", pady=(8, 0))
    f2 = ttk.Frame(frm)
    f2.grid(row=6, column=1, sticky="w", padx=(8, 0), pady=(8, 0))
    ttk.Radiobutton(f2, text="wie im Projekt", variable=v_reihe, value="projekt").grid(row=0, column=0, sticky="w")
    ttk.Radiobutton(f2, text="nach bisherigem Namen", variable=v_reihe, value="name").grid(row=1, column=0, sticky="w")
    ttk.Radiobutton(f2, text="nach Standpunkt", variable=v_reihe, value="standpunkt").grid(row=2, column=0, sticky="w")

    ttk.Label(frm, text="Vorschau (alt → neu):").grid(row=7, column=0, columnspan=2, sticky="w", pady=(10, 2))
    lf = ttk.Frame(frm)
    lf.grid(row=8, column=0, columnspan=2, sticky="nsew")
    vorschau = tk.Listbox(lf, height=12, width=58, exportselection=False)
    sb = ttk.Scrollbar(lf, orient="vertical", command=vorschau.yview)
    vorschau.configure(yscrollcommand=sb.set)
    vorschau.grid(row=0, column=0)
    sb.grid(row=0, column=1, sticky="ns")
    ttk.Label(frm, textvariable=meldung, foreground="#a00").grid(row=9, column=0, columnspan=2, sticky="w", pady=(4, 0))
    ttk.Label(frm, text="Das Umbenennen lässt sich nicht mit Strg+Z zurücknehmen (das Protokoll listet alt → neu).",
              foreground="#666").grid(row=10, column=0, columnspan=2, sticky="w", pady=(4, 0))

    def lesen():
        try:
            start = int(v_start.get())
            stellen = int(v_stellen.get())
            schritt = int(v_schritt.get())
            if stellen < 0 or stellen > 12 or schritt == 0:
                raise ValueError
        except ValueError:
            return None
        return {"praefix": v_pre.get(), "start": start, "stellen": stellen, "schritt": schritt, "suffix": v_suf.get(),
                "auswahl": v_aus.get(), "reihenfolge": v_reihe.get()}

    def aktualisieren(*_):
        w = lesen()
        vorschau.delete(0, "end")
        if not w:
            meldung.set("Bitte ganze Zahlen eingeben (Stellen 0–12, Schrittweite nicht 0).")
            return
        meldung.set("")
        liste = waehle(alle, w["auswahl"], w["reihenfolge"])
        namen = neue_namen(liste, w["praefix"], w["start"], w["stellen"], w["schritt"], w["suffix"])
        for s, n in zip(liste, namen):
            vorschau.insert("end", "%s   %s  →  %s" % (s["id"], s.get("name", ""), _sauber(n)))

    for v in (v_pre, v_start, v_stellen, v_schritt, v_suf, v_aus, v_reihe):
        v.trace_add("write", aktualisieren)
    aktualisieren()

    def start():
        w = lesen()
        if w:
            ergebnis.update(w)
            root.destroy()

    kn = ttk.Frame(frm)
    kn.grid(row=11, column=0, columnspan=2, pady=(12, 0), sticky="e")
    ttk.Button(kn, text="Umbenennen", command=start).grid(row=0, column=0, padx=4)
    ttk.Button(kn, text="Abbrechen", command=root.destroy).grid(row=0, column=1, padx=4)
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
    ausfuehren(w["praefix"], w["start"], w["stellen"], w["schritt"], w["suffix"], w["auswahl"], w["reihenfolge"], protokoll=protokoll)


if __name__ == "__main__":
    main()
