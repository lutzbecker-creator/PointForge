#pragma once
#include <pc/core/Classification.h>
#include <pc/core/PointCloudChunk.h>
#include <pc_render_export.h>
#include <QVTKOpenGLNativeWidget.h>
#include <QPointF>
#include <vtkSmartPointer.h>
#include <array>
#include <QString>
#include <functional>
#include <memory>
#include <cstdint>
#include <vector>

class vtkRenderer;
class vtkActor;
class vtkCallbackCommand;
class vtkBoxWidget2;
class vtkOutlineSource;
class vtkPolyData;
class vtkFloatArray;
class vtkUnsignedCharArray;
class vtkBoxRepresentation;
class vtkPlaneCollection;
class vtkGenericOpenGLRenderWindow;
class QResizeEvent;
class QMouseEvent;
class QRubberBand;
class QLabel;

namespace pc::render {

class ViewCube;

// Reflectance: Intensitaet x Entfernung^2 zum Standpunkt (Perzentil-gedehnt, Farbverlauf) - hebt reflektierende Ziele hervor
enum class ColorMode { Rgb, Intensity, Height, Station, Normal, Reflectance, Class };

// Alles, was die Farben und Bereiche einer Szene bestimmt. Wird mit der Szene im Hintergrund vorbereitet.
inline std::array<std::array<uint8_t, 3>, 6> defaultClassColors()
{
    std::array<std::array<uint8_t, 3>, 6> c{};
    for (unsigned b = 0; b < 6; ++b)
        c[b] = core::classColor(core::classIdOfBit(b));
    return c;
}

struct BuildParams {
    ColorMode mode = ColorMode::Rgb;
    std::vector<base::Rgb8> stationColors;
    std::vector<uint8_t> highlight;
    // Position der Standpunkte im Szenenkoordinatensystem (Index = Standpunktindex, NaN = unbekannt), fuer Reflectance
    std::vector<std::array<double, 3>> stationPos;
    bool fixedRanges = false;
    float zMin = 0, zMax = 1, iMin = 0, iMax = 1;
    // Punkte auf horizontalen Flaechen (Normale hoechstens horizontalAngle Grad von der Senkrechten) nicht zeichnen
    bool hideHorizontal = false;
    float horizontalAngle = 15.f;
    // Punkte, fuer die sich keine Normale berechnen laesst (vereinzelt, Rauschen), nicht zeichnen
    bool hideNoNormal = false;
    // Klassen ausblenden (Bit je Klasse, siehe core::classBit); wirkt nur, wenn die Szene Klassen hat (PointCloudChunk::classId)
    uint32_t hiddenClasses = 0;
    // Farbe je Klasse, Index = core::classBit (Voreinstellung: core::classColor); aenderbar unter Optionen / im Projektbrowser
    std::array<std::array<uint8_t, 3>, 6> classColors = defaultClassColors();
    // Ausgewaehlte Punkte (Fenster/Quader): konvexe Volumen aus Ebenen a*x+b*y+c*z+d >= 0 in Szenenkoordinaten; Punkte darin
    // werden orange eingefaerbt. Leer = keine Auswahl.
    std::vector<std::vector<std::array<double, 4>>> selection;
    bool sameAs(const BuildParams& o) const
    {
        return mode == o.mode && selection == o.selection && hiddenClasses == o.hiddenClasses && (mode != ColorMode::Class || classColors == o.classColors) && hideHorizontal == o.hideHorizontal && hideNoNormal == o.hideNoNormal && (!hideHorizontal || horizontalAngle == o.horizontalAngle) && stationColors.size() == o.stationColors.size() && stationPos.size() == o.stationPos.size()
               && highlight == o.highlight
               && fixedRanges == o.fixedRanges && (!fixedRanges || (zMin == o.zMin && zMax == o.zMax && iMin == o.iMin && iMax == o.iMax));
    }
};

// Fertig aufgebaute VTK-Daten einer Szene (Punkte, Farben, Eckpunkt-Zellen). Das aufwendige Aufbauen laeuft in einem
// Hintergrund-Thread (PointCloudView::prepare); das Fenster uebernimmt nur noch (setPrepared).
struct PC_RENDER_EXPORT PreparedScene {
    struct Impl;
    std::shared_ptr<Impl> impl;
    core::PointCloudChunk chunk;
    BuildParams params;
    PreparedScene();
    ~PreparedScene();
    PreparedScene(PreparedScene&&) noexcept;
    PreparedScene& operator=(PreparedScene&&) noexcept;
};

// Kamerazustand fuer die LOD-Auswahl.
struct CameraState {
    std::array<double, 16> viewProj{};   // zeilenweise (r*4+c): Szenenkoordinaten -> Clip-Raum
    double focalPx = 1000;               // Pixel je Einheit bei Tiefe 1 (perspektivisch) bzw. je Einheit (parallel)
    std::array<double, 11> pose{};       // Position, Blickpunkt, Hochrichtung, Oeffnung: aendert sich nicht mit dem Clipping-Bereich
    int    widthPx = 1;
    int    heightPx = 1;
};

class PC_RENDER_EXPORT PointCloudView : public QVTKOpenGLNativeWidget {
    Q_OBJECT
public:
    explicit PointCloudView(QWidget* parent = nullptr);
    ~PointCloudView() override;

