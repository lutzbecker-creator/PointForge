// Python.h zuerst: es muss vor allen anderen Headern stehen. Unter MSVC im Debug-Build wuerde es sonst python3xx_d.lib
// verlangen, das es in normalen Python-Installationen nicht gibt; deshalb wird _DEBUG nur fuer diesen Include aufgehoben.
#define PY_SSIZE_T_CLEAN
#if defined(_MSC_VER) && defined(_DEBUG)
#  undef _DEBUG
#  include <Python.h>
#  define _DEBUG 1
#else
#  include <Python.h>
#endif

#include "PyBridge.h"

#include <exception>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

namespace pfpy {

namespace {

Host*     g_host = nullptr;
bool      g_init = false;
PyObject* g_runCode = nullptr;
PyObject* g_runFile = nullptr;
int       g_depth = 0;

// Python-Teil des Moduls. Wird im Namensraum des Moduls "pointforge" ausgefuehrt; die mit _ beginnenden C-Funktionen
// sind vorher dort eingetragen.
const char* kBootstrap = R"PYBOOT(
import sys, os, traceback

class CommandError(RuntimeError):
    """Ein PointForge-Befehl wurde abgelehnt oder ist fehlgeschlagen."""

def run(line):
    """Fuehrt eine Zeile der Befehlszeile aus, z. B. run('register.transform scan=D0001 tx=1.5'). Wirft CommandError."""
    err = _run_line(str(line))
    if err:
        raise CommandError(err)

def try_run(line):
    """Wie run, wirft aber nicht: liefert (ok, Meldung)."""
    err = _run_line(str(line))
    return (not err, err)

def run_many(lines):
    for l in lines:
        s = str(l).strip()
        if s and not s.startswith('#'):
            run(s)

def log(*args):
    """Schreibt eine Zeile ins Protokoll der Befehlszeile."""
    _write(" ".join(str(a) for a in args))

class undo_group:
    """Fasst alle Aenderungen im with-Block zu EINEM Rueckgaengig-Schritt zusammen (Strg+Z macht dann alles auf einmal
    rueckgaengig):  with pf.undo_group("Zufallsstoerung"): ...
    subsystem: "registration" (Standard). Innerhalb des Blocks werden nur Aenderungen dieses Teilsystems aufgezeichnet."""
    def __init__(self, text, subsystem="registration"):
        self.text, self.subsystem, self.active = str(text), str(subsystem), False
    def __enter__(self):
        self.active = bool(_undo_begin(self.subsystem, self.text))
        return self
    def __exit__(self, *exc):
        if self.active:
            _undo_end()
        return False

def catalog():
    """Befehlskatalog (Befehle mit Parametern) als Text."""
    return _catalog()

def scans():
    """Liste der Scans: id, name, format, file, points, visible, resident, station, selected (im Viewer/Projektbrowser gewaehlt)."""
    return _scans()

def stations():
    """Liste der Standpunkte: id, name, position (x, y, z) oder None, visible, scans."""
    return _stations()

def targets():
    """Liste der Ziele (Zielmarken): id, number (Punktnummer), station, scan, template, local (x, y, z im Scan),
    world (x, y, z mit der Registrierung des Scans), score, by_points, by_camera, manual, visible, deviation, range."""
    return _targets()

def matrix(scan):
    """Wirksame 4x4-Matrix des Scans (Registrierung) als NumPy-Array."""
    import numpy as np
    return np.array(_matrix(str(scan))).reshape(4, 4)

def iter_chunks(scan):
    """Liefert die Punkte eines Scans blockweise als (xyz_bytes, origin, rgb_bytes|None, intensity_bytes|None)."""
    n = _chunk_count(str(scan))
    for i in range(n):
        yield _chunk(str(scan), i)

def points(scan, color=False, intensity=False, registered=True):
    """Alle Punkte eines Scans als NumPy-Array (N x 3, float64, Originalkoordinaten).
    registered=True wendet die Registrierung an. color=True gibt zusaetzlich RGB (N x 3, uint8) zurueck,
    intensity=True zusaetzlich die Intensitaet (N,). Mehrere Zusaetze kommen als Tupel in dieser Reihenfolge."""
    try:
        import numpy as np
    except ImportError:
        raise ImportError("Fuer points() wird NumPy gebraucht (pip install numpy in der Python-Installation von PointForge).")
    P, C, I = [], [], []
    for xyz, origin, rgb, inten in iter_chunks(scan):
        a = np.frombuffer(xyz, dtype=np.float32).reshape(-1, 3).astype(np.float64)
        a += np.asarray(origin, dtype=np.float64)
        P.append(a)
        if color:
            C.append(np.frombuffer(rgb, dtype=np.uint8).reshape(-1, 3).copy() if rgb is not None else np.zeros((len(a), 3), np.uint8))
        if intensity:
            I.append(np.frombuffer(inten, dtype=np.float32).copy() if inten is not None else np.zeros(len(a), np.float32))
    pts = np.concatenate(P) if P else np.empty((0, 3))
    if registered and len(pts):
        m = matrix(scan)
        pts = pts @ m[:3, :3].T + m[:3, 3]
    out = [pts]
    if color:
        out.append(np.concatenate(C) if C else np.empty((0, 3), np.uint8))
    if intensity:
        out.append(np.concatenate(I) if I else np.empty(0, np.float32))
    return out[0] if len(out) == 1 else tuple(out)

class _Out:
    def __init__(self):
        self._buf = ""
    def write(self, s):
        s = str(s)
        self._buf += s
        while "\n" in self._buf:
            line, self._buf = self._buf.split("\n", 1)
            _write(line)
        return len(s)
    def flush(self):
        if self._buf:
            _write(self._buf)
            self._buf = ""
    def isatty(self):
        return False

sys.stdout = _Out()
sys.stderr = _Out()

_pf = sys.modules[__name__]
_ns = {"__name__": "__main__", "__builtins__": __builtins__, "pf": _pf, "pointforge": _pf}

def _fmt_exc():
    et, ev, tb = sys.exc_info()
    if tb is not None:
        tb = tb.tb_next          # eigene Zeile (_run_code) weglassen
    return "".join(traceback.format_exception(et, ev, tb)).rstrip()

def _flush():
    for s in (sys.stdout, sys.stderr):
        try:
            s.flush()
        except Exception:
            pass

def _run_code(code):
    try:
        try:
            c = compile(code, "<py>", "eval")
        except SyntaxError:
            c = None
        if c is not None:
            r = eval(c, _ns)
            out = ""
            if r is not None:
                _ns["_"] = r
                out = repr(r)
        else:
            exec(compile(code, "<py>", "exec"), _ns)
            out = ""
        _flush()
        return (True, out)
    except SystemExit:
        _flush()
        return (False, "Das Skript hat exit() aufgerufen.")
    except BaseException:
        _flush()
        return (False, _fmt_exc())

def _run_file(path):
    d = os.path.dirname(os.path.abspath(path))
    sys.path.insert(0, d)
    try:
        with open(path, "r", encoding="utf-8-sig") as f:
            src = f.read()
        ns = {"__name__": "__main__", "__file__": path, "__builtins__": __builtins__, "pf": _pf, "pointforge": _pf}
        exec(compile(src, path, "exec"), ns)
        _flush()
        return (True, "")
    except SystemExit:
        _flush()
        return (False, "Das Skript hat exit() aufgerufen.")
    except BaseException:
        _flush()
        return (False, _fmt_exc())
    finally:
        try:
            sys.path.remove(d)
        except ValueError:
            pass
)PYBOOT";

PyObject* U(const std::string& s)
{
    return PyUnicode_DecodeUTF8(s.data(), static_cast<Py_ssize_t>(s.size()), "replace");
}

PyObject* B(bool v) { return PyBool_FromLong(v ? 1 : 0); }

// Faengt C++-Ausnahmen des Hosts ab und macht Python-Ausnahmen daraus.
template <class F>
PyObject* guarded(F&& f)
{
    if (!g_host) {
        PyErr_SetString(PyExc_RuntimeError, "PointForge ist nicht verbunden.");
        return nullptr;
    }
    try {
        return f();
    } catch (const std::exception& e) {
        PyErr_SetString(PyExc_RuntimeError, e.what());
    } catch (...) {
        PyErr_SetString(PyExc_RuntimeError, "Unbekannter Fehler in PointForge.");
    }
    return nullptr;
}

PyObject* fnRunLine(PyObject*, PyObject* args)
{
    const char* s = nullptr;
    if (!PyArg_ParseTuple(args, "s", &s))
        return nullptr;
    return guarded([&] { return U(g_host->run(s)); });
}

PyObject* fnWrite(PyObject*, PyObject* args)
{
    const char* s = nullptr;
    if (!PyArg_ParseTuple(args, "s", &s))
        return nullptr;
    return guarded([&] { g_host->log(s); Py_RETURN_NONE; });
}

PyObject* fnCatalog(PyObject*, PyObject*)
{
    return guarded([&] { return U(g_host->catalog()); });
}

PyObject* fnScans(PyObject*, PyObject*)
{
    return guarded([&]() -> PyObject* {
        const std::vector<ScanInfo> v = g_host->scans();
        PyObject* list = PyList_New(static_cast<Py_ssize_t>(v.size()));
        if (!list)
            return nullptr;
        for (size_t i = 0; i < v.size(); ++i) {
            const ScanInfo& s = v[i];
            PyObject* d = Py_BuildValue("{s:N,s:N,s:N,s:N,s:N,s:L,s:N,s:N,s:N}", "id", U(s.id), "name", U(s.name), "format", U(s.format),
                                        "file", U(s.file), "station", U(s.station), "points", s.points, "visible", B(s.visible),
                                        "resident", B(s.resident), "selected", B(s.selected));
            if (!d) {
                Py_DECREF(list);
                return nullptr;
            }
            PyList_SET_ITEM(list, static_cast<Py_ssize_t>(i), d);
        }
        return list;
    });
}

PyObject* fnTargets(PyObject*, PyObject*)
{
    return guarded([&]() -> PyObject* {
        const std::vector<TargetInfo> v = g_host->targets();
        PyObject* list = PyList_New(static_cast<Py_ssize_t>(v.size()));
        if (!list)
            return nullptr;
        for (size_t i = 0; i < v.size(); ++i) {
            const TargetInfo& t = v[i];
            PyObject* d = Py_BuildValue("{s:N,s:N,s:N,s:N,s:N,s:(ddd),s:(ddd),s:d,s:N,s:N,s:N,s:N,s:d,s:d}", "id", U(t.id), "number", U(t.number),
                                        "station", U(t.station), "scan", U(t.scan), "template", U(t.templateId), "local", t.local[0], t.local[1],
                                        t.local[2], "world", t.world[0], t.world[1], t.world[2], "score", t.score, "by_points", B(t.byPoints),
                                        "by_camera", B(t.byCamera), "manual", B(t.manual), "visible", B(t.visible), "deviation", t.deviation,
                                        "range", t.range);
            if (!d) {
                Py_DECREF(list);
                return nullptr;
            }
            PyList_SET_ITEM(list, static_cast<Py_ssize_t>(i), d);
        }
        return list;
    });
}

PyObject* fnStations(PyObject*, PyObject*)
{
    return guarded([&]() -> PyObject* {
        const std::vector<StationInfo> v = g_host->stations();
        PyObject* list = PyList_New(static_cast<Py_ssize_t>(v.size()));
        if (!list)
            return nullptr;
        for (size_t i = 0; i < v.size(); ++i) {
            const StationInfo& s = v[i];
            PyObject* pos = s.hasPosition ? Py_BuildValue("(ddd)", s.x, s.y, s.z) : Py_NewRef(Py_None);
            PyObject* scans = PyList_New(static_cast<Py_ssize_t>(s.scans.size()));
            if (!pos || !scans) {
                Py_XDECREF(pos);
                Py_XDECREF(scans);
                Py_DECREF(list);
                return nullptr;
            }
            for (size_t k = 0; k < s.scans.size(); ++k)
                PyList_SET_ITEM(scans, static_cast<Py_ssize_t>(k), U(s.scans[k]));
            PyObject* d = Py_BuildValue("{s:N,s:N,s:N,s:N,s:N}", "id", U(s.id), "name", U(s.name), "position", pos,
                                        "visible", B(s.visible), "scans", scans);
            if (!d) {
                Py_DECREF(list);
                return nullptr;
            }
            PyList_SET_ITEM(list, static_cast<Py_ssize_t>(i), d);
        }
        return list;
    });
}

PyObject* fnChunkCount(PyObject*, PyObject* args)
{
    const char* id = nullptr;
    if (!PyArg_ParseTuple(args, "s", &id))
        return nullptr;
    return guarded([&]() -> PyObject* {
        std::string err;
        const long long n = g_host->chunkCount(id, &err);
        if (n < 0) {
            PyErr_SetString(PyExc_KeyError, err.empty() ? "Scan unbekannt" : err.c_str());
            return nullptr;
        }
        return PyLong_FromLongLong(n);
    });
}

PyObject* fnChunk(PyObject*, PyObject* args)
{
    const char* id = nullptr;
    Py_ssize_t index = 0;
    if (!PyArg_ParseTuple(args, "sn", &id, &index))
        return nullptr;
    return guarded([&]() -> PyObject* {
        ChunkView c;
        std::string err;
        if (index < 0 || !g_host->chunk(id, static_cast<size_t>(index), c, &err)) {
            PyErr_SetString(PyExc_IndexError, err.empty() ? "Block unbekannt" : err.c_str());
            return nullptr;
        }
        const Py_ssize_t n = static_cast<Py_ssize_t>(c.count);
        PyObject* xyz = PyBytes_FromStringAndSize(reinterpret_cast<const char*>(c.xyz), n * 3 * static_cast<Py_ssize_t>(sizeof(float)));
        PyObject* origin = Py_BuildValue("(ddd)", c.origin[0], c.origin[1], c.origin[2]);
        PyObject* rgb = c.rgb ? PyBytes_FromStringAndSize(reinterpret_cast<const char*>(c.rgb), n * 3) : Py_NewRef(Py_None);
        PyObject* inten = c.intensity ? PyBytes_FromStringAndSize(reinterpret_cast<const char*>(c.intensity), n * static_cast<Py_ssize_t>(sizeof(float)))
                                      : Py_NewRef(Py_None);
        if (!xyz || !origin || !rgb || !inten) {
            Py_XDECREF(xyz); Py_XDECREF(origin); Py_XDECREF(rgb); Py_XDECREF(inten);
            return nullptr;
        }
        return Py_BuildValue("(NNNN)", xyz, origin, rgb, inten);
    });
}

PyObject* fnMatrix(PyObject*, PyObject* args)
{
    const char* id = nullptr;
    if (!PyArg_ParseTuple(args, "s", &id))
        return nullptr;
    return guarded([&]() -> PyObject* {
        double m[16];
        if (!g_host->matrix(id, m)) {
            PyErr_SetString(PyExc_KeyError, "Scan unbekannt");
            return nullptr;
        }
        PyObject* t = PyTuple_New(16);
        if (!t)
            return nullptr;
        for (int i = 0; i < 16; ++i)
            PyTuple_SET_ITEM(t, i, PyFloat_FromDouble(m[i]));
        return t;
    });
}

PyObject* fnUndoBegin(PyObject*, PyObject* args)
{
    const char* sub = nullptr;
    const char* text = nullptr;
    if (!PyArg_ParseTuple(args, "ss", &sub, &text))
        return nullptr;
    return guarded([&] { return B(g_host->undoBegin(sub, text)); });
}

PyObject* fnUndoEnd(PyObject*, PyObject*)
{
    return guarded([&] { g_host->undoEnd(); Py_RETURN_NONE; });
}

PyMethodDef kMethods[] = {
    {"_undo_begin", fnUndoBegin, METH_VARARGS, nullptr},
    {"_undo_end", fnUndoEnd, METH_NOARGS, nullptr},
    {"_run_line", fnRunLine, METH_VARARGS, nullptr},
    {"_write", fnWrite, METH_VARARGS, nullptr},
    {"_catalog", fnCatalog, METH_NOARGS, nullptr},
    {"_scans", fnScans, METH_NOARGS, nullptr},
    {"_stations", fnStations, METH_NOARGS, nullptr},
    {"_targets", fnTargets, METH_NOARGS, nullptr},
    {"_chunk_count", fnChunkCount, METH_VARARGS, nullptr},
    {"_chunk", fnChunk, METH_VARARGS, nullptr},
    {"_matrix", fnMatrix, METH_VARARGS, nullptr},
    {nullptr, nullptr, 0, nullptr}};

PyModuleDef kModule = {PyModuleDef_HEAD_INIT, "pointforge",
                       "Zugriff auf PointForge: Befehle ausfuehren, Scans, Standpunkte und Punkte lesen.", -1, kMethods,
                       nullptr, nullptr, nullptr, nullptr};

PyObject* initModule() { return PyModule_Create(&kModule); }

std::string takeError(const char* fallback)
{
    std::string msg = fallback;
    if (PyErr_Occurred()) {
#if PY_VERSION_HEX >= 0x030C0000
        PyObject* v = PyErr_GetRaisedException();      // ab Python 3.12 (PyErr_Fetch ist dort veraltet)
        if (v) {
            if (PyObject* s = PyObject_Str(v)) {
                if (const char* c = PyUnicode_AsUTF8(s))
                    msg = std::string(fallback) + ": " + c;
                Py_DECREF(s);
            }
            Py_DECREF(v);
        }
#else
        PyObject *t = nullptr, *v = nullptr, *tb = nullptr;
        PyErr_Fetch(&t, &v, &tb);
        if (v) {
            if (PyObject* s = PyObject_Str(v)) {
                if (const char* c = PyUnicode_AsUTF8(s))
                    msg = std::string(fallback) + ": " + c;
                Py_DECREF(s);
            }
        }
        Py_XDECREF(t); Py_XDECREF(v); Py_XDECREF(tb);
#endif
        PyErr_Clear();
    }
    return msg;
}

bool callRunner(PyObject* fn, const std::string& arg, std::string* output)
{
    std::string dummy;
    std::string& out = output ? *output : dummy;
    if (!g_init) {
        out = "Python ist nicht gestartet.";
        return false;
    }
    if (g_depth >= 4) {
        out = "Python-Aufrufe sind zu tief ineinander verschachtelt.";
        return false;
    }
    ++g_depth;
    PyObject* r = PyObject_CallFunction(fn, "s", arg.c_str());
    --g_depth;
    if (!r) {
        out = takeError("Interner Fehler in Python");
        return false;
    }
    PyObject* okObj = nullptr;
    PyObject* txt = nullptr;
    bool ok = false;
    if (PyArg_ParseTuple(r, "OO", &okObj, &txt)) {
        ok = PyObject_IsTrue(okObj) == 1;
        const char* c = PyUnicode_AsUTF8(txt);
        out = c ? c : "";
    } else {
        out = takeError("Interner Fehler in Python");
    }
    Py_DECREF(r);
    return ok;
}

}  // namespace

