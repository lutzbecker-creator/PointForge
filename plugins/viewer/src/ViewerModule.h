#pragma once
#include <pc/core/ClipBox.h>
#include <pc/core/IApplicationModule.h>
#include <pc/core/Octree.h>
#include <pc/core/PointCloudChunk.h>
#include <QPointF>
#include <QPointer>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>
#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <vector>

namespace pc::render { class PointCloudView; }

// Auswahl fuer die Zielerkennung (siehe ViewerModule::detectTargets).
struct TargetDetectOptions {
    QString templateId;            // leer = erste Vorlage
    QStringList stationIds;        // leer = alle Standpunkte mit Scans
    bool usePoints = true;         // Weg 1: Reflektivitaetsbild der Scanpunkte
    bool useCamera = true;         // Weg 2: Kamerabild
    int width = 0;                 // Breite des berechneten Panoramas (0 = nach Punktzahl)
    int sensitivity = 1;           // 0 streng, 1 normal, 2 empfindlich
    bool showResult = true;        // Ergebnisfenster nach der Erkennung
    bool saveDebug = false;        // Zwischenbilder mit den Kandidaten speichern (Fehlersuche)
    bool persistStores = false;    // Intensitaets-/Entfernungsbilder fuers Projekt aufbereiten (Option pano/storeInProject)
};
struct PanoStoreCache;   // Zwischenspeicher der Intensitaets-/Entfernungsbilder aller Standpunkte (siehe ViewerModule.cpp)
struct PanoCache;      // Entfernungs- und Reflektivitaetsbild des gezeigten 360°-Standpunkts (siehe ViewerModule.cpp)
class QShortcut;
class QSlider;
class QCheckBox;
class QLabel;

// Zeigt die Punktwolken im Hauptfenster. Kleine Datensaetze liegen komplett im Speicher; grosse liegen als Octree
// auf der Platte, und die Ansicht laedt im Hintergrund nur die Knoten, die die Kamera gerade braucht (LOD).
class ViewerModule : public QObject, public pc::core::IApplicationModule {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PC_MODULE_IID FILE "../viewer.json")
    Q_INTERFACES(pc::core::IApplicationModule)
