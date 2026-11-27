#pragma once
#include <pc/base/Types.h>
#include <pc/core/PointCloudChunk.h>
#include <pc/core/SectionManager.h>
#include <QImage>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QTimer>
#include <QWidget>
#include <array>
#include <atomic>
#include <map>
#include <set>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace pc::core { class ApplicationContext; }
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QKeyEvent;
namespace pcviewer { class SectionCad; }

namespace pcviewer {

// Waagerechter Schnitt von oben: alle Punkte der sichtbaren Scans mit |z - z0| <= breite / 2 (Projektkoordinaten), gezeichnet in der
// Aufsicht. Faerbung nach Scan zeigt, wie gut die Registrierung passt (doppelte Waende = Versatz). Hoehe und Breite sind im Fenster
// aenderbar und werden mit dem Schnitt im Projekt gehalten; wird der Schnitt in der 3D-Ansicht verschoben, folgt das Fenster.
class SectionWindow : public QWidget {
    Q_OBJECT
public:
    // provider liefert die Punkte, die die 3D-Ansicht gerade zeigt (schnell, in der Aufloesung der Ansicht); ohne provider
    // oder auf Knopfdruck „Volle Aufloesung“ werden die Punkte aus allen Scans gesammelt (langsam bei sehr grossen Projekten).
    using ViewPointsProvider = std::function<std::shared_ptr<const pc::core::PointCloudChunk>()>;
    SectionWindow(pc::core::ApplicationContext& ctx, const QString& sectionId, ViewPointsProvider provider, QWidget* parent = nullptr);
    ~SectionWindow() override;
    const QString& sectionId() const { return m_id; }
    void setSection(const QString& id);         // zeigt einen anderen (waagerechten) Schnitt im selben Fenster
    void refreshFromView();                     // Punkte der Ansicht neu uebernehmen (nur in der Betriebsart "aus Ansicht")

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;

private:
    // Punkte EINES Scans, nach Hoehe z sortiert: eine Scheibe ist dann ein zusammenhaengender Bereich (Binaersuche, Echtzeit)
    struct Part {
        std::vector<float> x, y, z;             // x/y relativ zum Bezugspunkt (ox, oy), z relativ zu zRef; z aufsteigend
        std::vector<uint16_t> scan;             // Index in m_scans
        std::vector<uint8_t> inten;             // 0..255
        std::vector<uint8_t> rgb;               // 3 je Punkt
        std::vector<uint8_t> hidH, hidN;        // 1 = Punkt auf horizontaler Flaeche / ohne Normale; leer = noch nicht berechnet
    };
    struct Points {
        double ox = 0, oy = 0;                  // Bezugspunkt (Projektkoordinaten)
        double zRef = 0;                        // Bezugshoehe fuer z
        double lo = 0, hi = 0;                  // gesammelter Hoehenbereich (absolut) = Zwischenspeicher; bei Gesamtindex praktisch unendlich
        bool truncated = false;
        std::vector<Part> parts;
        size_t count() const { size_t n = 0; for (const Part& p : parts) n += p.x.size(); return n; }
    };
    struct ScanInfo { QString id; QColor color; };

    void onSectionChanged();
    void reloadAuto();                          // je nach Betriebsart aus der Ansicht oder aus allen Scans
    void loadFromView();                        // Punkte der Ansicht uebernehmen (Sekunden, Echtzeit danach)
    void reload();                              // Punkte im Hintergrund neu einsammeln (ein etwas dickeres Band als der Schnitt)
    void requestUpdate(bool dataChanged);       // Schnitt geaendert: aus dem Zwischenspeicher sofort, sonst neu aufbauen
    void applyPoints(std::shared_ptr<Points> p, quint64 seq);
    void fitView();
    void rebuildImage();
    void drawOverlay(QPainter& p);
    void updateInfo();
    void onRegistrationApplied();               // Lage von Scans geaendert: vorhandene Punkte entsprechend umrechnen (ohne Neuaufbau)
    void onVisibilityChanged();
    QString datasetOfEntry(size_t scanIdx) const;
    void captureSnapState();                    // Lagen/Sichtbarkeit zum Zeitpunkt eines Ladeauftrags merken (m_pendingSnap*)
    void onPreview(const QStringList& scanIds, const QVector<double>& d16);
    QStringList scansOfStation(const QString& stationId) const;
    QString stationIdOf(size_t scanIdx) const;   // Standpunkt-ID zum Eintrag m_scans[scanIdx] (Ansicht: schon Standpunkt, volle Aufloesung: ueber den Scan)
    int pickScanAt(const QPointF& pos) const;     // Index in m_scans des Punkts unter pos (naechster innerhalb weniger Pixel), -1 = keiner
    void ensureFlags();                         // Normalen-Merkmale (horizontal / ohne Normale) im Hintergrund berechnen, wenn ein Schalter sie braucht
    QPointF toScreen(double wx, double wy) const;
    QPointF toWorld(const QPointF& s) const;
    void collectPlane(const QRectF& rect, const QPointF& origin, std::vector<float>& xy) const;   // Punkte der Scheibe fuer die Linienerkennung