    void setChunk(const core::PointCloudChunk& chunk);
    // Setzt Daten, Standpunktfarben und Farbmodus in einem Schritt (baut nur einmal auf).
    void setScene(core::PointCloudChunk chunk, std::vector<base::Rgb8> stationColors,
                  ColorMode mode, bool resetCamera);
    void setStationColors(std::vector<base::Rgb8> colors);
    void setColorMode(ColorMode mode);
    // Horizontale Flaechen (Boden, Decken, Tischplatten) ausblenden. Die Punkte bleiben erhalten, sie werden nur nicht gezeichnet.
    void setHideHorizontal(bool on, double angleDeg);
    // Punkte ohne berechenbare Normale (vereinzelte Punkte, Rauschen) ausblenden.
    void setHideNoNormal(bool on);
    // Klassen ausblenden (Bitmaske, core::classBit). Die Punkte bleiben erhalten, sie werden nur nicht gezeichnet.
    // rebuild = false: nur merken (die Szene hat noch keine Klassen und wird gleich neu aufgebaut).
    void setHiddenClasses(uint32_t mask, bool rebuild = true);
    uint32_t hiddenClasses() const { return m_hiddenClasses; }
    // Farben der Klassen (Index = core::classBit); im Farbmodus Klassen wird neu aufgebaut.
    void setClassColors(const std::array<std::array<uint8_t, 3>, 6>& colors);
    bool hideNoNormal() const { return m_hideNoNormal; }
    bool hideHorizontal() const { return m_hideHorizontal; }
    double horizontalAngle() const { return m_horizontalAngle; }
    void setStationPositions(std::vector<std::array<double, 3>> pos) { m_stationPos = std::move(pos); }
    void setPointSize(float px);
    /// Gerade angezeigte Punkte (Szenenkoordinaten, wie von der Kamera gesehen); nur im GUI-Thread lesen.
    const core::PointCloudChunk& chunk() const { return m_chunk; }
    /// Nur die wirklich gezeichneten Punkte: ohne ausgeblendete Horizontalflaechen, Punkte ohne Normale, ausgeblendete Klassen und Papierkorb
    /// (dieselbe Auswahl wie beim Zeichnen). GUI-Thread; Kopie der sichtbaren Punkte.
    core::PointCloudChunk visibleChunk() const;
    void setBackground(float r, float g, float b);
    // Feste Wertebereiche fuer Hoehen- und Intensitaetsfarben (sonst aus den angezeigten Punkten).
    // Noetig bei LOD, damit sich die Farben beim Navigieren nicht verschieben.
    void setColorRanges(float zMin, float zMax, float iMin, float iMax);
    void clearColorRanges();
    // Kamera so setzen, dass der Kasten (xmin,xmax,ymin,ymax,zmin,zmax in Szenenkoordinaten) sichtbar ist.
    void fitCamera(const std::array<double, 6>& bounds);
    CameraState cameraState() const;
    // Kamera auf die Richtung (vom Blickpunkt zur Kamera) ausrichten; Abstand und Blickpunkt bleiben.
    void setViewDirection(double dx, double dy, double dz);
    // Drehen um den Blickpunkt (wie die Maus in der Ansicht), Pixel wie bei der Mausbewegung.
    void rotateCamera(double dxPixels, double dyPixels);
    // Drehteller: Drehen nur um die Z-Achse und die waagerechte Bildschirmachse; die Platte bleibt waagerecht.
    void setTurntable(bool on);
    bool turntable() const { return m_turntable; }
    // Horizontflaeche: halbtransparente waagerechte Ebene mit Gitter. bounds = Szene (xmin,xmax,ymin,ymax,zmin,zmax),
    // level: 0 = Unterkante, 1 = Mitte, 2 = Oberkante der Szene.
    // Einrasten der Drehung senkrechter Ebenen bei Vielfachen von 90 Grad relativ zu dieser Richtung (Bogenmass, X-Achse des aktiven Systems)
    void setVerticalSnapBase(double yawRad) { m_vSnapBase = yawRad; }
    // Koordinatenkreuz des aktiven Koordinatensystems (Szenenkoordinaten, Drehung um Z im Bogenmass, Achsenlaenge in Metern)
    void setCoordinateAxes(bool visible, const std::array<double, 3>& originScene, double yawRad, double length, double pitchRad = 0.0, double rollRad = 0.0);
    // Punkte picken (Koordinatensystem erzeugen): Ein Klick (ohne Ziehen) mit der linken Taste liefert den vordersten Punkt unter
    // dem Mauszeiger als Szenenkoordinaten (pointPicked); Esc bricht ab (pickCancelled).
    void setPointPickMode(bool on);
    bool pointPickMode() const { return m_pointPick; }
    // Mausrad: true = auf den Punkt unter dem Mauszeiger zoomen (wie im Schnittfenster), false = auf die Bildmitte (VTK-Standard).
    void setZoomToCursor(bool on) { m_zoomToCursor = on; }
    void setHorizon(bool visible, const std::array<double, 6>& bounds, int level, double opacity, double yawRad = 0.0, double pitchRad = 0.0, double rollRad = 0.0);
    // Achsen des aktiven Koordinatensystems (Drehung R = Rz(yaw) Ry(pitch) Rx(roll)): Der Ansichtswuerfel zeigt die Ausrichtung
    // relativ dazu, seine Seiten schauen entlang der Achsen des Systems; Hochrichtung der Ansichten = Z des Systems.
    void setViewFrame(double yawRad, double pitchRad, double rollRad);
    // Grenzen der tatsaechlich gezeigten Punkte (Szenenkoordinaten: xmin,xmax,ymin,ymax,zmin,zmax); false ohne Punkte.
    bool pointBounds(std::array<double, 6>& out) const;
    // Standpunkte als transparente Kugeln. centers in Szenenkoordinaten (leer = ausblenden). colors: je Standpunkt eine
    // Farbe, oder leer, dann gilt fixedColor fuer alle. diameter in Szeneneinheiten (Meter).
    void setStationSpheres(const std::vector<std::array<double, 3>>& centers, const std::vector<base::Rgb8>& colors,
                           base::Rgb8 fixedColor, double diameter, double opacity,
                           std::vector<int> stationIdx = {});
    // Zielmarken (erkannte Papiertargets) als undurchsichtige Kugeln. centers in Szenenkoordinaten (leer = ausblenden).
    void setTargetMarkers(const std::vector<std::array<double, 3>>& centers, double diameter, base::Rgb8 color);
    // Ziel-Id und Beschriftung (Punktnummer) zu jeder Zielkugel, gleiche Reihenfolge wie centers von setTargetMarkers
    void setTargetLabels(std::vector<QString> ids, std::vector<QString> labels);
    // Begrenzung der Anzeige auf einen achsenparallelen Quader (Szenenkoordinaten: xmin,xmax,ymin,ymax,zmin,zmax).
    // Wirkt auf der Grafikkarte, ohne die Punkte neu aufzubauen.
    // yaw: Drehung des Quaders um die Hochachse durch seine Mitte (Bogenmass).
    void setClipBox(bool enabled, const std::array<double, 6>& bounds, double yaw = 0.0, bool render = true);
    // Zeichnet den Quader als Rahmen mit Griffen: Flaechen ziehen, Quader verschieben; mit gedrueckter Strg-Taste und
    // gezogener linker Maustaste dreht er sich um die Hochachse. Waehrend des Ziehens wirkt er sofort als Begrenzung
    // (mit einer ausgeduennten Vorschau der Punkte); clipBoxEdited meldet ihn.
    void showClipBoxWidget(bool visible, const std::array<double, 6>& bounds, double yaw = 0.0);
    // Aussehen der Griffe: Groesse in Pixeln und je eine Farbe (r,g,b 0..1) fuer -X, +X, -Y, +Y, -Z, +Z und die Mitte.
    void setClipBoxStyle(double handlePx, const std::array<std::array<double, 3>, 7>& colors);
    // Zeichnet mehrere Quader nur als Rahmen (Vorschau eines Ausschnitte-Rasters); je Eintrag xmin,xmax,ymin,ymax,zmin,zmax,yaw
    // (Szenenkoordinaten, yaw um die Hochachse durch die Quadermitte). Leere Liste entfernt die Rahmen.
    // Achsenparalleler Quader (Szenenkoordinaten) um die Punkte, die gerade im Bild zu sehen sind (innerhalb des Fensters und des
    // Sichtbereichs; ausgeblendete Punkte zaehlen nicht). false: kein Punkt sichtbar.
    // Von der Begrenzung abgeschnittene Punkte zaehlen nicht. yaw: Der Quader wird in einem um die Hochachse gedrehten System bestimmt
    // (wie ein Ausschnitt mit dieser Drehung, Quader vor dem Drehen um seine Mitte); out ist dann dieser Quader in Szenenkoordinaten.
    bool visiblePointBounds(std::array<double, 6>& out, double yaw = 0.0) const;
    // colors (optional, je Quader r,g,b 0..255): eigene Farbe je Rahmen (sonst alle orange); lineWidth in Pixeln.
    void setBoxOutlines(const std::vector<std::array<double, 7>>& boxes, const std::vector<std::array<unsigned char, 3>>& colors = {},
                        float lineWidth = 2.0f);
    // Aktueller Quader des Rahmens (Szenenkoordinaten).
    std::array<double, 6> clipBoxWidgetBounds() const;
    double clipBoxWidgetYaw() const;
    // Intern: vom VTK-Beobachter des Rahmens aufgerufen.
    void boxInteraction(bool finished);
    void boxStarted();
    // Maustasten: Code = Umschalttaste*3 + Taste (Umschalttasten 0 keine, 1 Strg, 2 Umschalt, 3 Alt; Tasten 0 links,
    // 1 Mitte, 2 rechts), -1 = nicht belegt. Zoomen ist immer das Mausrad. Ist der Begrenzungsquader im Bearbeiten,
    // gehoert die linke Taste ohne Umschalttaste dem Quader.
    void setMouseMapping(int selectCode, int rotateCode, int panCode);
    // Auswahl von Scans: 0 aus, 1 Picken (Klick), 2 Fenster aufziehen (ein Klick pickt ebenfalls).
    // 3 = Punktfenster: Rechteck aufziehen waehlt alle Punkte in der Tiefe dahinter (Signal pointWindowSelected).
    void setSelectionMode(int mode);
    // Auswahlvolumen (Szenenkoordinaten) zum Einfaerben der gewaehlten Punkte; leer = keine Auswahl.
    void setSelectionVolumes(std::vector<std::vector<std::array<double, 4>>> volumes, bool rebuild = true);
    // Pickradius in Pixeln.
    void setSelectionParams(int pickRadiusPx);
    // 0 Standpunkt (Kugel), 1 gesamter Scan (Fenster: alle angezeigten Punkte darin), 2 Teilscan (Fenster: ein Punkt genuegt).
    void setSelectionTarget(int target);
    // Hervorgehobene Scans (Flag je Index in ScanStationManager); leer = keine.
    void setHighlightedStations(std::vector<uint8_t> flags);
    // Szene im Hintergrund vorbereiten (thread-sicher, ruehrt kein Widget an) und im Fenster nur noch uebernehmen.
    BuildParams buildParams() const;
    static PreparedScene prepare(core::PointCloudChunk&& chunk, BuildParams params);
    // adoptParams: Farbmodus und Standpunktfarben der Szene gelten ab jetzt (Speicher-Szene, im Hintergrund fuer den neuen Zustand
    // vorbereitet); sonst wird bei abweichenden Parametern langsam neu aufgebaut.
    void setPrepared(PreparedScene&& scene, bool resetCamera = false, bool adoptParams = false);
    // Zentralperspektive (Standard) oder Parallelprojektion. Der Bildausschnitt am Blickpunkt bleibt beim Umschalten gleich.
    void setParallelProjection(bool on);
    bool parallelProjection() const;
    void setCubeVisible(bool visible);
    void setCubeSize(int px);

