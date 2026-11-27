#pragma once
#include <pc/base/Types.h>
#include <pc/core/PointCloudChunk.h>
#include <pc/core/SectionManager.h>
#include <QImage>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVector>
#include <QWidget>
#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <vector>

namespace pc::core { class ApplicationContext; }
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPainter;
class QPushButton;
class QKeyEvent;
namespace pcviewer { class SectionCad; }

namespace pcviewer {

// Senkrechter Schnitt (Seitenansicht): Alle Punkte der sichtbaren Scans innerhalb der Scheibe (Dicke width quer zur Ebene) und innerhalb von
// Laenge (u0..u1) und Hoehe (z0..z1) werden in der Ebene gezeichnet: waagerecht u entlang der Schnittlinie, senkrecht die Hoehe. Die Ebene hat
// Mittelpunkt (cx, cy) und den Winkel azimuth um die Z-Achse (0 = parallel zur X-Achse, 90 = parallel zur Y-Achse); man schaut in Richtung
// der Normale n = (-sin a, cos a). Quelle sind die Punkte, die die 3D-Ansicht gerade zeigt (schnell). Das Zeichnen laeuft im Hintergrund
// auf mehreren Kernen, die Anzeige bleibt dabei erhalten.
class VerticalSectionWindow : public QWidget {
    Q_OBJECT
public:
    using ViewPointsProvider = std::function<std::shared_ptr<const pc::core::PointCloudChunk>()>;
    VerticalSectionWindow(pc::core::ApplicationContext& ctx, const QString& sectionId, ViewPointsProvider provider, QWidget* parent = nullptr);
    ~VerticalSectionWindow() override;
    const QString& sectionId() const { return m_id; }
    void setSection(const QString& id);         // zeigt einen anderen (senkrechten) Schnitt im selben Fenster
    void refreshFromView() { loadFromView(); }  // Punkte der Ansicht neu uebernehmen

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    struct Snapshot {                          // Parameter eines Zeichenauftrags
        double cx, cy, az, u0, u1, z0, z1, w;
        int mode;
        bool flip;
        double scale, cu, cz;
        int W, H;
        std::vector<QRgb> scanRgb;
        std::vector<char> vis;
        std::vector<std::array<double, 12>> delta;        // je Standpunkt: Lageaenderung (Zeilen 0..2 der 4x4-Matrix), leer = keine
        std::vector<char> hasDelta;
    };

    void loadFromView();
    void onSectionChanged();
    void onSectionMoving();
    void syncFields();
    void requestRender();
    void startRender();
    void fitView();
    void fitExtent();
    void updateInfo();
    void onRegistrationApplied();
    void onPreview(const QStringList& scanIds, const QVector<double>& d16);
    void recomputeDelta();
    QPointF toScreen(double u, double z) const;           // u in der Ebene vom Mittelpunkt (cx, cy) aus, z absolut
    QPointF toPlane(const QPointF& s) const;
    void drawOverlay(QPainter& p);
    QString stationName(size_t idx) const;
    void collectPlane(const QRectF& rect, const QPointF& origin, std::vector<float>& xy) const;   // Punkte der Scheibe fuer die Linienerkennung

    pc::core::ApplicationContext& m_ctx;
    QString m_id;
    ViewPointsProvider m_provider;
    std::shared_ptr<const pc::core::PointCloudChunk> m_chunk;
    float m_iLo = 0.f, m_iSpan = 1.f;
    std::map<size_t, pc::base::Matrix4d> m_snapT;              // Lage je Standpunkt zum Zeitpunkt des Ladens
    std::vector<std::array<double, 12>> m_delta;               // aktuelle Lageaenderung je Standpunkt (seit dem Laden)
    std::vector<char> m_hasDelta;
    std::set<QString> m_prevStations;                          // Vorschau: bewegte Standpunkte
    std::array<double, 16> m_prevD{};
    bool m_prevActive = false;

    QDoubleSpinBox *m_cxS = nullptr, *m_cyS = nullptr, *m_azS = nullptr, *m_wS = nullptr;
    QDoubleSpinBox *m_lenS = nullptr, *m_z0S = nullptr, *m_z1S = nullptr;
    QComboBox* m_mode = nullptr;
    QCheckBox* m_grid = nullptr;
    QCheckBox* m_flipC = nullptr;
    QPushButton* m_frameBtn = nullptr;
    QLabel* m_info = nullptr;
    SectionCad* m_cad = nullptr;                          // CAD-Linien zeichnen/erkennen
    std::vector<QWidget*> m_panels;
    bool m_updating = false;
    pc::core::Section m_lastKey;                       // zuletzt gerenderte Lage des Schnitts (ohne Sichtbarkeit und Namen)
    bool m_haveKey = false;

    std::shared_ptr<std::atomic<quint64>> m_seq;
    QTimer m_renderTimer;
    bool m_rendering = false;
    bool m_again = false;
    QImage m_image;
    QSize m_imageSize;
    double m_imgCu = 0, m_imgCz = 0, m_imgScale = 1;      // Ansicht, zu der m_image gehoert (bis das neue Bild fertig ist, wird es verschoben/skaliert gezeigt)
    bool m_loading = false;
    bool m_fitted = false;
    qint64 m_shown = 0;                                   // Punkte in der Scheibe (Anzeige)

    double m_cu = 0, m_cz = 0, m_scale = 40.0;           // Ansicht: Mitte (u, z), Pixel je Meter
    bool m_dragging = false, m_rubber = false;
    QPointF m_dragLast, m_rbStart, m_rbCur;
    bool m_cursorIn = false;
    QPointF m_cursor;
};

}  // namespace pcviewer
