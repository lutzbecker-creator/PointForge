#include <algorithm>
#include <pc/core/ApplicationContext.h>
#include <pc/core/Translation.h>
#include <pc/core/PerfLog.h>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

namespace pc::core {

namespace {
QString displayNameOf(const PointCloudDataset& ds)
{
    if (!ds.displayName.isEmpty())
        return ds.displayName;
    const QString base = QFileInfo(ds.sourceFile).completeBaseName();
    return base.isEmpty() ? ds.datasetId : base;
}
}  // namespace

ApplicationContext::ApplicationContext() : m_registration(m_transforms)
{
    // Kategorien des Optionen-Fensters, die spaeter Einstellungen bekommen. Module melden ihre eigenen
    // Einstellungen selbst an (SettingsRegistry::add); hier stehen nur die angekuendigten Bereiche.
    m_settings.addCategory(QStringLiteral("Allgemein"),
                           QStringLiteral("Sprache, Startverhalten, automatische Sicherung und Projektvorgaben."));
    m_settings.addCategory(QStringLiteral("Darstellung"),
                           QStringLiteral("Aussehen der 3D-Ansicht, Farben und Navigation."));
    m_settings.addCategory(QStringLiteral("Darstellung/Navigation"),
                           QStringLiteral("Maussteuerung, Zoomverhalten und Ansichtsvorgaben."));
    m_settings.addCategory(QStringLiteral("Import"),
                           QStringLiteral("Vorgaben je Dateiformat (E57, LAS, ASCII, PLY)."));
    m_settings.addCategory(QStringLiteral("Dateien"),
                           QStringLiteral("Ordner für Projekte, Zwischenspeicher und Sicherungen."));
    m_settings.addCategory(QStringLiteral("Registrierung"),
                           QStringLiteral("Transformationsparameter, Winkeleinheit, später ICP und Best-Fit."));
    m_settings.addCategory(QStringLiteral("Feature-Erkennung"),
                           QStringLiteral("Schwellwerte für Ebenen, Zylinder und Kanten."));
    m_settings.addCategory(QStringLiteral("Analyse"),
                           QStringLiteral("Messen, Profile, Schnitte und Volumen."));
    m_settings.addCategory(QStringLiteral("KI-Assistent"),
                           QStringLiteral("Anbieter, Datenfreigabe und Bestätigungsstufen."));

    {
        // Zusaetzliche Projektfenster: JSON-Liste [[Name, Basisknoten], ...]; "Projektbrowser" (alles) gibt es immer.
        // Im Optionen-Fenster wird dafuer eine Tabelle angezeigt (Sonderfall im Editor fuer diesen Schluessel).
        SettingDescriptor d;
        d.key = QStringLiteral("ui/projectWindows");
        d.category = QStringLiteral("Oberfläche/Projektfenster");
        d.title = QStringLiteral("Zusätzliche Projektfenster");
        d.tooltip = QStringLiteral("Weitere Projektbrowser, die nur den Teilbaum ab einem gewählten Basisknoten zeigen. "
                                   "Das Fenster „Projektbrowser“ mit dem ganzen Baum ist immer vorhanden.");
        d.type = SettingDescriptor::Type::Text;
        d.defaultValue = QStringLiteral("[]");
        d.needsRestart = false;
        d.order = 10;
        m_settings.add(d);
    }

    {
        // Leistungsprotokoll: Zeiten der Arbeitsschritte in eine Textdatei (siehe PerfLog.h)
        SettingDescriptor d;
        d.key = QStringLiteral("debug/perfLog");
        d.category = QStringLiteral("Entwicklung/Leistungsprotokoll");
        d.title = QStringLiteral("Leistungsprotokoll schreiben");
        d.tooltip = QStringLiteral("Schreibt die Dauer von Arbeitsschritten (Ansicht aufbauen, Schnitte, Projektbrowser, Eigenschaften) "
                                   "mit Arbeitsspeicherverbrauch in die Datei perf.log im Programmordner der Benutzerdaten. "
                                   "Dient der Fehlersuche bei sehr großen Projekten; im Normalbetrieb ausschalten.");
        d.type = SettingDescriptor::Type::Bool;
        d.defaultValue = false;
        d.order = 10;
        m_settings.add(d);
        d = {};
        d.key = QStringLiteral("debug/perfLogMinMs");
        d.category = QStringLiteral("Entwicklung/Leistungsprotokoll");
        d.title = QStringLiteral("Nur Schritte länger als");
        d.tooltip = QStringLiteral("Kürzere Schritte werden nicht protokolliert. 0 = alles.");
        d.type = SettingDescriptor::Type::Double;
        d.defaultValue = 20.0;
        d.minimum = 0.0; d.maximum = 10000.0; d.decimals = 0;
        d.unit = QStringLiteral("ms");
        d.order = 20;
        m_settings.add(d);
        QObject::connect(&m_settings, &SettingsRegistry::changed, &m_settings, [this](const QString& key) {
            if (key.startsWith(QStringLiteral("debug/perfLog")))
                applyPerfSettings();
        });
    }

    {
        SettingDescriptor d;
        d.key = QStringLiteral("registration/angleUnit");
        d.category = QStringLiteral("Registrierung");
        d.title = QStringLiteral("Winkeleinheit");
        d.tooltip = QStringLiteral("Einheit der Drehwinkel im Transformationsfenster. Gespeichert wird intern im Bogenmaß.");
        d.type = SettingDescriptor::Type::Choice;
        d.choices = {QStringLiteral("Gon (400 gon = Vollkreis)"), QStringLiteral("Grad")};
        d.defaultValue = 0;
        d.order = 10;
        m_settings.add(d);
    }

    {
        SettingDescriptor d;
        d.key = QStringLiteral("registration/reportSections");
        d.category = QStringLiteral("Registrierung");
        d.title = QStringLiteral("Schnitte in den Registrierungsbericht aufnehmen");
        d.tooltip = QStringLiteral("Der Bericht enthält zu jedem vorhandenen Schnitt ein Bild vorher und nachher, in dem sich zeigt, ob die Registrierung gepasst hat "
                                   "(doppelte Wände = Versatz). Die Bilder werden beim Anwenden berechnet und brauchen bei großen Projekten etwas Zeit.");
        d.type = SettingDescriptor::Type::Bool;
        d.defaultValue = true;
        d.order = 15;
        m_settings.add(d);
    }

    for (int kind = 0; kind < 2; ++kind) {
        SettingDescriptor d;
        d.key = kind == 0 ? QStringLiteral("sections/namePrefixH") : QStringLiteral("sections/namePrefixV");
        d.category = QStringLiteral("Schnitte");
        d.title = kind == 0 ? QStringLiteral("Vorgabename horizontaler Schnitte") : QStringLiteral("Vorgabename vertikaler Schnitte");
        d.tooltip = QStringLiteral("Beginn des Namens, den ein neuer Schnitt vorgeschlagen bekommt; es wird die nächste freie Nummer angehängt "
                                   "(z. B. „Horizontal-Schnitt-1“, „Horizontal-Schnitt-2“). Gilt für neue Schnitte, vorhandene behalten ihren Namen.");
        d.type = SettingDescriptor::Type::Text;
        d.defaultValue = kind == 0 ? QStringLiteral("Horizontal-Schnitt-") : QStringLiteral("Vertikal-Schnitt-");
        d.order = 1 + kind;
        m_settings.add(d);
    }

    {
        SettingDescriptor d;
        d.key = QStringLiteral("registration/gizmo");
        d.category = QStringLiteral("Registrierung");
        d.title = QStringLiteral("Gizmo zum Verschieben und Drehen anzeigen");
        d.tooltip = QStringLiteral("Zeigt am gewählten Scan ein Werkzeug mit Pfeilen (Verschieben in X, Y, Z) und Ringen "
                                   "(Drehen um X, Y, Z). Auch über Registrieren > Gizmo ein/aus.");
        d.type = SettingDescriptor::Type::Bool;
        d.defaultValue = false;
        d.order = 20;
        m_settings.add(d);
        SettingDescriptor sz;
        sz.key = QStringLiteral("registration/gizmoSize");
        sz.category = QStringLiteral("Registrierung");
        sz.title = QStringLiteral("Größe des Gizmos");
        sz.tooltip = QStringLiteral("Länge der Pfeile in Pixeln; das Gizmo behält beim Zoomen seine Größe auf dem Bildschirm.");
        sz.type = SettingDescriptor::Type::Int;
        sz.defaultValue = 110;
        sz.minimum = 50;
        sz.maximum = 400;
        sz.unit = QStringLiteral("px");
        sz.order = 21;
        m_settings.add(sz);
    }
    {   // Sprache der Oberflaeche: gilt nach einem Neustart (main installiert die Uebersetzung vor dem Aufbau der Fenster)
        const QList<LanguageInfo> langs = availableLanguages();
        SettingDescriptor d;
        d.key = QStringLiteral("app/language");
        d.category = QStringLiteral("Allgemein");
        d.title = QStringLiteral("Sprache");
        d.tooltip = QStringLiteral("Sprache der Oberfläche. Wirkt nach einem Neustart von PointForge. Weitere Sprachen: Übersetzungsdatei "
                                   "pointforge_<Code>.ts in den Ordner translations neben der EXE legen.");
        d.type = SettingDescriptor::Type::Choice;
        int index = 0;
        const QString saved = savedLanguageCode();
        for (int i = 0; i < langs.size(); ++i) {
            d.choices << langs[i].name;
            if (langs[i].code == saved)
                index = i;
        }
        d.defaultValue = index;
        d.needsRestart = true;
        d.order = 1;
        m_settings.add(d);
        // Auswahl als Sprachcode merken, damit der Start nicht von der Reihenfolge der Dateien abhaengt
        QObject::connect(&m_settings, &SettingsRegistry::changed, &m_settings, [this, langs](const QString& key) {
            if (key != QLatin1String("app/language"))
                return;
            const int i = m_settings.intValue(key);
            if (i >= 0 && i < langs.size())
                saveLanguageCode(langs[i].code);
        });
    }
    {
        SettingDescriptor d;
        d.key = QStringLiteral("ai/accessLevel");
        d.category = QStringLiteral("KI-Assistent");
        d.title = QStringLiteral("Zugriffsstufe der KI");
        d.tooltip = QStringLiteral("Wie weit die KI gehen darf. Jede Stufe schließt die davor ein. Funktionen: nur Programmbefehle. "
                                   "Daten: zusätzlich Standpunkte und Scan-Daten lesen. Punkte: zusätzlich einzelne Punkte "
                                   "lesen oder ändern. Skripte: zusätzlich eigenen Python-Code ausführen (sehr weitgehend).");
        d.type = SettingDescriptor::Type::Choice;
        d.choices = {QStringLiteral("Funktionen"), QStringLiteral("Daten (Standpunkte)"), QStringLiteral("Punkte"),
                     QStringLiteral("Skripte (Python)")};
        d.defaultValue = 0;
        d.order = 10;
        m_settings.add(d);
    }

    // Rueckgaengig/Wiederherstellen: Teilsysteme melden Schnappschuss und Wiederherstellung.
    m_data.setUndoStack(&m_undo);
    m_stations.setUndoStack(&m_undo);
    m_tree.setUndoStack(&m_undo);
    m_views.setUndoStack(&m_undo);
    m_registration.setUndoStack(&m_undo);
    m_undo.registerState<RegistrationManager::Snapshot>(
        QStringLiteral("registration"), [this] { return m_registration.snapshot(); },
        [this](const RegistrationManager::Snapshot& s) { m_registration.restoreSnapshot(s); });
    struct TreeState {
        std::vector<TreeNode> nodes;
        bool operator==(const TreeState&) const = default;
    };
    m_undo.registerState<TreeState>(
        QStringLiteral("tree"), [this] { return TreeState{m_tree.userNodes()}; },
        [this](const TreeState& s) { m_tree.restore(s.nodes, m_tree.counter()); });
    struct ViewState {
        std::vector<SavedView> views;
        std::vector<ViewGroup> groups;
        bool operator==(const ViewState&) const = default;
    };
    m_undo.registerState<ViewState>(
        QStringLiteral("views"), [this] { return ViewState{m_views.views(), m_views.groups()}; },
        [this](const ViewState& s) {
            const std::vector<QString> active = m_views.activeIds();
            m_views.restore(s.views, m_views.counter(), s.groups, m_views.groupCounter());
            std::vector<QString> still;
            for (const QString& id : active)
                if (m_views.view(id))
                    still.push_back(id);
            if (!still.empty()) {              // aktive Ansichten bleiben aktiv, soweit es sie noch gibt
                m_views.activate(still.front());
                if (still.size() > 1)
                    m_views.setActive(std::vector<QString>(still.begin() + 1, still.end()), true);
            }
        });
    struct VisState {
        std::vector<std::pair<QString, bool>> datasets, stations;
        bool operator==(const VisState&) const = default;
    };
    m_undo.registerState<VisState>(
        QStringLiteral("visibility"),
        [this] {
            VisState v;
            for (const auto& d : m_data.datasets()) v.datasets.emplace_back(d.datasetId, d.visible);
            for (const auto& s : m_stations.stations()) v.stations.emplace_back(s.internalId, s.visible);
            return v;
        },
        [this](const VisState& v) {
            for (const auto& [id, vis] : v.datasets) m_data.setVisible(id, vis);
            for (const auto& [id, vis] : v.stations) m_stations.setVisible(id, vis);
        });
    // Import, Loeschen und Laden aendern den Datenbestand: der Verlauf passt dann nicht mehr.
    QObject::connect(&m_data, &DataManager::datasetAdded, &m_undo, [this] { m_undo.clear(); });
    QObject::connect(&m_data, &DataManager::datasetRemoved, &m_undo, [this] { m_undo.clear(); });
    QObject::connect(&m_data, &DataManager::datasetsReset, &m_undo, [this] { m_undo.clear(); });

    // Registrierungen verschwinden mit ihrem Scan.
    QObject::connect(&m_data, &DataManager::datasetRemoved, &m_registration,
                     [this](const QString& id) { m_registration.forgetScan(id); });
    QObject::connect(&m_data, &DataManager::datasetsReset, &m_registration, [this] { m_registration.clear(); });
    // ... ebenso Transformation und Zuordnung zum Standpunkt.
    QObject::connect(&m_data, &DataManager::datasetRemoved, &m_stations, [this](const QString& id) { m_stations.removeScan(id); });
    QObject::connect(&m_data, &DataManager::datasetRemoved, &m_stations, [this](const QString& id) { m_transforms.remove(id); });

    // Datensaetze erscheinen automatisch im Projektbaum, egal welches Modul sie anlegt.
    QObject::connect(&m_data, &DataManager::datasetAdded, &m_tree, [this](const QString& id) {
        if (const PointCloudDataset* ds = m_data.dataset(id))
            m_tree.addObject(Category::PointCloud, id, displayNameOf(*ds));
    });
    QObject::connect(&m_data, &DataManager::datasetRemoved, &m_tree,
                     [this](const QString& id) { m_tree.removeObject(id); });
    // Umbenennen geschieht im Projektbaum (F2 im Projektbrowser): der Anzeigename des Datensatzes folgt, damit alle Fenster den neuen Namen zeigen.
    auto syncNames = [this] {
        for (const TreeNode& n : m_tree.nodes()) {
            if (n.kind != NodeKind::Object || n.category != Category::PointCloud || n.objectId.isEmpty())
                continue;
            const PointCloudDataset* ds = m_data.dataset(n.objectId);
            if (ds && ds->displayName != n.name)
                m_data.setDisplayName(n.objectId, n.name);
        }
    };
    QObject::connect(&m_tree, &ProjectTree::changed, &m_data, syncNames);
    QObject::connect(&m_data, &DataManager::datasetsReset, &m_tree, [this] {
        QStringList ids;
        for (const PointCloudDataset& ds : m_data.datasets())
            ids << ds.datasetId;
        m_tree.reconcilePointClouds(ids, [this](const QString& id) {
            const PointCloudDataset* ds = m_data.dataset(id);
            return ds ? displayNameOf(*ds) : id;
        });
    });
    QObject::connect(&m_data, &DataManager::datasetsReset, &m_data, syncNames);      // nach dem Abgleich des Baums (Reihenfolge der Verbindungen)
}

ApplicationContext::~ApplicationContext() = default;

void ApplicationContext::applyPerfSettings()
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dir.isEmpty())
        dir = QDir::tempPath();
    QDir().mkpath(dir);
    const bool on = m_settings.boolValue(QStringLiteral("debug/perfLog"));
    PerfLog::configure(on, m_settings.doubleValue(QStringLiteral("debug/perfLogMinMs")),
                       (dir + QStringLiteral("/perf.log")).toStdString());
}

QString ApplicationContext::perfLogPath() const { return QString::fromStdString(PerfLog::path()); }

}  // namespace pc::core

namespace pc::core {

CommandCaller ApplicationContext::aiCaller() const
{
    CommandCaller c;
    c.source = CommandSource::Ai;
    c.maxAccess = static_cast<AccessLevel>(std::clamp(m_settings.intValue(QStringLiteral("ai/accessLevel")), 0, 3));
    return c;
}

}  // namespace pc::core
