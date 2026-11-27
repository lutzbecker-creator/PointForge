# -*- coding: utf-8 -*-
"""Zufallsstoerung: verschiebt und dreht alle Scans um zufaellige Betraege (Test fuer Best-Fit / Registrierung).

Die Drehung erfolgt um den Schwerpunkt des jeweiligen Scans (Mittelwert seiner Punkte, bei sehr vielen
Bloecken aus gleichmaessig verteilten Bloecken geschaetzt): der Schwerpunkt wandert nur um die zufaellige
Verschiebung, die Drehung allein verschiebt ihn nicht. Abschaltbar ("Um den Schwerpunkt drehen").

Aufruf in PointForge:  py.run zufallsstoerung      (Datei in %APPDATA%/PointForge/scripts ablegen)

Ein Fenster fragt die Hoechstwerte ab (Standard 10 cm und 5 Grad) und zeigt die Liste der Scans: gestoert werden
nur die markierten Scans (Standard: alle markiert; mehrere mit Strg oder Umschalt). Jeder markierte Scan wird
einzeln und unabhaengig von den anderen gestoert. Fuer jeden Scan wird eine Richtung zufaellig
gewaehlt und ein Betrag zwischen 0 und dem Hoechstwert. Die Verschiebung ist also hoechstens so gross wie
eingegeben, ebenso der Drehwinkel (Drehvektor aus omega, phi, kappa).

Standard ("Zur jetzigen Lage hinzufügen"): Die Stoerung wird ZUSATZ zur jetzigen Lage jedes Scans angebracht (Befehl
register.delta, Drehung um den Schwerpunkt). Registrierung, Georeferenzierung und Lage der Schnitte bleiben erhalten; die
Scans wandern nur um die Zufallswerte. Ist die Option aus, gilt das alte Verhalten:
Das Skript SETZT die Transformation jedes Scans (Art rigid6) auf die Zufallswerte. Eine vorhandene
Registrierung der Scans wird dabei ersetzt, nicht ergaenzt (die Scans springen dann auf die Lage beim Import). Scans mit Referenz (festgehalten) und mit
"Horizontale beibehalten" werden uebersprungen und gemeldet.
Die verwendeten Werte stehen in einer CSV-Datei im Ordner scripts (zum Vergleich mit dem Ergebnis des Best-Fit).
"Zuruecksetzen" setzt alle Scans auf Verschiebung 0 und Drehung 0.
Rueckgaengig: Strg+Z macht die ganze Stoerung in einem Schritt rueckgaengig (Bearbeiten > Rueckgaengig).

Ohne Fenster (tkinter fehlt oder Bedienung ohne Oberflaeche): die Werte unter EINSTELLUNGEN aendern.
"""
import array
import csv
import math
import os
import random
import time

# ---- EINSTELLUNGEN (gelten, wenn kein Fenster angezeigt werden kann) --------------------------------------
EINSTELLUNGEN = {
    "max_cm": 10.0,        # groesste Verschiebung je Scan in cm
    "max_grad": 5.0,       # groesster Drehwinkel je Scan in Grad
    "nur_xy": False,       # True: keine Verschiebung in Z
    "nur_kappa": False,    # True: nur Drehung um Z (omega und phi bleiben 0)
    "um_schwerpunkt": True,  # True: Drehung um den Schwerpunkt des Scans, False: um den Projektursprung (nur wenn nicht relativ)
    "relativ": True,       # True: Stoerung zur jetzigen Lage hinzufuegen (Registrierung bleibt), False: Lage auf Import + Stoerung setzen
    "seed": None,          # Zahl fuer wiederholbare Zufallswerte, None = jedes Mal anders
    "scans": None,         # None = alle Scans, sonst Liste von IDs, z. B. ["D0001", "D0004"]
}


class _KeinBlock:
    def __enter__(self):
        return self

    def __exit__(self, *exc):
        return False


def _richtung(dim):
    """Zufaellige Einheitsrichtung (gleichverteilt) in dim Dimensionen (1, 2 oder 3)."""
    if dim == 1:
        return [random.choice((-1.0, 1.0))]
    while True:
        v = [random.gauss(0.0, 1.0) for _ in range(dim)]
        n = math.sqrt(sum(x * x for x in v))
        if n > 1e-9:
            return [x / n for x in v]