    // ---- Gizmo zum Verschieben und Drehen von Scans (Szenenkoordinaten)
    // Drei Pfeile (Verschieben in X, Y, Z) und drei Ringe (Drehen um X, Y, Z) am Drehpunkt; das Gizmo behaelt seine Groesse
    // auf dem Bildschirm. Waehrend des Ziehens bewegt sich nur ein Rahmen um die gewaehlten Scans (Vorschau); beim
    // Loslassen meldet gizmoReleased die Aenderung, die Punkte werden danach vom Aufrufer neu aufgebaut.
    void setGizmo(bool visible, const std::array<double, 3>& pivot);
    void setGizmoSize(int px);
    // false: Ringe um X und Y (Neigung) sind gesperrt; ein Klick darauf fragt ueber die Rueckruffunktion nach (Hinweisfenster).
    void setGizmoTiltAllowed(bool allowed);
    void setGizmoTiltConfirm(std::function<bool(int axis)> confirm);   // axis 0 = X, 1 = Y; true = erlaubt
    void setGizmoAngleUnit(int unit);                                  // Anzeige beim Drehen: 0 Gon, 1 Grad

    // ---- Schnittebenen (waagerecht), Szenenkoordinaten
    // Je Schnitt: halbtransparente Flaeche in Hoehe z, Umrandung der Scheibe (z +- dicke/2) und ein senkrechter Pfeil als Griff.
    // Ziehen an Pfeil oder Rand verschiebt den Schnitt in Z (sectionMoving waehrend, sectionMoved beim Loslassen); Doppelklick auf die
    // Flaeche meldet sectionDoubleClicked. Leere Liste blendet alles aus.
    struct SectionPlane {
        QString id;
        double z = 0;                              // Hoehe (Szene)
        double thickness = 0.2;                    // Schnittbreite
        std::array<double, 4> extent{0, 1, 0, 1};  // xmin, xmax, ymin, ymax (Szene)
        std::array<double, 3> color{0.95, 0.55, 0.15};
        std::array<double, 3> viewDir{0, 0, 0};    // Blickrichtung (Einheitsvektor, Szene); Null = keine Richtungspfeile an den Ecken
        double arrowLen = 0.08;                    // Pfeillaenge als Anteil der kuerzeren Seite
    };
    void setSectionPlanes(std::vector<SectionPlane> planes, bool render = true);   // render = false: der Aufrufer zeichnet danach selbst (spart eine Neuzeichnung)