    pc::core::ApplicationContext& m_ctx;
    QString m_id;
    QDoubleSpinBox* m_z = nullptr;
    QDoubleSpinBox* m_w = nullptr;
    QComboBox* m_mode = nullptr;
    QCheckBox* m_grid = nullptr;
    QCheckBox* m_hideH = nullptr;
    QCheckBox* m_hideN = nullptr;
    bool m_flagsBusy = false;
    std::vector<QWidget*> m_toolPanels;         // Werkzeugleisten (Legende beginnt darunter)
    QComboBox* m_tool = nullptr;                // Werkzeug: 0 Ansicht verschieben, 1 Scan verschieben, 2 Scan drehen
    // Vorschau der Bewegung von Scans (Gizmo in der 3D-Ansicht oder dieses Fenster): Weltbewegung nur in der Ebene des Schnitts
    QStringList m_prevScans;
    std::array<double, 16> m_prevD{};
    bool m_prevActive = false;
    bool m_moveActive = false;                  // Scan wird in diesem Fenster gezogen
    QStringList m_moveScans;
    QPointF m_moveStart, m_movePivot;           // Weltkoordinaten
    QString m_moveText;
    QPushButton* m_frameBtn = nullptr;          // Umschalter: Rechteck aufziehen setzt die Ausdehnung des Schnitts
    bool m_rubber = false;
    QPointF m_pressPos;
    bool m_pressMoved = false;
    Qt::KeyboardModifiers m_pressMods;
    QPointF m_rbStart, m_rbCur;
    QLabel* m_info = nullptr;
    SectionCad* m_cad = nullptr;                // CAD-Linien zeichnen/erkennen
    QTimer m_debounce;
    std::shared_ptr<std::atomic<quint64>> m_seq;
    std::shared_ptr<Points> m_pts;
    std::vector<ScanInfo> m_scans;
    std::vector<ScanInfo> m_pendingScans;       // Scanliste des laufenden Ladeauftrags (gilt erst mit den neuen Punkten)
    std::map<QString, pc::base::Matrix4d> m_snapT, m_pendingSnapT;   // Lage je Datensatz, zu der die Punkte in m_pts gehoeren
    std::set<QString> m_snapVisible, m_pendingSnapVisible;           // Datensaetze, die in den Punkten enthalten sind
    ViewPointsProvider m_provider;
    bool m_full = false;                        // Betriebsart: volle Aufloesung aus den Scans (sonst Punkte der Ansicht)
    QTimer m_viewDebounce;
    bool m_loading = false;
    bool m_cacheStale = true;                   // Scans/Sichtbarkeit/Registrierung geaendert: Zwischenspeicher ungueltig
    bool m_updating = false;
    pc::core::Section m_lastKey;                       // zuletzt verarbeitete Lage des Schnitts (ohne Sichtbarkeit und Namen)
    bool m_haveKey = false;
    bool m_fitted = false;

    // Ansicht (Projektkoordinaten)
    double m_cx = 0, m_cy = 0, m_scale = 20.0;   // Mitte, Pixel je Meter
    QImage m_image;
    bool m_imageDirty = true;
    QPointF m_dragLast;
    bool m_dragging = false;
    QPointF m_cursor;
    bool m_cursorIn = false;
};

}  // namespace pcviewer