bool initialize(Host* host, const std::string& pythonHome, std::string* error)
{
    if (g_init)
        return true;
    auto fail = [error](const std::string& m) {
        if (error)
            *error = m;
        return false;
    };
    g_host = host;
    if (PyImport_AppendInittab("pointforge", &initModule) == -1)
        return fail("Das Modul pointforge konnte nicht angemeldet werden.");

    PyConfig config;
    PyConfig_InitPythonConfig(&config);
    config.parse_argv = 0;
    config.install_signal_handlers = 0;
    PyStatus st = PyStatus_Ok();
    if (!pythonHome.empty()) {
#ifdef _WIN32
        const int n = MultiByteToWideChar(CP_UTF8, 0, pythonHome.c_str(), -1, nullptr, 0);
        std::wstring w(static_cast<size_t>(n > 0 ? n : 1), L'\0');
        if (n > 0)
            MultiByteToWideChar(CP_UTF8, 0, pythonHome.c_str(), -1, w.data(), n);
        st = PyConfig_SetString(&config, &config.home, w.c_str());
#else
        st = PyConfig_SetBytesString(&config, &config.home, pythonHome.c_str());
#endif
    }
    if (!PyStatus_Exception(st))
        st = Py_InitializeFromConfig(&config);
    PyConfig_Clear(&config);
    if (PyStatus_Exception(st))
        return fail(std::string("Python konnte nicht gestartet werden: ") + (st.err_msg ? st.err_msg : "unbekannter Fehler")
                    + " (Python-Ordner in den Optionen prüfen)");

    PyObject* mod = PyImport_ImportModule("pointforge");
    if (!mod) {
        fail(takeError("pointforge"));
        Py_FinalizeEx();
        return false;
    }
    PyObject* dict = PyModule_GetDict(mod);   // geliehen
    PyObject* r = PyRun_String(kBootstrap, Py_file_input, dict, dict);
    if (!r) {
        fail(takeError("Start des Moduls pointforge"));
        Py_DECREF(mod);
        Py_FinalizeEx();
        return false;
    }
    Py_DECREF(r);
    g_runCode = Py_XNewRef(PyDict_GetItemString(dict, "_run_code"));
    g_runFile = Py_XNewRef(PyDict_GetItemString(dict, "_run_file"));
    Py_DECREF(mod);
    if (!g_runCode || !g_runFile) {
        fail("Start des Moduls pointforge unvollständig.");
        Py_FinalizeEx();
        return false;
    }
    g_init = true;
    return true;
}

bool isInitialized() { return g_init; }

void shutdown()
{
    if (!g_init)
        return;
    Py_CLEAR(g_runCode);
    Py_CLEAR(g_runFile);
    Py_FinalizeEx();
    g_init = false;
    g_host = nullptr;
}

std::string version() { return g_init ? std::string(Py_GetVersion()) : std::string(); }

bool runCode(const std::string& code, std::string* output) { return callRunner(g_runCode, code, output); }
bool runFile(const std::string& path, std::string* output) { return callRunner(g_runFile, path, output); }

}  // namespace pfpy