def zufallswerte(max_cm, max_grad, nur_xy=False, nur_kappa=False):
    """Eine Zufallsstoerung: (tx, ty, tz in m, omega, phi, kappa in Grad)."""
    d = _richtung(2 if nur_xy else 3)
    t = random.uniform(0.0, max_cm) / 100.0
    tx, ty = d[0] * t, d[1] * t
    tz = 0.0 if nur_xy else d[2] * t
    if nur_kappa:
        omega, phi, kappa = 0.0, 0.0, _richtung(1)[0] * random.uniform(0.0, max_grad)
    else:
        r = _richtung(3)
        a = random.uniform(0.0, max_grad)
        omega, phi, kappa = r[0] * a, r[1] * a, r[2] * a
    return tx, ty, tz, omega, phi, kappa


def _zeile(scan, w):
    tx, ty, tz, om, ph, ka = w
    return ("register.transform scan=%s model=rigid6 tx=%.6f ty=%.6f tz=%.6f omega=%.6f phi=%.6f kappa=%.6f unit=grad"
            % (scan, tx, ty, tz, om, ph, ka))


def _csv_pfad():
    basis = os.environ.get("APPDATA") or os.path.expanduser("~")
    ordner = os.path.join(basis, "PointForge", "scripts")
    try:
        os.makedirs(ordner, exist_ok=True)
    except OSError:
        ordner = os.path.expanduser("~")
    return os.path.join(ordner, "zufallsstoerung_%s.csv" % time.strftime("%Y%m%d_%H%M%S"))


MAX_BLOECKE = 200      # hoechstens so viele Punktbloecke je Scan fuer den Schwerpunkt auswerten