public:
    QString moduleId() const override    { return QStringLiteral("pc.viewer"); }
    QString displayName() const override { return QStringLiteral("3D-Viewer"); }
    bool initialize(pc::core::ApplicationContext& ctx) override;
    void registerCommands(pc::core::CommandRegistry& reg) override;
    void registerExtensions(pc::core::ExtensionRegistry& ext) override;
    void shutdown() override;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct LodSource {
        std::shared_ptr<pc::core::OctreeFile> file;
        std::array<double, 16> toScene{};   // Dateikoordinaten (float, relativ zum Dateiursprung) -> Szene
    };

    // Baut aus allen Datensaetzen eine Szene und zeigt sie an.
    void refresh(const QString& newDatasetId);
    // Fasst mehrere Signale desselben Ereignisdurchlaufs zu einem Neuaufbau zusammen.
    void scheduleRefresh(const QString& newDatasetId);

    // LOD: Auswahl und Zusammenbau laufen im Hintergrund, das Ergebnis kommt in den GUI-Thread zurueck.
    void requestLod(bool force);
    void startLodJob();
    void applySettings();
    void updateSelectionVolumes(bool rebuild);   // Punktauswahl (Welt) -> Einfaerbung im Viewer (Szene)
    bool pointWindowActive() const { return m_pointWindowActive; }
    bool classesNeeded() const;                 // Szene braucht Klassen (Farbmodus Klassen oder Klassen ausgeblendet)
    void setViewAxis(double x, double y, double z);
    void updateHorizon();
    void showEmptyScene();                               // Programmstart / leeres Projekt: Grundfläche mittig in der Ansicht
    void updateSpheres();
    void updateGizmo();                                // Gizmo zum Verschieben/Drehen der gewaehlten Scans
    QStringList selectedScanIds() const;
    void applyPointSize();
    void measureMemoryScene();
    void setBusy(bool on, const QString& text = {});   // Fortschrittshinweis in der Ansicht; sperrt nichts
    void updateBuildLabel();                           // Text mit Prozentangabe, jede Sekunde
    std::array<double, 6> worldToScene(const std::array<double, 6>& w) const;
    std::array<double, 6> sceneToWorld(const std::array<double, 6>& b) const;
    void onClipChanged();
    void startOverviewPreview();                                            // Vorschau des 3D-Auswahlfensters im Hintergrund berechnen
    void openClipOverview();                                                // 3D-Fenster zur Auswahl von Ausschnitten
    void setGridPreview(const std::vector<pc::core::ClipRegion>& tiles);   // tiles in Weltkoordinaten; leer = Vorschau beenden
    void onEditingChanged();
    double estimateSpacingPx() const;
    void reportPoints(size_t shown, size_t total, qlonglong nodes);
    void scheduleSpheres();
    void computePanoramaLayers(int stationIdx, quint64 seq);   // RGB-/Normalen-/Intensitaets-/Reflektivitaetsbild aus den Punkten (Hintergrund)
    void detectTargets(const TargetDetectOptions& options);   // Zielerkennung
    bool askTargetOptions(TargetDetectOptions& options);       // Auswahlfenster; false = abgebrochen
    // Ziele von Hand (Rechtsklick im 360°-Fenster)
    void addManualPoint(int stationIdx, double az, double el);
    void moveTargetTo(int stationIdx, const QString& targetId, double az, double el);   // Ziel im Bild verschoben                       // Passpunkt an einer Stelle des Bildes
    void detectInRegion(int stationIdx, const std::vector<QPointF>& corners);       // Ziel in einem aufgezogenen Bereich suchen
    void refreshPanoMarks();
    void refreshPanoStations();
    void showTargetPanorama(const QString& targetId);
    void enhancePanorama(const QString& stationId);
    void refreshPanoImage();
    void showTargetMenu(const QString& targetId, const QPoint& globalPos);                                                         // Ziele des Standpunkts im 360°-Fenster markieren
    void showTargetList(const QStringList& recentStations = {}, const QString& info = {});   // Tabelle der Zielpunkte (Nummern eintragen)
    void showPanorama(int stationIdx);               // 360-Grad-Fenster: Bild aus der Datei oder aus den Punkten berechnet

    std::map<QString, QPointer<QWidget>> m_sectionDocks;       // Fenster der Schnitte (Dock oder frei), je Schnittart: "kind0" waagerecht, "kind1" senkrecht (kuenftig "kind2" geneigt)
    QTimer m_secRefreshTimer;                                  // Schnittfenster nach Aenderung des Ausblendens neu fuellen
    void refreshSectionWindows();
    void updateSectionPlanes();
    std::array<double, 3> sectionColor(bool vertical, double bx, double by, double bz) const;
    void startCoordinatePick(bool threeD);                     // Koordinatensystem durch Picken erzeugen (Befehle cs.pick2d / cs.pick3d)
    void cancelCoordinatePick(bool announce);
    void coordinatePointPicked(double sx, double sy, double sz);   // Szenenkoordinaten
    QString createCoordinateSystemFromPoints(const std::vector<std::array<double, 3>>& worldPts, bool threeD, const QString& name, bool takeZ, QString* text);
    bool                                 m_csPicking = false;
    bool                                 m_csPick3D = false;
    std::vector<std::array<double, 3>>   m_csPickPts;           // Projektkoordinaten
    void updateAxes();                                          // Koordinatenkreuz des aktiven Koordinatensystems                                // Schnittebenen in der 3D-Ansicht aus ctx.sections()
    void createViewFromSection(const QString& id);              // Ausschnitt anlegen, der genau die Scheibe des Schnitts umfasst
    void fitSectionToView(const QString& id);                  // horizontale Ausdehnung des Schnitts an die angezeigten Punkte anpassen
    void showSection(const QString& id);                       // Schnittfenster oeffnen bzw. nach vorn holen
    void addSectionDialog();                                   // Befehl section.add: Hoehe und Breite abfragen
    QString defaultSectionName(int kind) const;               // Vorgabename aus den Optionen + naechste freie Nummer
    void addVerticalSectionDialog();                           // Befehl section.addvertical
    void manageSectionsDialog();                               // Befehl section.manage
    QString chooseSection(const QString& title);               // bei mehreren Schnitten auswaehlen lassen; leer = abgebrochen/keine
    bool m_secPlanesPending = false;               // Neuzeichnung der Schnittebenen ist eingeplant
    QPointer<QWidget>                    m_targetListDock;     // Dock oder freies Fenster mit der Zielpunkttabelle
    bool                                 m_gridPreview = false;   // Raster-Vorschau: ganze Wolke zeigen, Quader als Rahmen
    QPointer<QWidget>                    m_overviewShell;      // Dock (oder das Fenster selbst, falls nicht andockbar)
    QPointer<QWidget>                    m_overviewWindow;     // Fenster "Ausschnitte wählen" (3D-Übersicht)
    QPointer<QWidget>                    m_gridDialog;         // Dialog "Ausschnitte als Raster erzeugen" (nicht modal)
    pc::core::ApplicationContext*        m_ctx = nullptr;
    QPointer<pc::render::PointCloudView> m_view;   // gehoert dem Hauptfenster
    QString                              m_pendingDataset;
    bool                                 m_refreshPending = false;
    bool                                 m_pointWindowActive = false;   // Fenster-Auswahl von Punkten (Reiter Punkte)
    uint32_t                             m_hiddenClasses = 0;           // ausgeblendete Klassen (core::classBit)
    QString                              m_normalColorKey;   // zuletzt verwendete Normalenfarben (Aenderung -> Szene neu)
    int                                  m_mode = 0;   // ColorMode, als int, damit der Header ohne pc_render auskommt

    // Zustand der LOD-Anzeige (nur im GUI-Thread veraendert)
    std::shared_ptr<const pc::core::PointCloudChunk> m_memChunk;   // Teil im Speicher, Szenenkoordinaten
    std::vector<LodSource>               m_sources;
    bool                                 m_hasRgb = false;
    bool                                 m_hasIntensity = false;
    bool                                 m_sceneWasEmpty = true;
    QShortcut*                           m_horizonShortcut = nullptr;
    QShortcut*                           m_clipShortcut = nullptr;
    // Begrenzung durch einen Quader (Teilansichten)
    bool                                 m_clipOn = false;
    std::vector<pc::core::ClipRegion>     m_clipRegionsScene;              // Quader in Szenenkoordinaten
    std::vector<pc::core::ClipRegion>     m_builtRegions;                  // Szene wurde mit diesen Quadern aufgebaut (Welt)
    QTimer*                              m_clipRefreshTimer = nullptr;
    int                                  m_panoStation = -1;
    std::array<double, 3>                m_panoCenter{0, 0, 0};
    bool                                 m_panoCenterKnown = false;
    std::shared_ptr<PanoCache>           m_panoCache;
    std::shared_ptr<PanoStoreCache>      m_storeCache;       // Intensitaet/Entfernung je Standpunkt, Scannerachsen
    void precomputeStores();                                 // Befehl pano.precompute
    QPointer<QWidget>                    m_panoWindow;                    // pc::render::PanoramaWindow
    QPointer<QWidget>                    m_panoDock;                      // Dock (QDockWidget) um das 360°-Fenster, falls das Hauptfenster Docks anbietet
    std::atomic<quint64>                 m_panoSeq{0};
    std::atomic<bool>                    m_enhanceBusy{false};
    int                                  m_panoShownVariant = 0;           // im 360°-Fenster angezeigte Fassung: 0 Original, 1 verbessert
    QThreadPool                          m_buildPool;                     // baut grosse Szenen im Speicher im Hintergrund
    std::atomic<quint64>                 m_refreshSeq{0};
    bool                                 m_clipDirty = false;             // Quader nur auf der Grafikkarte begrenzt, Szene noch nicht neu gewaehlt
    bool                                 m_selfClip = false;              // Aenderung kommt vom Rahmen im Viewer
    QSlider*                             m_sizeSlider = nullptr;   // gehoert der Statusleiste
    QLabel*                              m_sizeLabel = nullptr;
    QLabel*                              m_busyLabel = nullptr;           // Hinweis waehrend die Szene aufgebaut wird
    QLabel*                              m_loadLabel = nullptr;           // "Punktwolke wird noch geladen ..." (Vorladen im Hintergrund)
    void                                 updateLoadLabel();
    QTimer*                              m_progressTimer = nullptr;       // aktualisiert die Prozentangabe jede Sekunde
    std::atomic<int>                     m_buildPct{0};                   // Fortschritt der Hintergrund-Szene (0..100)
    bool                                 m_previewShown = false;          // grobe Vorschau steht, volle Szene folgt
    QObject*                             m_busyFilter = nullptr;          // schluckt Maus und Tastatur der Ansicht dabei
    QCheckBox*                           m_dynCheck = nullptr;
    std::array<double, 6>                m_sceneBounds{0, 1, 0, 1, 0, 1};   // Szenenkoordinaten, fuer die Horizontflaeche
    std::vector<QShortcut*>              m_shortcuts;   // gleiche Reihenfolge wie die Tabelle der Achsenansichten
    QTimer                               m_throttle;
    QTimer                               m_sizeTimer;
    double                               m_manualSize = -1;    // vom Regler vorlaeufig gesetzte Groesse (dynamischer Modus)
    std::array<double, 11>               m_manualPose{};       // Kamerapose, bei der sie gesetzt wurde
    double                               m_appliedSize = -1;   // zuletzt an die Ansicht gegebene Punktgroesse
    // Szene im Speicher: gemessener Punktabstand (siehe measureMemoryScene)
    double                               m_memSpacing = 0;
    bool                                 m_memMeasured = false;
    bool                                 m_memBusy = false;
    int                                  m_memSceneGen = 0;      // erhoeht bei jedem Neuaufbau der Speicher-Szene
    std::shared_ptr<const std::vector<float>> m_memXyz;           // Kopie der Koordinaten fuer die Hintergrund-Messung
    std::array<double, 11>               m_memPose{};
    int                                  m_memW = 0, m_memH = 0;
    double                               m_lastGoodSize = 0;  // letzte per Messung berechnete dynamische Groesse
    std::shared_ptr<const std::vector<pc::core::SelectedNode>> m_selNodes;   // Knoten der letzten Octree-Auswahl (fuer die Tiefe)
    mutable QString                      m_diagText;   // Einzelwerte der Punktgroesse "Datenabstand und Zoom" (Tooltip)
    mutable double                       m_dataSpacing = -1;   // typischer Punktabstand der Daten (Meter, feinste Stufe); -1 = noch nicht bestimmt
    double dataSpacingWorld() const;
    double                               m_spacingPx = 0;   // Abstand der Punkte der letzten Octree-Auswahl in Pixeln
    QThreadPool                          m_pool;
    std::atomic<int>                     m_generation{0};
    bool                                 m_busy = false;
    bool                                 m_dirty = false;
    bool                                 m_shutdown = false;
    bool                                 m_loadingProject = false;        // Projekt wurde geladen, Ansicht noch gesperrt
    std::array<double, 3>                m_gizmoWorld{0, 0, 0};            // Drehpunkt des Gizmos in Projektkoordinaten
    pc::base::Vec3d                      m_ref = pc::base::Vec3d::Zero();   // Bezugspunkt der Szenenkoordinaten
    bool                                 m_haveRef = false;
    size_t                               m_totalPoints = 0, m_lastShown = 0;
    qlonglong                            m_lastNodes = -1;
    int                                  m_residencyPct = -1;           // Vorladen in den Speicher (Hintergrund), -1 = nicht aktiv
    QString                              m_timing;                      // Zeiten des letzten Nachladens (Statuszeile)
    bool                                 m_spheresPending = false;
    std::array<double, 11>               m_lastPose{};
    int                                  m_lastW = 0, m_lastH = 0;
    bool                                 m_haveLast = false;
};
