#pragma once
#include <pc_render_export.h>
#include <QColor>
#include <QImage>
#include <QString>
#include <QWidget>
#include <QPointF>
#include <functional>
class QMenu;
#include <vector>

class QComboBox;
class QCheckBox;

namespace pc::render {

// Eigenes Fenster mit der 360-Grad-Ansicht eines Standpunkts (equirektangulares Bild).
// Mit gedrueckter linker Maustaste umschauen, Mausrad zoomt, Doppelklick setzt die Ansicht zurueck.
class PC_RENDER_EXPORT PanoramaWindow : public QWidget {
public:
    // Darstellungen (Auswahl oben links)
    enum Mode { Camera = 0, PointsRgb = 1, PointsNormal = 2, PointsIntensity = 3, PointsReflectance = 4 };

    explicit PanoramaWindow(QWidget* parent = nullptr);
    void setImage(const QImage& image);             // Kamerabild (wie setCameraImage)
    // Neuer Standpunkt: alles verwerfen. "Kamera" ist ausgegraut, bis ein Kamerabild gesetzt wird.
    void clearContent();
    void setCameraImage(const QImage& image);       // null = kein Kamerabild (Eintrag ausgegraut)
    // Aus den Scanpunkten berechnete Bilder. Ohne Intensitaet sind die beiden Intensitaets-Eintraege ausgegraut.
    void setPointLayers(const QImage& rgb, const QImage& normal, const QImage& intensity, const QImage& reflectance,
                        bool hasIntensity);
    bool hasPointLayers() const { return !m_layers[0].isNull(); }
    int  mode() const { return m_mode; }
    void setMode(int mode);
    // Wird aufgerufen, wenn eine Punkt-Darstellung gewaehlt wird und die Punktbilder noch fehlen (Berechnung starten).
    void setPointsRequestedCallback(std::function<void()> cb) { m_requestPoints = std::move(cb); }
    void setBusyText(const QString& text);          // z. B. "Panorama wird berechnet ..."; leer = Bild zeigen
    void resetView();

    // ---- Ziele von Hand setzen (Rechtsklick-Menue)
    enum PickMode { PickNone = 0, PickPoint = 1, PickRegion = 2 };
    struct Mark { double az = 0, el = 0; QString label; bool manual = false; QString id; };      // Richtung im Panorama (Bogenmass)
    void setMarks(std::vector<Mark> marks) { m_marks = std::move(marks); update(); }
    // ---- Andere Standpunkte als Kugeln ("Bubbles") im Bild
    // Richtung (Azimut, Hoehe, Bogenmass) und Entfernung zum anderen Standpunkt; index = Standpunktnummer fuer onStationActivated
    struct StationMark { double az = 0, el = 0, dist = 0, radius = 0.25; QString label; QColor color; int index = -1; };
    void setStationMarks(std::vector<StationMark> marks) { m_stations = std::move(marks); update(); }
    void setShowStations(bool on);                  // Schalter (auch im Kontextmenue und mit Taste B)
    bool showStations() const { return m_showStations; }
    // Doppelklick auf eine Kugel: index des Standpunkts, dessen 360-Grad-Ansicht geladen werden soll
    std::function<void(int index)> onStationActivated;
    void setPickMode(int mode);
    // Blick auf eine Richtung (Azimut, Hoehe, Bogenmass) mit horizontalem Oeffnungswinkel fovRad
    void lookAt(double az, double el, double fovRad);
    // Rechtsklick auf eine Marke: Ziel-Id und Bildschirmposition fuer ein Menue
    std::function<void(const QString& targetId, const QPoint& globalPos)> onMarkMenu;
    // Marke mit der Maus verschoben (ziehen und loslassen): Ziel-Id und neue Richtung (Azimut, Hoehe) in Bogenmass
    std::function<void(const QString& targetId, double az, double el)> onMarkMoved;
    // Weitere Eintraege fuer das Kontextmenue des Bildes (der Aufrufer haengt Aktionen an das Menue)
    std::function<void(QMenu&)> onContextMenu;
    // Klick im Pick-Modus "Punkt": Richtung (Azimut, Hoehe) in Bogenmass
    std::function<void(double az, double el)> onPickPoint;
    // Aufgezogener Bereich: die vier Ecken als (Azimut, Hoehe) in Bogenmass
    std::function<void(const std::vector<QPointF>& corners)> onPickRegion;
    // Blickrichtung zu einem Fensterpunkt; false, wenn kein Bild da ist
    bool viewDirection(const QPointF& pos, double& az, double& el) const;
    // Bildschirmposition einer Marke; false, wenn sie hinter der Kamera oder ausserhalb liegt
    bool markPosition(const Mark& m, QPointF& pos) const;

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;

private:
    void applyMode();
    void updateItems();
    QImage renderView(const QSize& size) const;

    QImage  m_image;                  // gerade gezeigtes Bild (RGB32)
    QImage  m_camera;                 // Kamerabild des Standpunkts (leer = keins)
    QImage  m_layers[4];              // Punktbilder: RGB, Normale, Intensitaet, Reflektivitaet
    bool    m_hasIntensity = true;
    bool    m_pointsRequested = false;
    int     m_mode = PointsRgb;
    QComboBox* m_combo = nullptr;
    QCheckBox* m_stationCheck = nullptr;
    std::vector<StationMark> m_stations;
    bool m_showStations = true;
    bool stationPosition(const StationMark& s, QPointF& pos, double& pxRadius) const;
    int  stationAt(const QPoint& pos) const;
    std::function<void()> m_requestPoints;
    QString m_busy;
    double  m_yaw = 0.0;              // Blickrichtung (Bogenmass), 0 = Bildmitte
    double  m_pitch = 0.0;
    double  m_fov = 1.3;              // horizontaler Oeffnungswinkel (Bogenmass)
    bool    m_dragging = false;
    QPoint  m_last;
    std::vector<Mark> m_marks;
    const Mark* markAt(const QPoint& pos, double radius = 16.0) const;
    QString m_markId;                 // Marke, die gerade gezogen wird (leer = keine)
    QPoint  m_markPress;
    bool    m_markMoved = false;
    double  m_markAz = 0, m_markEl = 0;
    int     m_pick = PickNone;
    bool    m_rubber = false;
    QPoint  m_rubberFrom, m_rubberTo;
};

}  // namespace pc::render