def _schwerpunkt(sid):
    """Schwerpunkt der Punkte eines Scans in Originalkoordinaten (x, y, z) oder None (keine Punkte)."""
    try:
        n = int(pf._chunk_count(str(sid)))
        hol = lambda i: pf._chunk(str(sid), i)
    except AttributeError:
        bl = list(pf.iter_chunks(sid))
        n = len(bl)
        hol = lambda i: bl[i]
    if n <= 0:
        return None
    schritt = max(1, n // MAX_BLOECKE)
    sx = sy = sz = 0.0
    cnt = 0
    for i in range(0, n, schritt):
        xyz, origin, _rgb, _int = hol(i)
        a = array.array("f")
        a.frombytes(bytes(xyz))
        k = len(a) // 3
        if not k:
            continue
        sx += sum(a[0::3]) + origin[0] * k
        sy += sum(a[1::3]) + origin[1] * k
        sz += sum(a[2::3]) + origin[2] * k
        cnt += k
    return None if cnt == 0 else (sx / cnt, sy / cnt, sz / cnt)


def _mat(sid):
    """Wirksame 4x4-Matrix des Scans als Liste von 16 Zahlen (zeilenweise)."""
    return list(pf._matrix(str(sid)))


def _anwenden(m, v):
    return [m[0] * v[0] + m[1] * v[1] + m[2] * v[2] + m[3],
            m[4] * v[0] + m[5] * v[1] + m[6] * v[2] + m[7],
            m[8] * v[0] + m[9] * v[1] + m[10] * v[2] + m[11]]


def _drehanteil(m1, m0):
    """R = R1 * R0^T aus den Drehanteilen zweier Matrizen (R0 ist eine Drehung, Inverse = Transponierte)."""
    r1 = [[m1[0], m1[1], m1[2]], [m1[4], m1[5], m1[6]], [m1[8], m1[9], m1[10]]]
    r0 = [[m0[0], m0[1], m0[2]], [m0[4], m0[5], m0[6]], [m0[8], m0[9], m0[10]]]
    return [[sum(r1[i][k] * r0[j][k] for k in range(3)) for j in range(3)] for i in range(3)]


def _um_schwerpunkt(sid, w):
    """Setzt Zufallswerte w (Verschiebung des Schwerpunkts, Drehwinkel) so, dass um den Schwerpunkt des Scans gedreht
    wird. Drei Befehle: Nullstellung (Lage beim Import), nur Drehung (liefert die Drehmatrix), Endwerte.
    Liefert (ok, Meldung, (cx, cy, cz), (tx, ty, tz) der Transformation)."""
    tx, ty, tz, om, ph, ka = w
    ok, m = pf.try_run(_zeile(sid, (0.0,) * 6))
    if not ok:
        return False, m, None, None
    c0 = _schwerpunkt(sid)
    if c0 is None:
        return False, "Scan ohne Punkte: Schwerpunkt unbekannt.", None, None
    m0 = _mat(sid)
    cb = _anwenden(m0, c0)                       # Schwerpunkt in Projektkoordinaten bei Nullstellung
    ok, m = pf.try_run(_zeile(sid, (0.0, 0.0, 0.0, om, ph, ka)))
    if not ok:
        return False, m, None, None
    r = _drehanteil(_mat(sid), m0)
    rc = [sum(r[i][k] * cb[k] for k in range(3)) for i in range(3)]
    t = (cb[0] - rc[0] + tx, cb[1] - rc[1] + ty, cb[2] - rc[2] + tz)
    ok, m = pf.try_run(_zeile(sid, t + (om, ph, ka)))
    return ok, m, tuple(cb), t


def _relativ(sid, w):
    """Stoerung w zusaetzlich zur jetzigen Lage, Drehung um den Schwerpunkt (Projektkoordinaten). Liefert (ok, Meldung, Schwerpunkt, t)."""
    tx, ty, tz, om, ph, ka = w
    c0 = _schwerpunkt(sid)
    if c0 is None:
        return False, "Scan ohne Punkte: Schwerpunkt unbekannt.", None, None
    cb = _anwenden(_mat(sid), c0)
    ok, m = pf.try_run("register.delta scan=%s tx=%.6f ty=%.6f tz=%.6f omega=%.6f phi=%.6f kappa=%.6f unit=grad cx=%.6f cy=%.6f cz=%.6f"
                       % (sid, tx, ty, tz, om, ph, ka, cb[0], cb[1], cb[2]))
    return ok, m, tuple(cb), (tx, ty, tz)


def ausfuehren(max_cm, max_grad, nur_xy=False, nur_kappa=False, seed=None, zuruecksetzen=False, protokoll=print, scan_ids=None,
              um_schwerpunkt=True, relativ=True):
    """Setzt die Transformation der gewaehlten Scans (scan_ids, None = alle), jeden einzeln. Liefert (gesetzt, uebersprungen)."""
    if seed is not None:
        random.seed(seed)
    scans = pf.scans()
    if scan_ids is not None:
        scans = [s for s in scans if s["id"] in set(scan_ids)]
    if not scans:
        protokoll("Keine Scans gewaehlt oder im Projekt.")
        return 0, []
    gesetzt = 0
    uebersprungen = []
    zeilen = []
    # Alles in EINEM Rueckgaengig-Schritt: ein Strg+Z stellt die Lage aller Scans wieder her.
    # (Aeltere PointForge-Staende ohne pf.undo_group: dann ein Schritt je Scan.)
    gruppe = pf.undo_group("Zufallsstörung zurücksetzen" if zuruecksetzen else "Zufallsstörung der Scans") \
        if hasattr(pf, "undo_group") else _KeinBlock()
    with gruppe:
        for s in scans:
            sid = s["id"]
            w = (0.0,) * 6 if zuruecksetzen else zufallswerte(max_cm, max_grad, nur_xy, nur_kappa)
            sp = par = None
            if relativ and not zuruecksetzen:
                ok, meldung, sp, par = _relativ(sid, w)
            elif zuruecksetzen or not um_schwerpunkt:
                ok, meldung = pf.try_run(_zeile(sid, w))
            else:
                ok, meldung, sp, par = _um_schwerpunkt(sid, w)
            if ok:
                gesetzt += 1
                zeilen.append([sid, s.get("name", "")] + ["%.6f" % x for x in w]
                              + (["%.4f" % x for x in sp] + ["%.6f" % x for x in par] if sp else [""] * 6))
            else:
                uebersprungen.append((sid, str(meldung).strip().splitlines()[0] if meldung else "unbekannter Fehler"))
    if zeilen and not zuruecksetzen:
        pfad = _csv_pfad()
        try:
            with open(pfad, "w", newline="", encoding="utf-8") as f:
                cw = csv.writer(f, delimiter=";")
                cw.writerow(["scan", "name", "tx_m", "ty_m", "tz_m", "omega_grad", "phi_grad", "kappa_grad",
                             "schwerpunkt_x", "schwerpunkt_y", "schwerpunkt_z", "param_tx", "param_ty", "param_tz"])
                cw.writerows(zeilen)
            protokoll("Verwendete Werte gespeichert: %s" % pfad)
        except OSError as e:
            protokoll("Werte konnten nicht gespeichert werden: %s" % e)
    protokoll("Mit Strg+Z lässt sich das in einem Schritt rückgängig machen." if gesetzt else "")
    protokoll("%s: %d Scans, %d uebersprungen." % ("Zurueckgesetzt" if zuruecksetzen else "Gestoert", gesetzt, len(uebersprungen)))
    for sid, m in uebersprungen:
        protokoll("  uebersprungen %s: %s" % (sid, m))
    return gesetzt, uebersprungen


def _fenster():
    """Zeigt das Eingabefenster. Liefert dict mit den Werten und 'aktion' ('start', 'reset') oder None bei Abbruch."""
    import tkinter as tk
    from tkinter import ttk

    e = EINSTELLUNGEN
    ergebnis = {}
    root = tk.Tk()
    root.title("PointForge: Zufallsstörung der Scans")
    root.resizable(False, False)
    try:
        root.attributes("-topmost", True)
    except Exception:
        pass
    frm = ttk.Frame(root, padding=12)
    frm.grid()

    v_cm = tk.StringVar(value=str(e["max_cm"]))
    v_gr = tk.StringVar(value=str(e["max_grad"]))
    v_seed = tk.StringVar(value="" if e["seed"] is None else str(e["seed"]))
    v_xy = tk.BooleanVar(value=bool(e["nur_xy"]))
    v_ka = tk.BooleanVar(value=bool(e["nur_kappa"]))
    v_sp = tk.BooleanVar(value=bool(e.get("um_schwerpunkt", True)))
    v_rel = tk.BooleanVar(value=bool(e.get("relativ", True)))
    meldung = tk.StringVar(value="")
    alle = pf.scans()
    vorgabe = e.get("scans")

    ttk.Label(frm, text="Größte Verschiebung je Scan (cm):").grid(row=0, column=0, sticky="w", pady=3)
    ttk.Entry(frm, textvariable=v_cm, width=10).grid(row=0, column=1, padx=(8, 0))
    ttk.Label(frm, text="Größte Drehung je Scan (Grad):").grid(row=1, column=0, sticky="w", pady=3)
    ttk.Entry(frm, textvariable=v_gr, width=10).grid(row=1, column=1, padx=(8, 0))
    ttk.Label(frm, text="Startwert (leer = zufällig):").grid(row=2, column=0, sticky="w", pady=3)
    ttk.Entry(frm, textvariable=v_seed, width=10).grid(row=2, column=1, padx=(8, 0))
    ttk.Checkbutton(frm, text="Keine Verschiebung in Z", variable=v_xy).grid(row=3, column=0, columnspan=2, sticky="w")
    ttk.Checkbutton(frm, text="Nur Drehung um Z (keine Neigung)", variable=v_ka).grid(row=4, column=0, columnspan=2, sticky="w")
    opt = ttk.Frame(frm)
    opt.grid(row=5, column=0, columnspan=2, sticky="w")
    ttk.Checkbutton(opt, text="Zur jetzigen Lage hinzufügen (Registrierung und Schnitte bleiben)", variable=v_rel).grid(row=0, column=0, sticky="w")
    ttk.Checkbutton(opt, text="Um den Schwerpunkt des Scans drehen (nur ohne obigen Haken)", variable=v_sp).grid(row=1, column=0, sticky="w")
    ttk.Label(frm, text="Scans (nur markierte werden gestört):").grid(row=6, column=0, columnspan=2, sticky="w", pady=(8, 2))
    lf = ttk.Frame(frm)
    lf.grid(row=7, column=0, columnspan=2, sticky="we")
    lb = tk.Listbox(lf, selectmode="extended", height=min(12, max(4, len(alle))), width=46, exportselection=False)
    sb = ttk.Scrollbar(lf, orient="vertical", command=lb.yview)
    lb.configure(yscrollcommand=sb.set)
    lb.grid(row=0, column=0)
    sb.grid(row=0, column=1, sticky="ns")
    for i, sc in enumerate(alle):
        lb.insert("end", "%s   %s" % (sc["id"], sc.get("name", "")))
        if vorgabe is None or sc["id"] in vorgabe:
            lb.selection_set(i)
    lk = ttk.Frame(frm)
    lk.grid(row=8, column=0, columnspan=2, sticky="w", pady=(2, 0))
    ttk.Button(lk, text="Alle", command=lambda: lb.selection_set(0, "end")).grid(row=0, column=0, padx=(0, 4))
    ttk.Button(lk, text="Keine", command=lambda: lb.selection_clear(0, "end")).grid(row=0, column=1)
    ttk.Label(frm, text="Ohne den Haken oben ersetzt die Störung die vorhandene Registrierung (Lage beim Import).", foreground="#a00").grid(
        row=9, column=0, columnspan=2, sticky="w", pady=(8, 0))
    ttk.Label(frm, textvariable=meldung, foreground="#a00").grid(row=10, column=0, columnspan=2, sticky="w")

    def lesen():
        try:
            cm = float(v_cm.get().replace(",", "."))
            gr = float(v_gr.get().replace(",", "."))
            if cm < 0 or gr < 0:
                raise ValueError
            seed = v_seed.get().strip()
            ids = [alle[i]["id"] for i in lb.curselection()]
            if not ids:
                meldung.set("Bitte mindestens einen Scan markieren.")
                return None
            return {"max_cm": cm, "max_grad": gr, "nur_xy": v_xy.get(), "nur_kappa": v_ka.get(), "um_schwerpunkt": v_sp.get(), "relativ": v_rel.get(),
                    "seed": int(seed) if seed else None, "scans": ids}
        except ValueError:
            meldung.set("Bitte gültige, nicht negative Zahlen eingeben.")
            return None

    def start():
        w = lesen()
        if w:
            w["aktion"] = "start"
            ergebnis.update(w)
            root.destroy()

    def reset():
        ids = [alle[i]["id"] for i in lb.curselection()]
        if not ids:
            meldung.set("Bitte mindestens einen Scan markieren.")
            return
        ergebnis.update({"aktion": "reset", "max_cm": 0.0, "max_grad": 0.0, "nur_xy": False, "nur_kappa": False, "um_schwerpunkt": True, "relativ": False, "seed": None,
                         "scans": ids})
        root.destroy()

    knoepfe = ttk.Frame(frm)
    knoepfe.grid(row=11, column=0, columnspan=2, pady=(12, 0), sticky="e")
    ttk.Button(knoepfe, text="Stören", command=start).grid(row=0, column=0, padx=4)
    ttk.Button(knoepfe, text="Zurücksetzen (alle 0)", command=reset).grid(row=0, column=1, padx=4)
    ttk.Button(knoepfe, text="Abbrechen", command=root.destroy).grid(row=0, column=2, padx=4)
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
        w = dict(EINSTELLUNGEN, aktion="start")
    if not w:
        protokoll("Abgebrochen.")
        return
    ausfuehren(w["max_cm"], w["max_grad"], w["nur_xy"], w["nur_kappa"], w["seed"],
               zuruecksetzen=(w["aktion"] == "reset"), protokoll=protokoll, scan_ids=w.get("scans"), um_schwerpunkt=w.get("um_schwerpunkt", True),
               relativ=w.get("relativ", True))


if __name__ == "__main__":
    main()