    // ---- Senkrechte Schnittebenen (Szenenkoordinaten). Ebene durch (cx, cy), Schnittlinie in Richtung azimuth (Bogenmass, von +X gegen den
    // Uhrzeigersinn, Drehung um Z); u laeuft entlang der Linie. Griffe: Kugel in der Mitte (cyan) verschiebt in X/Y, gelber Pfeil schiebt quer zur
    // Ebene, gruene Kugel ueber der Oberkante dreht um die Z-Achse (rastet bei 0/90/180/270 Grad ein), orange Kugeln aendern Laenge und Hoehe.
    struct VerticalPlane {
        QString id;
        double cx = 0, cy = 0;
        double azimuth = 0;
        double u0 = -5, u1 = 5;
        double z0 = 0, z1 = 3;
        double thickness = 0.2;
        std::array<double, 3> color{0.95, 0.55, 0.15};
        std::array<double, 3> viewDir{0, 0, 0};    // Blickrichtung (Einheitsvektor, Szene); Null = keine Richtungspfeile an den Ecken
        double arrowLen = 0.08;                    // Pfeillaenge als Anteil der kuerzeren Seite
    };
    void setVerticalPlanes(std::vector<VerticalPlane> planes);

signals:
    // Ausblenden von Horizontalflaechen/Punkten ohne Normale/Klassen wurde geaendert und die Szene neu aufgebaut (Schnittfenster aktualisieren)
    void visibilityFilterChanged();
    // Quader im Viewer veraendert; finished = Maustaste losgelassen.
    void clipBoxEdited(std::array<double, 6> bounds, double yaw, bool finished);
    // Scans durch Picken/Fenster gewaehlt. op: 0 ersetzen, 1 hinzufuegen (Umschalt), 2 umschalten (Strg).
    // Leere Liste bei op = 0: nichts getroffen (Auswahl aufheben).
    void stationsSelected(std::vector<int> stations, int op);
    // Punktfenster aufgezogen (Modus 3): Ebenen des Sichtvolumens (a*x+b*y+c*z+d >= 0, Szenenkoordinaten); op wie oben.
    // Ein Klick ohne Ziehen meldet eine leere Liste (Auswahl aufheben, falls op = 0).
    void pointWindowSelected(std::vector<std::array<double, 4>> planes, int op);
    // Doppelklick auf die Kugel eines Standpunkts (Index in ScanStationManager); 360-Grad-Ansicht oeffnen.
    void stationDoubleClicked(int stationIdx);
    // Gizmo losgelassen: Verschiebung (Szenenkoordinaten) bei rotationAxis = -1, sonst Drehung um die Achse 0/1/2 (X/Y/Z)
    // durch den Drehpunkt um angle (Bogenmass).
    void gizmoReleased(std::array<double, 3> translation, int rotationAxis, double angle);
    // Waehrend des Ziehens (gleiche Bedeutung wie gizmoReleased): Vorschau fuer andere Fenster
    void gizmoMoving(std::array<double, 3> translation, int rotationAxis, double angle);
    // Rechtsklick (ohne Ziehen) auf eine Zielkugel
    void targetContextRequested(const QString& targetId, const QPoint& globalPos);
    void pointPicked(double x, double y, double z);              // Szenenkoordinaten
    void pointPickMissed();                                      // Klick ohne Punkt in der Naehe
    void pickCancelled();                                        // Esc im Pick-Modus
    void cameraChanged();   // Kamera wurde veraendert (auch waehrend der Bewegung, oft hintereinander)
    void sectionMoving(const QString& id, double zScene);        // Schnittebene wird gezogen
    void sectionMoved(const QString& id, double zScene);         // Schnittebene losgelassen
    // Ausdehnung (xmin, xmax, ymin, ymax, Szene) oder Schnittbreite per Ziehen an den Raendern geaendert; finished = losgelassen
    void sectionEdited(const QString& id, std::array<double, 4> extent, double thickness, bool extentChanged, bool finished);
    void sectionDoubleClicked(const QString& id);                // Doppelklick auf die Schnittflaeche
    // Senkrechte Ebene per Ziehen veraendert (Szenenkoordinaten, azimuth im Bogenmass); finished = losgelassen
    void verticalEdited(const QString& id, double cx, double cy, double azimuth, double u0, double u1, double z0, double z1, bool finished);

protected:
    void resizeEvent(QResizeEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    void rebuild(bool render = true);
    void commitPrepared(PreparedScene&& scene);
    void applyClipToMapper();
    void applyBoxStyle();
    // Drehzentrum: Punkt unter dem Mauszeiger (naechster zur Kamera), sonst Schwerpunkt der angezeigten Punkte.
    void beginOrbit(const QPointF& p);
    void showOrbitMarker(bool on);          // Koordinatenrichtungen X/Y/Z am Drehzentrum (bildschirmkonstante Groesse)
    void orbitBy(double dx, double dy);
    bool pivotDisplay(double* xy) const;     // Drehpunkt in Anzeigekoordinaten (Pixel, wie VTK sie rechnet)
    bool pickPivot(const QPointF& p, double* out) const;
    void centroidPivot(double* out) const;
    void setPreview(bool on);                        // ausgeduennte Darstellung waehrend der Quader-Bearbeitung
    struct BoxState { double c[3]; double len[3]; double yaw; };
    BoxState readBoxState() const;
    void placeBox(const BoxState& s);
    double mouseAngle(const QPointF& pos, bool* ok) const;
    void updateCube();
    void placeCube();
    int  actionFor(QMouseEvent* e) const;            // 0 nichts, 1 Auswahl, 2 Drehen, 3 Verschieben
    void forwardMouse(QMouseEvent* e, int type, Qt::MouseButton btn);
    void doPick(const QPointF& p, int op);
    int  sphereAt(const QPointF& p) const;           // Standpunktindex der vordersten Kugel unter p, -1 = keine
    QString targetAt(const QPointF& p) const;        // Id der vordersten Zielkugel unter p, leer = keine
    bool toScreen(const std::array<double, 3>& p, QPointF& out, double& depth) const;   // Szenenpunkt -> Bildschirmpixel (logisch) und Tiefe (-1..1); false: hinter der Kamera
    void doPickSphere(const QPointF& p, int op);
    void doWindowSpheres(const QPointF& a, const QPointF& b, int op);
    void doWindow(const QPointF& a, const QPointF& b, int op);
    void doPointWindow(const QPointF& a, const QPointF& b, int op);
    void finishSelection(const QPointF& end);

    // Gizmo (siehe setGizmo): Griffe 0..2 = Pfeile X, Y, Z (Verschieben), 3..5 = Ringe um X, Y, Z (Drehen)
    void ensureGizmo();
    void updateGizmo(bool render);
    bool project(const double w[3], double& px, double& py) const;          // Welt -> Widget-Pixel (logisch)
    void screenRay(const QPointF& p, double o[3], double d[3]) const;
    double unitsPerPixel(const double w[3]) const;
    int  gizmoHit(const QPointF& p) const;
    void gizmoSetHover(int h);
    bool gizmoBeginDrag(int handle, const QPointF& p);
    void gizmoDrag(const QPointF& p, bool snap);
    void gizmoEndDrag();
    bool gizmoPlaneAngle(const QPointF& p, int axis, double& angle) const;
    bool gizmoAxisParam(const QPointF& p, int axis, double& t) const;
    void gizmoComputeBox();
    QCursor baseCursor() const;
    vtkSmartPointer<vtkRenderer>                  m_gzOverlay;
    vtkSmartPointer<vtkRenderer>                  m_orbitOverlay;     // kleines Achsenkreuz am Drehzentrum
    vtkSmartPointer<vtkActor>                     m_orbitActors[3];
    std::array<vtkSmartPointer<vtkActor>, 6>      m_gzActors;
    vtkSmartPointer<vtkActor>                     m_gzBoxActor;
    vtkSmartPointer<vtkOutlineSource>             m_gzOutline;
    QLabel*                                       m_gzLabel = nullptr;
    bool                                          m_gzVisible = false;
    std::array<double, 3>                         m_gzPivot{0, 0, 0};
    int                                           m_gzSizePx = 110;
    bool                                          m_gzTiltAllowed = false;
    std::function<bool(int)>                      m_gzTiltConfirm;
    int                                           m_gzAngleUnit = 0;
    int                                           m_gzHover = -1;
    int                                           m_gzDrag = -1;
    double                                        m_gzT0 = 0.0;                 // Startparameter (Pfeil) oder Startwinkel (Ring)
    double                                        m_gzLastAngle = 0.0;
    double                                        m_gzAngleRaw = 0.0;
    double                                        m_gzAngle = 0.0;
    std::array<double, 3>                         m_gzDelta{0, 0, 0};
    std::array<double, 3>                         m_gzDragPivot{0, 0, 0};       // Drehpunkt beim Start des Ziehens

    core::PointCloudChunk   m_chunk;
    std::vector<base::Rgb8> m_stationColors;
    ColorMode               m_mode = ColorMode::Rgb;
    std::vector<std::array<double, 3>> m_stationPos;                 // fuer ColorMode::Reflectance
    vtkSmartPointer<vtkGenericOpenGLRenderWindow> m_window;
    vtkSmartPointer<vtkRenderer>                  m_renderer;
    vtkSmartPointer<vtkActor>                     m_actor;
    bool                                          m_actorAdded = false;
    bool                                          m_fixedRanges = false;
    std::shared_ptr<const std::vector<uint8_t>>   m_hiddenMask;        // 1 = Punkt von m_chunk wird nicht gezeichnet (leer: alle sichtbar)
    bool                                          m_hideHorizontal = false;
    bool                                          m_hideNoNormal = false;
    uint32_t                                      m_hiddenClasses = 0;
    std::vector<std::vector<std::array<double, 4>>> m_selVolumes;
    std::array<std::array<uint8_t, 3>, 6>         m_classColors = defaultClassColors();
    double                                        m_horizontalAngle = 15.0;
    float                                         m_zMin = 0, m_zMax = 1, m_iMin = 0, m_iMax = 1;
    // Schnittebenen
    struct SectionActors { vtkSmartPointer<vtkActor> fill, edges, grip, balls, thickBalls, arrows; };
    std::vector<SectionPlane>                     m_secPlanes;
    std::vector<SectionActors>                    m_secActors;
    int                                           m_secDrag = -1;
    double                                        m_secT0 = 0, m_secZ0 = 0;
    int                                           m_secMode = 0;       // 0 Ebene in Z schieben, 1 Ausdehnung (Raender), 2 Schnittbreite
    int                                           m_secMask = 0;       // Modus 1: Seiten 1 = xmin, 2 = xmax, 4 = ymin, 8 = ymax; Modus 2: 1 = obere, 2 = untere Begrenzung
    std::array<double, 4>                         m_secExt0{};
    double                                        m_secThick0 = 0, m_secX0 = 0, m_secY0 = 0;
    bool secPlanePoint(const QPointF& p, double z, double& x, double& y) const;   // Sehstrahl mit der Ebene z schneiden
    // Senkrechte Ebenen
    struct VerticalActors { vtkSmartPointer<vtkActor> fill, edges, grip, balls, arrows; };
    std::vector<VerticalPlane>                    m_vPlanes;
    std::vector<VerticalActors>                   m_vActors;
    int                                           m_vDrag = -1;
    int                                           m_vMode = 0;         // 1 Mitte (X/Y), 2 Pfeil (quer), 3 Drehen, 4 Ausdehnung (m_vMask: 1 u0, 2 u1, 4 z0, 8 z1)
    int                                           m_vMask = 0;
    VerticalPlane                                 m_vStart;
    double                                        m_vX0 = 0, m_vY0 = 0, m_vAng0 = 0;
    void buildVerticalActor(size_t i);
    void clearVerticalActors();
    int  verticalHit(const QPointF& p, int* mode, int* mask) const;
    int  verticalPlaneAt(const QPointF& p) const;
    bool verticalDragTo(const QPointF& p, bool finished);
    void buildSectionActor(size_t i);
    void clearSectionActors();
    // Griff unter der Maus: Index des Schnitts oder -1. mode/mask/edge wie bei m_secMode/m_secMask; edge = Seite 0..3 (y0, x1, y1, x0) fuer die Schnittbreite
    int  sectionHit(const QPointF& p, int* mode = nullptr, int* mask = nullptr, int* edge = nullptr) const;
    int  sectionPlaneAt(const QPointF& p) const;                 // Flaeche unter der Maus (Strahl), -1 = keine
    bool projectToScreen(double x, double y, double z, QPointF& out) const;
    vtkSmartPointer<vtkActor>                     m_horizonFill;
    vtkSmartPointer<vtkActor>                     m_horizonGrid;
    vtkSmartPointer<vtkActor>                     m_sphereActor;
    vtkSmartPointer<vtkActor>                     m_targetActor;
    QWidget*                                      m_targetOverlay = nullptr;     // Nummern der Ziele
    QWidget*                                      m_axesOverlay = nullptr;       // Koordinatenkreuz
    double                                        m_vSnapBase = 0;
    bool                                          m_axesOn = false;
    std::array<double, 3>                         m_axesOrigin{0, 0, 0};
    double                                        m_axesYaw = 0, m_axesPitch = 0, m_axesRoll = 0, m_axesLen = 1;
    bool                                          m_pointPick = false;
    bool                                          m_zoomToCursor = true;
    QPoint                                        m_ppPress;
    bool                                          m_ppValid = false;
    std::vector<std::array<double, 3>>            m_tgtCenters;
    std::vector<QString>                          m_tgtIds, m_tgtLabels;
    QPoint                                        m_rcPress;
    bool                                          m_rcValid = false, m_rcMoved = false;
    std::array<double, 9>                         m_frame{1, 0, 0, 0, 1, 0, 0, 0, 1};   // Spalten = Achsen des Systems in Szenenkoordinaten (zeilenweise)
    ViewCube*                                     m_cube = nullptr;
    int                                           m_cubeSize = 120;
    std::array<double, 6>                         m_cubeLast{};   // zuletzt an den Wuerfel gemeldete Ausrichtung
    vtkSmartPointer<vtkCallbackCommand>           m_cameraObserver;
    unsigned long                                 m_cameraTag = 0;
    vtkSmartPointer<vtkPlaneCollection>           m_clipPlanes;
    bool                                          m_clipOn = false;
    vtkSmartPointer<vtkBoxWidget2>                m_boxWidget;
    vtkSmartPointer<vtkBoxRepresentation>         m_boxRep;
    vtkSmartPointer<vtkCallbackCommand>           m_boxObserver;
    double                                        m_boxHandlePx = 12.0;
    std::array<double, 6>                         m_clipBounds{0, 1, 0, 1, 0, 1};
    double                                        m_clipYaw = 0.0;
    vtkSmartPointer<vtkFloatArray>                m_ptsArr;          // Punkte und Farben der aktuellen Szene
    vtkSmartPointer<vtkUnsignedCharArray>         m_colArr;
    vtkSmartPointer<vtkActor>                     m_outlineActor;    // Rahmen der Raster-Vorschau
    vtkSmartPointer<vtkActor>                     m_previewActor;    // ausgeduennte Kopie fuer die Quader-Bearbeitung
    bool                                          m_preview = false;
    bool                                          m_rotating = false;
    int                                           m_mapSelect = 0, m_mapRotate = 1, m_mapPan = 2;
    int                                           m_selMode = 0;
    int                                           m_pickRadius = 6;
    int                                           m_selTarget = 2;
    std::vector<std::array<double, 3>>            m_sphereCenters;    // Kugeln (Szenenkoordinaten) und ihr Standpunktindex
    std::vector<int>                              m_sphereIdx;
    double                                        m_sphereDiam = 0.0;
    bool                                          m_selecting = false;
    Qt::MouseButton                               m_selPhys = Qt::NoButton;
    QPointF                                       m_selStart;
    int                                           m_selOp = 0;
    QRubberBand*                                  m_band = nullptr;
    Qt::MouseButton                               m_fwdPhys = Qt::NoButton;    // gedrueckte Taste, die an VTK weitergegeben wird
    bool                                          m_turntable = false;
    bool                                          m_orbiting = false;          // eigene Drehung um m_orbitPivot (statt VTK-Stil)
    QPointF                                       m_orbitLast;
    double                                        m_orbitPivot[3] = {0, 0, 0};
    double                                        m_orbitDisp[2] = {0, 0};    // Bildschirmlage des Drehpunkts beim Druecken (Pixel)
    Qt::MouseButton                               m_fwdButton = Qt::NoButton;  // als diese Taste kommt sie bei VTK an
    std::vector<uint8_t>                          m_highlight;
    double                                        m_rotLast = 0.0;
    std::array<std::array<double, 3>, 7>          m_boxColors{{{0.88, 0.19, 0.19}, {0.88, 0.19, 0.19}, {0.19, 0.69, 0.19},
                                                               {0.19, 0.69, 0.19}, {0.19, 0.44, 0.88}, {0.19, 0.44, 0.88},
                                                               {0.88, 0.75, 0.13}}};
};

}  // namespace pc::render
