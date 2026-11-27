#include <pc/render/PointCloudView.h>
#include <pc/render/ViewCube.h>
#include <pc/core/Classification.h>
#include <pc/core/NormalEstimation.h>
#include <QGuiApplication>
#include <QLocale>
#include <QLabel>
#include <functional>
#include <QWidget>
#include <QTimer>
#include <QPainter>
#include <QPen>
#include <QPolygonF>
#include <QResizeEvent>
#include <vtkActor.h>
#include <vtkArrowSource.h>
#include <vtkOutlineSource.h>
#include <vtkLineSource.h>
#include <vtkRegularPolygonSource.h>
#include <vtkBoxRepresentation.h>
#include <vtkBoxWidget2.h>
#include <vtkMapper.h>
#include <vtkTransform.h>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QWheelEvent>
#include <QRubberBand>
#include <pc/core/ClipBox.h>
#include <vtkInteractorStyleTrackballCamera.h>
#include <vtkObjectFactory.h>
#include <vtkPlane.h>
#include <vtkPlaneCollection.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkCallbackCommand.h>
#include <vtkCamera.h>
#include <vtkCommand.h>
#include <vtkMatrix4x4.h>
#include <vtkFloatArray.h>
#include <vtkGlyph3D.h>
#include <vtkSphereSource.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkCellArray.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>
#include <vtkUnsignedCharArray.h>
#include <vtkCellData.h>
#include <vtkVertexGlyphFilter.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <pc/core/PerfLog.h>
#define PF_RENDER() do { pc::core::PerfScope pfRenderScope("VTK Render"); renderWindow()->Render(); } while (0)

namespace pc::render {

namespace {
void onCameraModified(vtkObject*, unsigned long, void* client, void*)
{
    emit static_cast<PointCloudView*>(client)->cameraChanged();
}

void onBoxEvent(vtkObject*, unsigned long eventId, void* client, void*)
{
    auto* v = static_cast<PointCloudView*>(client);
    if (eventId == vtkCommand::StartInteractionEvent)
        v->boxStarted();
    else
        v->boxInteraction(eventId == vtkCommand::EndInteractionEvent);
}

// Quader-Rahmen mit je einer eigenen Farbe fuer die sieben Griffe (sechs Flaechen und die Mitte).
class ClipBoxRep : public vtkBoxRepresentation {
public:
    static ClipBoxRep* New();
    vtkTypeMacro(ClipBoxRep, vtkBoxRepresentation);

    void setColors(const std::array<std::array<double, 3>, 7>& c)
    {
        for (size_t i = 0; i < 7; ++i)
            m_props[i]->SetColor(c[i][0], c[i][1], c[i][2]);
        Modified();
    }
    int RenderOpaqueGeometry(vtkViewport* vp) override
    {
        // Der Griff unter der Maus behaelt die Hervorhebung der Basisklasse, alle anderen bekommen ihre Farbe.
        for (int i = 0; i < 7; ++i)
            if (this->Handle[i] && this->Handle[i] != this->CurrentHandle)
                this->Handle[i]->SetProperty(m_props[static_cast<size_t>(i)]);
        return Superclass::RenderOpaqueGeometry(vp);
    }

protected:
    ClipBoxRep()
    {
        for (auto& p : m_props)
            p = vtkSmartPointer<vtkProperty>::New();
    }

private:
    vtkSmartPointer<vtkProperty> m_props[7];
};
vtkStandardNewMacro(ClipBoxRep);

// Kamerasteuerung: Drehen = Mitte, Verschieben = Rechts, Zoomen = Rad. Die linke Taste tut hier nichts (sie gehoert der
// Auswahl bzw. dem Begrenzungsquader). PointCloudView leitet die frei belegbaren Tasten als Mitte/Rechts hierher weiter.
class PfStyle : public vtkInteractorStyleTrackballCamera {
public:
    static PfStyle* New();
    vtkTypeMacro(PfStyle, vtkInteractorStyleTrackballCamera);
    void OnLeftButtonDown() override {}
    void OnLeftButtonUp() override {}
    void OnMiddleButtonDown() override { vtkInteractorStyleTrackballCamera::OnLeftButtonDown(); }   // Drehen
    void OnMiddleButtonUp() override { vtkInteractorStyleTrackballCamera::OnLeftButtonUp(); }
    void OnRightButtonDown() override { vtkInteractorStyleTrackballCamera::OnMiddleButtonDown(); }  // Verschieben
    void OnRightButtonUp() override { vtkInteractorStyleTrackballCamera::OnMiddleButtonUp(); }
};
vtkStandardNewMacro(PfStyle);

int modIndex(Qt::KeyboardModifiers m)
{
    m &= (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier);
    if (m == Qt::NoModifier) return 0;
    if (m == Qt::ControlModifier) return 1;
    if (m == Qt::ShiftModifier) return 2;
    if (m == Qt::AltModifier) return 3;
    return -1;
}
int buttonIndex(Qt::MouseButton b)
{
    return b == Qt::LeftButton ? 0 : b == Qt::MiddleButton ? 1 : b == Qt::RightButton ? 2 : -1;
}
}  // namespace

PointCloudView::PointCloudView(QWidget* parent) : QVTKOpenGLNativeWidget(parent)
{
    setProperty("helpTopic", QStringLiteral("ansicht"));      // F1 (Hilfe)
    m_window = vtkSmartPointer<vtkGenericOpenGLRenderWindow>::New();
    setRenderWindow(m_window);
    m_renderer = vtkSmartPointer<vtkRenderer>::New();
    m_renderer->SetBackground(0.12, 0.12, 0.14);
    m_window->AddRenderer(m_renderer);
    if (m_window->GetInteractor()) {
        vtkNew<PfStyle> style;
        m_window->GetInteractor()->SetInteractorStyle(style);
    }
    m_actor = vtkSmartPointer<vtkActor>::New();
    m_actor->GetProperty()->SetPointSize(2.0f);
    m_clipPlanes = vtkSmartPointer<vtkPlaneCollection>::New();
    // Kamera beobachten: die Anzeige laedt je nach Blickpunkt andere Octree-Knoten nach.
    m_cameraObserver = vtkSmartPointer<vtkCallbackCommand>::New();
    m_cameraObserver->SetClientData(this);
    m_cameraObserver->SetCallback(&onCameraModified);
    m_cameraTag = m_renderer->GetActiveCamera()->AddObserver(vtkCommand::ModifiedEvent, m_cameraObserver);
    // Navigationswuerfel oben rechts: dreht sich mit der Kamera, Klick richtet die Ansicht aus.
    m_cube = new ViewCube(this);
    connect(m_cube, &ViewCube::viewRequested, this, [this](double x, double y, double z) {
        const auto& R = m_frame;                       // Richtung im System -> Szene
        setViewDirection(R[0] * x + R[1] * y + R[2] * z, R[3] * x + R[4] * y + R[5] * z, R[6] * x + R[7] * y + R[8] * z);
    });
    connect(m_cube, &ViewCube::rotateRequested, this, &PointCloudView::rotateCamera);
    connect(this, &PointCloudView::cameraChanged, this, [this] { updateCube(); });
    connect(this, &PointCloudView::cameraChanged, this, [this] { if (m_gzVisible) updateGizmo(false); });
    placeCube();
    updateCube();
    // Der Actor kommt erst bei den ersten Daten in die Szene (ohne Mapper meldet VTK einen Fehler).
}

PointCloudView::~PointCloudView()
{
    if (m_boxObserver)
        m_boxObserver->SetClientData(nullptr);
    if (m_boxWidget)
        m_boxWidget->Off();
    if (m_renderer && m_cameraTag)
        m_renderer->GetActiveCamera()->RemoveObserver(m_cameraTag);
    if (m_cameraObserver)
        m_cameraObserver->SetClientData(nullptr);
}

void PointCloudView::setChunk(const core::PointCloudChunk& c)
{
    m_chunk = c;
    rebuild(false);
    {
        double bb[6];
        m_actor->GetBounds(bb);
        m_renderer->ResetCamera(bb);       // nur die Punkte, nicht die Horizontflaeche
    }
    PF_RENDER();
}

void PointCloudView::setScene(core::PointCloudChunk c, std::vector<base::Rgb8> colors,
                              ColorMode mode, bool resetCamera)
{
    m_chunk = std::move(c);
    m_stationColors = std::move(colors);
    m_mode = mode;
    rebuild(false);      // ein leerer Chunk blendet die Punkte aus; gezeichnet wird einmal unten
    if (resetCamera && m_chunk.pointCount())
        {
        double bb[6];
        m_actor->GetBounds(bb);
        m_renderer->ResetCamera(bb);       // nur die Punkte, nicht die Horizontflaeche
    }
    PF_RENDER();
}

void PointCloudView::setStationColors(std::vector<base::Rgb8> c)
{
    if (c.size() == m_stationColors.size() && std::equal(c.begin(), c.end(), m_stationColors.begin(),
                                                           [](const base::Rgb8& a, const base::Rgb8& b) { return a.r == b.r && a.g == b.g && a.b == b.b; }))
        return;
    m_stationColors = std::move(c);
    if (m_chunk.pointCount())
        rebuild();
}

void PointCloudView::setColorMode(ColorMode m)
{
    m_mode = m;
    if (m_chunk.pointCount())
        rebuild();
}

core::PointCloudChunk PointCloudView::visibleChunk() const
{
    const size_t n = m_chunk.pointCount();
    if (!m_hiddenMask || m_hiddenMask->size() != n)
        return m_chunk;
    const std::vector<uint8_t>& hid = *m_hiddenMask;
    core::PointCloudChunk o;
    o.origin = m_chunk.origin; o.bounds = m_chunk.bounds; o.lodLevel = m_chunk.lodLevel;
    size_t keep = 0;
    for (size_t i = 0; i < n; ++i)
        keep += hid[i] ? 0 : 1;
    o.xyz.reserve(3 * keep);
    const bool rgb = m_chunk.rgb.size() == 3 * n, inten = m_chunk.intensity.size() == n, st = m_chunk.stationIdx.size() == n,
               cls = m_chunk.classId.size() == n, nrm = m_chunk.normalRgb.size() == 3 * n;
    if (rgb) o.rgb.reserve(3 * keep);
    if (inten) o.intensity.reserve(keep);
    if (st) o.stationIdx.reserve(keep);
    if (cls) o.classId.reserve(keep);
    if (nrm) o.normalRgb.reserve(3 * keep);
    for (size_t i = 0; i < n; ++i) {
        if (hid[i])
            continue;
        o.xyz.insert(o.xyz.end(), m_chunk.xyz.begin() + 3 * i, m_chunk.xyz.begin() + 3 * i + 3);
        if (rgb) o.rgb.insert(o.rgb.end(), m_chunk.rgb.begin() + 3 * i, m_chunk.rgb.begin() + 3 * i + 3);
        if (inten) o.intensity.push_back(m_chunk.intensity[i]);
        if (st) o.stationIdx.push_back(m_chunk.stationIdx[i]);
        if (cls) o.classId.push_back(m_chunk.classId[i]);
        if (nrm) o.normalRgb.insert(o.normalRgb.end(), m_chunk.normalRgb.begin() + 3 * i, m_chunk.normalRgb.begin() + 3 * i + 3);
    }
    return o;
}

void PointCloudView::setHideHorizontal(bool on, double angleDeg)
{
    angleDeg = std::clamp(angleDeg, 1.0, 60.0);
    if (on == m_hideHorizontal && (!on || angleDeg == m_horizontalAngle))
        return;
    m_hideHorizontal = on;
    m_horizontalAngle = angleDeg;
    if (m_chunk.pointCount())
        rebuild();
    emit visibilityFilterChanged();
}

void PointCloudView::setHideNoNormal(bool on)
{
    if (on == m_hideNoNormal)
        return;
    m_hideNoNormal = on;
    if (m_chunk.pointCount())
        rebuild();
    emit visibilityFilterChanged();
}

void PointCloudView::setHiddenClasses(uint32_t mask, bool doRebuild)
{
    if (mask == m_hiddenClasses)
        return;
    m_hiddenClasses = mask;
    if (doRebuild && m_chunk.pointCount())
        rebuild();
    if (doRebuild)
        emit visibilityFilterChanged();
}

void PointCloudView::setSelectionVolumes(std::vector<std::vector<std::array<double, 4>>> volumes, bool doRebuild)
{
    if (volumes == m_selVolumes)
        return;
    m_selVolumes = std::move(volumes);
    if (doRebuild && m_chunk.pointCount())
        rebuild();
}

void PointCloudView::setClassColors(const std::array<std::array<uint8_t, 3>, 6>& colors)
{
    if (colors == m_classColors)
        return;
    m_classColors = colors;
    if (m_mode == ColorMode::Class && m_chunk.pointCount())
        rebuild();
}

void PointCloudView::setPointSize(float px)
{
    m_actor->GetProperty()->SetPointSize(px);
    PF_RENDER();
}

void PointCloudView::placeCube()
{
    if (!m_cube)
        return;
    m_cube->setFixedSize(m_cubeSize, m_cubeSize);
    m_cube->move(std::max(0, width() - m_cubeSize - 8), 8);
    m_cube->raise();
}

namespace {
// Durchsichtige Schicht ueber der 3D-Ansicht, die die Nummern der Ziele zeichnet.
class TargetOverlay : public QWidget {
public:
    explicit TargetOverlay(QWidget* parent) : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setAttribute(Qt::WA_TranslucentBackground);
    }
    std::function<void(QPainter&)> draw;
protected:
    void paintEvent(QPaintEvent*) override
    {
        if (!draw)
            return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        draw(p);
    }
};
}  // namespace

void PointCloudView::resizeEvent(QResizeEvent* e)
{
    QVTKOpenGLNativeWidget::resizeEvent(e);
    placeCube();
    if (m_targetOverlay) {
        m_targetOverlay->setGeometry(rect());
        m_targetOverlay->raise();
    }
    if (m_axesOverlay) {
        m_axesOverlay->setGeometry(rect());
        m_axesOverlay->raise();
    }
}

bool PointCloudView::toScreen(const std::array<double, 3>& p, QPointF& out, double& depth) const
{
    const CameraState cs = cameraState();
    const auto& M = cs.viewProj;
    const double cw = M[12] * p[0] + M[13] * p[1] + M[14] * p[2] + M[15];
    if (cw <= 1e-12)
        return false;
    depth = (M[8] * p[0] + M[9] * p[1] + M[10] * p[2] + M[11]) / cw;
    if (depth < -1.0 || depth > 1.0)
        return false;
    const double W = std::max(1, width()), H = std::max(1, height());
    out = QPointF(((M[0] * p[0] + M[1] * p[1] + M[2] * p[2] + M[3]) / cw + 1.0) * 0.5 * W,
                  (1.0 - (M[4] * p[0] + M[5] * p[1] + M[6] * p[2] + M[7]) / cw) * 0.5 * H);
    return true;
}

QString PointCloudView::targetAt(const QPointF& p) const
{
    QString best;
    double bestZ = 1e30;
    for (size_t i = 0; i < m_tgtCenters.size() && i < m_tgtIds.size(); ++i) {
        QPointF s;
        double z = 0;
        if (!toScreen(m_tgtCenters[i], s, z) || z >= bestZ)
            continue;
        if (std::hypot(s.x() - p.x(), s.y() - p.y()) <= 14.0) {
            bestZ = z;
            best = m_tgtIds[i];
        }
    }
    return best;
}

void PointCloudView::setTargetLabels(std::vector<QString> ids, std::vector<QString> labels)
{
    m_tgtIds = std::move(ids);
    m_tgtLabels = std::move(labels);
    if (!m_targetOverlay) {
        auto* ov = new TargetOverlay(this);
        ov->draw = [this](QPainter& p) {
            QFont f = p.font();
            f.setBold(true);
            f.setPointSizeF(std::max(9.0, f.pointSizeF()));
            p.setFont(f);
            for (size_t i = 0; i < m_tgtCenters.size() && i < m_tgtLabels.size(); ++i) {
                if (m_tgtLabels[i].isEmpty())
                    continue;
                QPointF s;
                double z = 0;
                if (!toScreen(m_tgtCenters[i], s, z))
                    continue;
                const QPointF at = s + QPointF(10, -8);
                p.setPen(QColor(0, 0, 0, 220));                       // dunkler Rand: auf hellem und dunklem Grund lesbar
                for (const QPointF& d : {QPointF(-1, 0), QPointF(1, 0), QPointF(0, -1), QPointF(0, 1)})
                    p.drawText(at + d, m_tgtLabels[i]);
                p.setPen(QColor(255, 240, 80));
                p.drawText(at, m_tgtLabels[i]);
            }
        };
        m_targetOverlay = ov;
        m_targetOverlay->setGeometry(rect());
        connect(this, &PointCloudView::cameraChanged, m_targetOverlay, qOverload<>(&QWidget::update));
        m_targetOverlay->show();
    }
    m_targetOverlay->raise();
    m_targetOverlay->update();
}

// Koordinatenkreuz: drei Achsen vom Ursprung des aktiven Koordinatensystems (X rot, Y gruen, Z blau) als Ueberlagerung.
void PointCloudView::setCoordinateAxes(bool visible, const std::array<double, 3>& originScene, double yawRad, double length, double pitchRad, double rollRad)
{
    m_axesOn = visible;
    m_axesOrigin = originScene;
    m_axesYaw = yawRad;
    m_axesPitch = pitchRad;
    m_axesRoll = rollRad;
    m_axesLen = std::max(0.05, length);
    if (!m_axesOverlay) {
        if (!visible)
            return;
        auto* ov = new TargetOverlay(this);
        ov->draw = [this](QPainter& p) {
            if (!m_axesOn)
                return;
            const double ca = std::cos(m_axesYaw), sa = std::sin(m_axesYaw), cb = std::cos(m_axesPitch), sb = std::sin(m_axesPitch),
                         cg = std::cos(m_axesRoll), sg = std::sin(m_axesRoll), L = m_axesLen;
            const std::array<double, 3> O = m_axesOrigin;
            struct Ax { std::array<double, 3> dir; QColor col; const char* name; };
            const Ax axes[3] = {{{ca * cb, sa * cb, -sb}, QColor(235, 70, 70), "X"},
                                {{ca * sb * sg - sa * cg, sa * sb * sg + ca * cg, cb * sg}, QColor(80, 205, 80), "Y"},
                                {{ca * sb * cg + sa * sg, sa * sb * cg - ca * sg, cb * cg}, QColor(90, 140, 255), "Z"}};
            QPointF o;
            double zo = 0;
            if (!toScreen(O, o, zo))
                return;
            QFont f = p.font();
            f.setBold(true);
            f.setPointSizeF(std::max(10.0, f.pointSizeF()));
            p.setFont(f);
            for (const Ax& a : axes) {
                QPointF e;
                double ze = 0;
                if (!toScreen({O[0] + a.dir[0] * L, O[1] + a.dir[1] * L, O[2] + a.dir[2] * L}, e, ze))
                    continue;
                p.setPen(QPen(QColor(0, 0, 0, 200), 5.0, Qt::SolidLine, Qt::RoundCap));     // dunkler Rand
                p.drawLine(o, e);
                p.setPen(QPen(a.col, 3.0, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(o, e);
                const double dx = e.x() - o.x(), dy = e.y() - o.y(), len = std::hypot(dx, dy);
                if (len > 6.0) {                                                            // Pfeilspitze
                    const QPointF d(dx / len, dy / len), n(-d.y(), d.x());
                    QPolygonF head;
                    head << e + d * 4.0 << e - d * 10.0 + n * 5.0 << e - d * 10.0 - n * 5.0;
                    p.setPen(QPen(QColor(0, 0, 0, 200), 1.0));
                    p.setBrush(a.col);
                    p.drawPolygon(head);
                    p.setBrush(Qt::NoBrush);
                }
                const QPointF at = e + QPointF(8, -6);
                p.setPen(QColor(0, 0, 0, 220));
                for (const QPointF& d2 : {QPointF(-1, 0), QPointF(1, 0), QPointF(0, -1), QPointF(0, 1)})
                    p.drawText(at + d2, QString::fromLatin1(a.name));
                p.setPen(a.col.lighter(125));
                p.drawText(at, QString::fromLatin1(a.name));
            }
            p.setPen(QPen(QColor(0, 0, 0, 200), 1.0));
            p.setBrush(QColor(255, 255, 255));
            p.drawEllipse(o, 3.5, 3.5);
        };
        m_axesOverlay = ov;
        m_axesOverlay->setGeometry(rect());
        connect(this, &PointCloudView::cameraChanged, m_axesOverlay, qOverload<>(&QWidget::update));
        m_axesOverlay->show();
    }
    m_axesOverlay->raise();
    m_axesOverlay->update();
}

void PointCloudView::setPointPickMode(bool on)
{
    m_pointPick = on;
    m_ppValid = false;
    setCursor(on ? QCursor(Qt::CrossCursor) : baseCursor());
    if (on)
        setFocus();
}

void PointCloudView::wheelEvent(QWheelEvent* e)
{
    if (!m_zoomToCursor) {
        QVTKOpenGLNativeWidget::wheelEvent(e);
        return;
    }
    const double steps = e->angleDelta().y() / 120.0;
    if (steps == 0.0) {
        QVTKOpenGLNativeWidget::wheelEvent(e);
        return;
    }
    const double f = std::pow(1.15, steps);              // > 1: hineinzoomen
    vtkCamera* cam = m_renderer->GetActiveCamera();
    const double W = std::max(1, width()), H = std::max(1, height());
    const double nx = 2.0 * e->position().x() / W - 1.0, ny = 1.0 - 2.0 * e->position().y() / H;   // -1..1, y nach oben
    double pos[3], foc[3], up[3];
    cam->GetPosition(pos);
    cam->GetFocalPoint(foc);
    cam->GetViewUp(up);
    double d[3] = {foc[0] - pos[0], foc[1] - pos[1], foc[2] - pos[2]};
    const double dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (dist < 1e-12) {
        QVTKOpenGLNativeWidget::wheelEvent(e);
        return;
    }
    for (double& v : d) v /= dist;
    double right[3] = {d[1] * up[2] - d[2] * up[1], d[2] * up[0] - d[0] * up[2], d[0] * up[1] - d[1] * up[0]};
    const double rl = std::sqrt(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
    for (double& v : right) v /= std::max(rl, 1e-12);
    double upn[3] = {right[1] * d[2] - right[2] * d[1], right[2] * d[0] - right[0] * d[2], right[0] * d[1] - right[1] * d[0]};
    const double aspect = W / H;
    double t[3];                                           // Verschiebung von Kamera und Blickpunkt
    if (cam->GetParallelProjection()) {
        const double s = cam->GetParallelScale(), s2 = std::clamp(s / f, 1e-6, 1e12);
        for (int k = 0; k < 3; ++k)
            t[k] = right[k] * nx * aspect * (s - s2) + upn[k] * ny * (s - s2);
        cam->SetParallelScale(s2);
    } else {
        // Strahl durch den Mauszeiger
        const double th = std::tan(cam->GetViewAngle() * 0.5 * 3.14159265358979323846 / 180.0);
        double ray[3];
        for (int k = 0; k < 3; ++k)
            ray[k] = d[k] + right[k] * nx * aspect * th + upn[k] * ny * th;
        double target[3];
        double hit[3];
        if (pickPivot(e->position(), hit)) {
            for (int k = 0; k < 3; ++k) target[k] = hit[k];
        } else {                                           // kein Punkt: Punkt auf der Strahlebene durch den Blickpunkt
            const double rd = ray[0] * d[0] + ray[1] * d[1] + ray[2] * d[2];
            for (int k = 0; k < 3; ++k) target[k] = pos[k] + ray[k] * (dist / std::max(rd, 1e-12));
        }
        const double a = 1.0 - 1.0 / f;                     // Anteil des Weges zum Zielpunkt
        for (int k = 0; k < 3; ++k)
            t[k] = (target[k] - pos[k]) * a;
    }
    for (int k = 0; k < 3; ++k) { pos[k] += t[k]; foc[k] += t[k]; }
    cam->SetPosition(pos);
    cam->SetFocalPoint(foc);
    m_renderer->ResetCameraClippingRange();
    PF_RENDER();
    e->accept();
}

void PointCloudView::keyPressEvent(QKeyEvent* e)
{
    if (m_pointPick && e->key() == Qt::Key_Escape) {
        e->accept();
        emit pickCancelled();
        return;
    }
    QVTKOpenGLNativeWidget::keyPressEvent(e);
}

void PointCloudView::updateCube()
{
    if (!m_cube || m_cube->isHidden())
        return;
    vtkCamera* cam = m_renderer->GetActiveCamera();
    double p[3], f[3], u[3];
    cam->GetPosition(p);
    cam->GetFocalPoint(f);
    cam->GetViewUp(u);
    // VTK meldet auch reine Aenderungen des Clipping-Bereichs: nur neu zeichnen, wenn sich die Ausrichtung aendert.
    const std::array<double, 6> now{p[0] - f[0], p[1] - f[1], p[2] - f[2], u[0], u[1], u[2]};
    double diff = 0;
    for (size_t i = 0; i < 6; ++i)
        diff = std::max(diff, std::abs(now[i] - m_cubeLast[i]));
    if (diff < 1e-9 && m_cubeLast[0] + m_cubeLast[1] + m_cubeLast[2] != 0.0)
        return;
    m_cubeLast = now;
    const auto& R = m_frame;                           // Szene -> System: R^T
    auto toLocal = [&R](double x, double y, double z) {
        return std::array<double, 3>{R[0] * x + R[3] * y + R[6] * z, R[1] * x + R[4] * y + R[7] * z, R[2] * x + R[5] * y + R[8] * z};
    };
    m_cube->setOrientation(toLocal(now[0], now[1], now[2]), toLocal(now[3], now[4], now[5]));
}

bool PointCloudView::pointBounds(std::array<double, 6>& out) const
{
    const size_t n = m_chunk.pointCount();
    if (n == 0)
        return false;
    out = {1e300, -1e300, 1e300, -1e300, 1e300, -1e300};
    for (size_t i = 0; i < n; ++i)
        for (size_t k = 0; k < 3; ++k) {
            const double v = m_chunk.xyz[3 * i + k];
            if (!std::isfinite(v))
                continue;
            out[2 * k] = std::min(out[2 * k], v);
            out[2 * k + 1] = std::max(out[2 * k + 1], v);
        }
    return out[1] >= out[0] && out[3] >= out[2] && out[5] >= out[4];
}

void PointCloudView::setViewFrame(double yaw, double pitch, double roll)
{
    const double ca = std::cos(yaw), sa = std::sin(yaw), cb = std::cos(pitch), sb = std::sin(pitch), cg = std::cos(roll), sg = std::sin(roll);
    m_frame = {ca * cb, ca * sb * sg - sa * cg, ca * sb * cg + sa * sg,
               sa * cb, sa * sb * sg + ca * cg, sa * sb * cg - ca * sg,
               -sb,     cb * sg,                cb * cg};
    m_cubeLast = {};
    updateCube();
}

void PointCloudView::setCubeVisible(bool visible)
{
    if (!m_cube)
        return;
    m_cube->setVisible(visible);
    updateCube();
}

void PointCloudView::setCubeSize(int px)
{
    m_cubeSize = std::clamp(px, 60, 300);
    placeCube();
}

// Dreht die Kamera ins Lot (kein Kippen zur Seite): Hochrichtung = Z, ausser bei (fast) senkrechtem Blick.
void PointCloudView::setTurntable(bool on)
{
    if (on == m_turntable)
        return;
    m_turntable = on;
    if (!on || !m_renderer)
        return;
    vtkCamera* cam = m_renderer->GetActiveCamera();
    double pos[3], foc[3];
    cam->GetPosition(pos);
    cam->GetFocalPoint(foc);
    double d[3] = {foc[0] - pos[0], foc[1] - pos[1], foc[2] - pos[2]};
    const double len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (len < 1e-12 || std::fabs(d[2]) / len > 0.9998)
        return;                                   // Blick senkrecht: Hochrichtung bleibt, wie sie ist
    cam->SetViewUp(0, 0, 1);
    cam->OrthogonalizeViewUp();
    m_renderer->ResetCameraClippingRange();
    PF_RENDER();
}

void PointCloudView::rotateCamera(double dx, double dy)
{
    vtkCamera* cam = m_renderer->GetActiveCamera();
    constexpr double kDegPerPixel = 0.4;
    if (m_turntable) {
        // Azimut um die Z-Achse, Elevation um die waagerechte Bildschirmachse, nicht ueber die Pole hinaus
        double pos[3], foc[3];
        cam->GetPosition(pos);
        cam->GetFocalPoint(foc);
        const double len = std::max(1e-12, std::sqrt((pos[0] - foc[0]) * (pos[0] - foc[0]) + (pos[1] - foc[1]) * (pos[1] - foc[1]) +
                                                      (pos[2] - foc[2]) * (pos[2] - foc[2])));
        const double e0 = std::asin(std::clamp((pos[2] - foc[2]) / len, -1.0, 1.0)) * 180.0 / 3.14159265358979323846;   // Hoehenwinkel der Kamera
        const double e1 = std::clamp(e0 + dy * kDegPerPixel, -89.0, 89.0);
        if (std::fabs(e0) < 89.9)
            cam->SetViewUp(0, 0, 1);
        cam->Azimuth(-dx * kDegPerPixel);
        cam->Elevation(e1 - e0);
        if (std::fabs(e1) < 89.9)
            cam->SetViewUp(0, 0, 1);
        cam->OrthogonalizeViewUp();
        m_renderer->ResetCameraClippingRange();
        PF_RENDER();
        return;
    }
    cam->Azimuth(-dx * kDegPerPixel);
    cam->Elevation(dy * kDegPerPixel);       // wie vtkInteractorStyleTrackballCamera (Bildschirm-y zeigt dort nach oben)
    cam->OrthogonalizeViewUp();
    m_renderer->ResetCameraClippingRange();
    PF_RENDER();
}

// ---- Schnittebenen -------------------------------------------------------------------------------------------------

namespace {
// Kleine Richtungspfeile an den vier Ecken einer Schnittebene: Pfeilspitze liegt auf der Ecke, der Schaft kommt von hinten (gegen die Blickrichtung).
void fillCornerArrows(vtkActor* act, const std::array<std::array<double, 3>, 4>& corners, const std::array<double, 3>& dir, double len,
                      const std::array<double, 3>& color)
{
    const double dl = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (dl < 1e-9 || len <= 0) {
        act->SetVisibility(false);
        return;
    }
    const double d[3] = {dir[0] / dl, dir[1] / dl, dir[2] / dl};
    const double ref[3] = {std::fabs(d[2]) > 0.9 ? 1.0 : 0.0, 0.0, std::fabs(d[2]) > 0.9 ? 0.0 : 1.0};
    double p1[3] = {d[1] * ref[2] - d[2] * ref[1], d[2] * ref[0] - d[0] * ref[2], d[0] * ref[1] - d[1] * ref[0]};
    const double pl = std::sqrt(p1[0] * p1[0] + p1[1] * p1[1] + p1[2] * p1[2]);
    for (double& c : p1) c /= pl;
    const double p2[3] = {d[1] * p1[2] - d[2] * p1[1], d[2] * p1[0] - d[0] * p1[2], d[0] * p1[1] - d[1] * p1[0]};
    const double h = 0.3 * len;
    vtkNew<vtkPoints> pts;
    vtkNew<vtkCellArray> lines;
    for (const auto& c : corners) {
        const vtkIdType b = pts->GetNumberOfPoints();
        pts->InsertNextPoint(c[0] - d[0] * len, c[1] - d[1] * len, c[2] - d[2] * len);      // 0: Schaftanfang
        pts->InsertNextPoint(c[0], c[1], c[2]);                                             // 1: Spitze auf der Ecke
        for (int s = 0; s < 4; ++s) {
            const double* q = (s < 2) ? p1 : p2;
            const double sg = (s % 2 == 0) ? 1.0 : -1.0;
            pts->InsertNextPoint(c[0] - d[0] * h + sg * q[0] * 0.5 * h, c[1] - d[1] * h + sg * q[1] * 0.5 * h, c[2] - d[2] * h + sg * q[2] * 0.5 * h);
        }
        const vtkIdType shaft[2] = {b, b + 1};
        lines->InsertNextCell(2, shaft);
        for (vtkIdType k = 2; k < 6; ++k) {
            const vtkIdType head[2] = {b + 1, b + k};
            lines->InsertNextCell(2, head);
        }
    }
    vtkNew<vtkPolyData> poly;
    poly->SetPoints(pts);
    poly->SetLines(lines);
    vtkNew<vtkPolyDataMapper> m;
    m->SetInputData(poly);
    act->SetMapper(m);
    act->GetProperty()->SetColor(color[0], color[1], color[2]);
    act->SetVisibility(true);
}
}  // namespace

void PointCloudView::clearSectionActors()
{
    for (SectionActors& a : m_secActors) {
        if (a.fill) m_renderer->RemoveActor(a.fill);
        if (a.edges) m_renderer->RemoveActor(a.edges);
        if (a.grip) m_renderer->RemoveActor(a.grip);
        if (a.balls) m_renderer->RemoveActor(a.balls);
        if (a.thickBalls) m_renderer->RemoveActor(a.thickBalls);
        if (a.arrows) m_renderer->RemoveActor(a.arrows);
    }
    m_secActors.clear();
}

// Flaeche, Rand (Ebene und Scheibe) und Pfeil eines Schnitts neu zeichnen.
void PointCloudView::buildSectionActor(size_t i)
{
    const SectionPlane& p = m_secPlanes[i];
    SectionActors& a = m_secActors[i];
    if (!a.fill) {
        a.fill = vtkSmartPointer<vtkActor>::New();
        a.edges = vtkSmartPointer<vtkActor>::New();
        a.grip = vtkSmartPointer<vtkActor>::New();
        for (auto* act : {a.fill.GetPointer(), a.edges.GetPointer(), a.grip.GetPointer()}) {
            act->GetProperty()->SetLighting(false);
            act->GetProperty()->BackfaceCullingOff();
            act->PickableOff();
            m_renderer->AddActor(act);
        }
        // Kugeln als Griffe (bildschirmkonstant): Ausdehnung (Seiten und Ecken) und Schnittbreite (oben/unten)
        a.balls = vtkSmartPointer<vtkActor>::New();
        a.thickBalls = vtkSmartPointer<vtkActor>::New();
        for (auto* act : {a.balls.GetPointer(), a.thickBalls.GetPointer()}) {
            act->GetProperty()->SetLighting(false);
            act->GetProperty()->SetRenderPointsAsSpheres(true);
            act->PickableOff();
            m_renderer->AddActor(act);
        }
        a.balls->GetProperty()->SetPointSize(15.0f);
        a.thickBalls->GetProperty()->SetPointSize(15.0f);
        a.arrows = vtkSmartPointer<vtkActor>::New();
        a.arrows->GetProperty()->SetLighting(false);
        a.arrows->GetProperty()->SetLineWidth(3.0f);
        a.arrows->PickableOff();
        m_renderer->AddActor(a.arrows);
        a.fill->GetProperty()->SetOpacity(0.16);
        a.edges->GetProperty()->SetLineWidth(2.0f);
        a.grip->GetProperty()->SetLineWidth(4.0f);
    }
    const double x0 = p.extent[0], x1 = p.extent[1], y0 = p.extent[2], y1 = p.extent[3];
    const double cx = 0.5 * (x0 + x1), cy = 0.5 * (y0 + y1);
    const double zl = p.z - 0.5 * p.thickness, zu = p.z + 0.5 * p.thickness;
    fillCornerArrows(a.arrows, {{{x0, y0, p.z}, {x1, y0, p.z}, {x1, y1, p.z}, {x0, y1, p.z}}}, p.viewDir,
                     p.arrowLen * std::min(x1 - x0, y1 - y0), p.color);
    {   // Flaeche
        vtkNew<vtkPoints> pts;
        pts->InsertNextPoint(x0, y0, p.z); pts->InsertNextPoint(x1, y0, p.z);
        pts->InsertNextPoint(x1, y1, p.z); pts->InsertNextPoint(x0, y1, p.z);
        vtkNew<vtkCellArray> cells;
        const vtkIdType quad[4] = {0, 1, 2, 3};
        cells->InsertNextCell(4, quad);
        vtkNew<vtkPolyData> poly;
        poly->SetPoints(pts);
        poly->SetPolys(cells);
        vtkNew<vtkPolyDataMapper> m;
        m->SetInputData(poly);
        a.fill->SetMapper(m);
        a.fill->GetProperty()->SetColor(p.color[0], p.color[1], p.color[2]);
    }
    {   // Rand: Rechteck in der Ebene und die beiden Begrenzungen der Scheibe
        vtkNew<vtkPoints> pts;
        vtkNew<vtkCellArray> lines;
        auto rect = [&](double z) {
            const vtkIdType b = pts->GetNumberOfPoints();
            pts->InsertNextPoint(x0, y0, z); pts->InsertNextPoint(x1, y0, z);
            pts->InsertNextPoint(x1, y1, z); pts->InsertNextPoint(x0, y1, z);
            for (int k = 0; k < 4; ++k) {
                const vtkIdType ids[2] = {b + k, b + (k + 1) % 4};
                lines->InsertNextCell(2, ids);
            }
        };
        rect(p.z);
        if (p.thickness > 1e-6) { rect(zl); rect(zu); }
        vtkNew<vtkPolyData> poly;
        poly->SetPoints(pts);
        poly->SetLines(lines);
        vtkNew<vtkPolyDataMapper> m;
        m->SetInputData(poly);
        a.edges->SetMapper(m);
        a.edges->GetProperty()->SetColor(p.color[0], p.color[1], p.color[2]);
    }
    {   // Kugeln: Seitenmitten und Ecken (Ausdehnung), obere/untere Begrenzung der Scheibe (Breite)
        auto makeBalls = [&](const std::vector<std::array<double, 3>>& v, vtkActor* act, double r, double g, double b) {
            vtkNew<vtkPoints> pts;
            vtkNew<vtkCellArray> cells;
            for (const auto& q : v) {
                const vtkIdType id = pts->InsertNextPoint(q[0], q[1], q[2]);
                cells->InsertNextCell(1, &id);
            }
            vtkNew<vtkPolyData> poly;
            poly->SetPoints(pts);
            poly->SetVerts(cells);
            vtkNew<vtkPolyDataMapper> m;
            m->SetInputData(poly);
            act->SetMapper(m);
            act->GetProperty()->SetColor(r, g, b);
        };
        makeBalls({{cx, y0, p.z}, {x1, cy, p.z}, {cx, y1, p.z}, {x0, cy, p.z}, {x0, y0, p.z}, {x1, y0, p.z}, {x1, y1, p.z}, {x0, y1, p.z}},
                  a.balls, 1.0, 0.6, 0.15);
        makeBalls({{x1, cy, zu}, {x1, cy, zl}}, a.thickBalls, 0.3, 0.8, 1.0);
        a.thickBalls->SetVisibility(p.thickness > 1e-6);
    }
    {   // Pfeil nach oben aus der Mitte (Griff zum Verschieben)
        const double L = 0.18 * std::max({x1 - x0, y1 - y0, 1.0}), h = 0.25 * L;
        vtkNew<vtkPoints> pts;
        vtkNew<vtkCellArray> lines;
        pts->InsertNextPoint(cx, cy, p.z);                 // 0 Fuss
        pts->InsertNextPoint(cx, cy, p.z + L);             // 1 Spitze
        pts->InsertNextPoint(cx + 0.5 * h, cy, p.z + L - h);
        pts->InsertNextPoint(cx - 0.5 * h, cy, p.z + L - h);
        pts->InsertNextPoint(cx, cy + 0.5 * h, p.z + L - h);
        pts->InsertNextPoint(cx, cy - 0.5 * h, p.z + L - h);
        const vtkIdType shaft[2] = {0, 1};
        lines->InsertNextCell(2, shaft);
        for (vtkIdType k = 2; k < 6; ++k) {
            const vtkIdType head[2] = {1, k};
            lines->InsertNextCell(2, head);
        }
        vtkNew<vtkPolyData> poly;
        poly->SetPoints(pts);
        poly->SetLines(lines);
        vtkNew<vtkPolyDataMapper> m;
        m->SetInputData(poly);
        a.grip->SetMapper(m);
        a.grip->GetProperty()->SetColor(1.0, 0.85, 0.2);
    }
}

void PointCloudView::setSectionPlanes(std::vector<SectionPlane> planes, bool render)
{
    if (m_secDrag >= 0)
        return;                                            // waehrend des Ziehens nicht neu aufbauen
    clearSectionActors();
    m_secPlanes = std::move(planes);
    m_secActors.resize(m_secPlanes.size());
    for (size_t i = 0; i < m_secPlanes.size(); ++i)
        buildSectionActor(i);
    if (render)
        PF_RENDER();
}

bool PointCloudView::projectToScreen(double x, double y, double z, QPointF& out) const
{
    const CameraState cs = cameraState();
    const auto& M = cs.viewProj;
    const double cw = M[12] * x + M[13] * y + M[14] * z + M[15];
    if (cw <= 1e-12)
        return false;
    const double W = std::max(1, width()), H = std::max(1, height());
    out = QPointF(((M[0] * x + M[1] * y + M[2] * z + M[3]) / cw + 1.0) * 0.5 * W,
                  (1.0 - (M[4] * x + M[5] * y + M[6] * z + M[7]) / cw) * 0.5 * H);
    return true;
}

namespace {
double distToSegment(const QPointF& p, const QPointF& a, const QPointF& b)
{
    const double dx = b.x() - a.x(), dy = b.y() - a.y();
    const double l2 = dx * dx + dy * dy;
    double t = l2 > 1e-12 ? ((p.x() - a.x()) * dx + (p.y() - a.y()) * dy) / l2 : 0.0;
    t = std::clamp(t, 0.0, 1.0);
    const double qx = a.x() + t * dx - p.x(), qy = a.y() + t * dy - p.y();
    return std::sqrt(qx * qx + qy * qy);
}
}  // namespace

bool PointCloudView::secPlanePoint(const QPointF& p, double z, double& x, double& y) const
{
    double o[3], d[3];
    screenRay(p, o, d);
    if (std::fabs(d[2]) < 1e-9)
        return false;
    const double t = (z - o[2]) / d[2];
    if (t <= 0)
        return false;
    x = o[0] + t * d[0];
    y = o[1] + t * d[1];
    return true;
}

// Griffe eines Schnitts: Pfeil (Ebene in Z schieben), Raender und Ecken des Rechtecks in der Ebene (Ausdehnung aendern, wie beim
// Quader einer Ansicht), Raender der oberen und unteren Begrenzung der Scheibe (Schnittbreite aendern).
int PointCloudView::sectionHit(const QPointF& p, int* modeOut, int* maskOut, int* edgeOut) const
{
    constexpr double kTol = 8.0, kCorner = 14.0;
    int best = -1, bestMode = 0, bestMask = 0, bestEdge = 0;
    double bestD = kTol;
    auto offer = [&](size_t i, double d, int mode, int mask, int edge) {
        if (d < bestD) {
            bestD = d; best = static_cast<int>(i); bestMode = mode; bestMask = mask; bestEdge = edge;
        }
    };
    for (size_t i = 0; i < m_secPlanes.size(); ++i) {
        const SectionPlane& s = m_secPlanes[i];
        const double x0 = s.extent[0], x1 = s.extent[1], y0 = s.extent[2], y1 = s.extent[3];
        const double cx = 0.5 * (x0 + x1), cy = 0.5 * (y0 + y1);
        const double L = 0.18 * std::max({x1 - x0, y1 - y0, 1.0});
        QPointF a, b;
        if (projectToScreen(cx, cy, s.z, a) && projectToScreen(cx, cy, s.z + L, b))
            offer(i, distToSegment(p, a, b), 0, 0, 0);
        const double cxs[4] = {x0, x1, x1, x0}, cys[4] = {y0, y0, y1, y1};
        // Seiten: 0 = unten (y0), 1 = rechts (x1), 2 = oben (y1), 3 = links (x0)
        const int sideMask[4] = {4, 2, 8, 1};
        // Kugeln (gewinnen vor den Linien): Seitenmitten, Ecken, Schnittbreite
        {
            constexpr double kBall = 12.0;
            const double mx[4] = {cx, x1, cx, x0}, my[4] = {y0, cy, y1, cy};
            for (int k = 0; k < 4; ++k) {
                QPointF q;
                if (projectToScreen(mx[k], my[k], s.z, q)) {
                    const double d = std::hypot(p.x() - q.x(), p.y() - q.y());
                    if (d < kBall)
                        offer(i, d - 100.0, 1, sideMask[k], k);
                }
                QPointF cq;
                if (projectToScreen(cxs[k], cys[k], s.z, cq)) {
                    const double d = std::hypot(p.x() - cq.x(), p.y() - cq.y());
                    if (d < kBall)
                        offer(i, d - 100.0, 1, sideMask[k] | sideMask[(k + 3) % 4], 0);
                }
            }
            QPointF q0, qu, ql;
            if (s.thickness > 1e-6 && projectToScreen(x1, cy, s.z, q0) && projectToScreen(x1, cy, s.z + 0.5 * s.thickness, qu)
                && projectToScreen(x1, cy, s.z - 0.5 * s.thickness, ql)
                && std::hypot(qu.x() - q0.x(), qu.y() - q0.y()) > 2.0 * kBall) {     // nur wenn die Kugeln sich nicht ueberdecken
                const double du = std::hypot(p.x() - qu.x(), p.y() - qu.y()), dl = std::hypot(p.x() - ql.x(), p.y() - ql.y());
                if (du < kBall)
                    offer(i, du - 100.0, 2, 1, 1);
                if (dl < kBall)
                    offer(i, dl - 100.0, 2, 2, 1);
            }
        }
        // Ecken zuerst (zwei Seiten gleichzeitig)
        for (int k = 0; k < 4; ++k) {
            QPointF c;
            if (!projectToScreen(cxs[k], cys[k], s.z, c))
                continue;
            if (std::hypot(p.x() - c.x(), p.y() - c.y()) < kCorner)
                offer(i, 0.0, 1, sideMask[k] | sideMask[(k + 3) % 4], 0);       // Ecke gewinnt vor den Raendern
        }
        for (int k = 0; k < 4; ++k) {
            QPointF e0, e1;
            if (!projectToScreen(cxs[k], cys[k], s.z, e0) || !projectToScreen(cxs[(k + 1) % 4], cys[(k + 1) % 4], s.z, e1))
                continue;
            offer(i, distToSegment(p, e0, e1), 1, sideMask[k], k);
        }
        // Begrenzungen der Scheibe: nur wenn deutlich naeher als alles andere (bei sehr duenner Scheibe fallen sie mit der Ebene zusammen)
        if (s.thickness > 1e-6) {
            double slabD = 1e300;
            int slabMask = 0, slabEdge = 0;
            for (int level = 0; level < 2; ++level) {
                const double z = level == 0 ? s.z + 0.5 * s.thickness : s.z - 0.5 * s.thickness;
                for (int k = 0; k < 4; ++k) {
                    QPointF e0, e1;
                    if (!projectToScreen(cxs[k], cys[k], z, e0) || !projectToScreen(cxs[(k + 1) % 4], cys[(k + 1) % 4], z, e1))
                        continue;
                    const double d = distToSegment(p, e0, e1);
                    if (d < slabD) {
                        slabD = d; slabMask = level == 0 ? 1 : 2; slabEdge = k;
                    }
                }
            }
            if (slabD < kTol && slabD + 2.0 < bestD) {
                bestD = slabD; best = static_cast<int>(i); bestMode = 2; bestMask = slabMask; bestEdge = slabEdge;
            }
        }
    }
    if (modeOut) *modeOut = bestMode;
    if (maskOut) *maskOut = bestMask;
    if (edgeOut) *edgeOut = bestEdge;
    return best;
}

int PointCloudView::sectionPlaneAt(const QPointF& p) const
{
    if (m_secPlanes.empty())
        return -1;
    double o[3], d[3];
    screenRay(p, o, d);
    int best = -1;
    double bestT = 1e300;
    for (size_t i = 0; i < m_secPlanes.size(); ++i) {
        const SectionPlane& s = m_secPlanes[i];
        if (std::fabs(d[2]) < 1e-9)
            continue;
        const double t = (s.z - o[2]) / d[2];
        if (t <= 0 || t >= bestT)
            continue;
        const double x = o[0] + t * d[0], y = o[1] + t * d[1];
        if (x >= s.extent[0] && x <= s.extent[1] && y >= s.extent[2] && y <= s.extent[3]) {
            bestT = t;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// ---- Senkrechte Schnittebenen --------------------------------------------------------------------------------------

namespace {
struct VGeo {
    double tx, ty, nx, ny;      // Richtung der Schnittlinie t und Normale n (waagerecht)
    double um, zm, len, hgt;    // Mitte der Flaeche in u/z, Laenge, Hoehe
    double px, py;              // Drehpunkt (Mitte der Flaeche am Boden-Niveau, waagerecht)
};
VGeo vgeo(const PointCloudView::VerticalPlane& v)
{
    VGeo g{};
    g.tx = std::cos(v.azimuth); g.ty = std::sin(v.azimuth);
    g.nx = -g.ty; g.ny = g.tx;
    g.um = 0.5 * (v.u0 + v.u1); g.zm = 0.5 * (v.z0 + v.z1);
    g.len = v.u1 - v.u0; g.hgt = v.z1 - v.z0;
    g.px = v.cx + g.um * g.tx; g.py = v.cy + g.um * g.ty;
    return g;
}
// Weltpunkt zu (u, z) der Ebene (u vom Mittelpunkt cx, cy aus)
std::array<double, 3> vpoint(const PointCloudView::VerticalPlane& v, const VGeo& g, double u, double z, double offN = 0.0)
{
    return {v.cx + u * g.tx + offN * g.nx, v.cy + u * g.ty + offN * g.ny, z};
}
}  // namespace

void PointCloudView::clearVerticalActors()
{
    for (VerticalActors& a : m_vActors) {
        if (a.fill) m_renderer->RemoveActor(a.fill);
        if (a.edges) m_renderer->RemoveActor(a.edges);
        if (a.grip) m_renderer->RemoveActor(a.grip);
        if (a.balls) m_renderer->RemoveActor(a.balls);
        if (a.arrows) m_renderer->RemoveActor(a.arrows);
    }
    m_vActors.clear();
}

void PointCloudView::buildVerticalActor(size_t i)
{
    const VerticalPlane& v = m_vPlanes[i];
    VerticalActors& a = m_vActors[i];
    if (!a.fill) {
        a.fill = vtkSmartPointer<vtkActor>::New();
        a.edges = vtkSmartPointer<vtkActor>::New();
        a.grip = vtkSmartPointer<vtkActor>::New();
        a.balls = vtkSmartPointer<vtkActor>::New();
        for (auto* act : {a.fill.GetPointer(), a.edges.GetPointer(), a.grip.GetPointer(), a.balls.GetPointer()}) {
            act->GetProperty()->SetLighting(false);
            act->GetProperty()->BackfaceCullingOff();
            act->PickableOff();
            m_renderer->AddActor(act);
        }
        a.balls->GetProperty()->SetRenderPointsAsSpheres(true);
        a.balls->GetProperty()->SetPointSize(15.0f);
        a.arrows = vtkSmartPointer<vtkActor>::New();
        a.arrows->GetProperty()->SetLighting(false);
        a.arrows->GetProperty()->SetLineWidth(3.0f);
        a.arrows->PickableOff();
        m_renderer->AddActor(a.arrows);
        a.fill->GetProperty()->SetOpacity(0.16);
        a.edges->GetProperty()->SetLineWidth(2.0f);
        a.grip->GetProperty()->SetLineWidth(4.0f);
    }
    const VGeo g = vgeo(v);
    fillCornerArrows(a.arrows, {{vpoint(v, g, v.u0, v.z0), vpoint(v, g, v.u1, v.z0), vpoint(v, g, v.u1, v.z1), vpoint(v, g, v.u0, v.z1)}}, v.viewDir,
                     v.arrowLen * std::min(g.len, g.hgt), v.color);
    {   // Flaeche
        vtkNew<vtkPoints> pts;
        for (const auto& q : {vpoint(v, g, v.u0, v.z0), vpoint(v, g, v.u1, v.z0), vpoint(v, g, v.u1, v.z1), vpoint(v, g, v.u0, v.z1)})
            pts->InsertNextPoint(q[0], q[1], q[2]);
        vtkNew<vtkCellArray> cells;
        const vtkIdType quad[4] = {0, 1, 2, 3};
        cells->InsertNextCell(4, quad);
        vtkNew<vtkPolyData> poly;
        poly->SetPoints(pts);
        poly->SetPolys(cells);
        vtkNew<vtkPolyDataMapper> m;
        m->SetInputData(poly);
        a.fill->SetMapper(m);
        a.fill->GetProperty()->SetColor(v.color[0], v.color[1], v.color[2]);
    }
    {   // Rand: Rechteck in der Ebene und die beiden Begrenzungen der Scheibe
        vtkNew<vtkPoints> pts;
        vtkNew<vtkCellArray> lines;
        auto rect = [&](double off) {
            const vtkIdType b = pts->GetNumberOfPoints();
            for (const auto& q : {vpoint(v, g, v.u0, v.z0, off), vpoint(v, g, v.u1, v.z0, off), vpoint(v, g, v.u1, v.z1, off), vpoint(v, g, v.u0, v.z1, off)})
                pts->InsertNextPoint(q[0], q[1], q[2]);
            for (int k = 0; k < 4; ++k) {
                const vtkIdType ids[2] = {b + k, b + (k + 1) % 4};
                lines->InsertNextCell(2, ids);
            }
        };
        rect(0.0);
        if (v.thickness > 1e-6) { rect(0.5 * v.thickness); rect(-0.5 * v.thickness); }
        vtkNew<vtkPolyData> poly;
        poly->SetPoints(pts);
        poly->SetLines(lines);
        vtkNew<vtkPolyDataMapper> m;
        m->SetInputData(poly);
        a.edges->SetMapper(m);
        a.edges->GetProperty()->SetColor(v.color[0], v.color[1], v.color[2]);
    }
    {   // Pfeil quer zur Ebene (Griff zum Verschieben in Blickrichtung) und Stiel zur Drehkugel
        const double L = 0.25 * std::max(std::min(g.len, g.hgt * 2.0), 1.0), h = 0.25 * L;
        vtkNew<vtkPoints> pts;
        vtkNew<vtkCellArray> lines;
        const auto foot = vpoint(v, g, g.um, g.zm);
        auto at = [&](double along, double side, double up) {
            return std::array<double, 3>{foot[0] + along * g.nx + side * g.tx, foot[1] + along * g.ny + side * g.ty, foot[2] + up};
        };
        const auto a0 = at(0, 0, 0), a1 = at(L, 0, 0), a2 = at(L - h, 0.5 * h, 0), a3 = at(L - h, -0.5 * h, 0), a4 = at(L - h, 0, 0.5 * h),
                   a5 = at(L - h, 0, -0.5 * h);
        for (const auto& q : {a0, a1, a2, a3, a4, a5})
            pts->InsertNextPoint(q[0], q[1], q[2]);
        const vtkIdType shaft[2] = {0, 1};
        lines->InsertNextCell(2, shaft);
        for (vtkIdType k = 2; k < 6; ++k) {
            const vtkIdType head[2] = {1, k};
            lines->InsertNextCell(2, head);
        }
        const auto top = vpoint(v, g, g.um, v.z1), rot = vpoint(v, g, g.um, v.z1 + 0.12 * std::max(g.hgt, 1.0));
        const vtkIdType b = pts->InsertNextPoint(top[0], top[1], top[2]);
        pts->InsertNextPoint(rot[0], rot[1], rot[2]);
        const vtkIdType stem[2] = {b, b + 1};
        lines->InsertNextCell(2, stem);
        vtkNew<vtkPolyData> poly;
        poly->SetPoints(pts);
        poly->SetLines(lines);
        vtkNew<vtkPolyDataMapper> m;
        m->SetInputData(poly);
        a.grip->SetMapper(m);
        a.grip->GetProperty()->SetColor(1.0, 0.85, 0.2);
    }
    {   // Kugeln: Mitte, Drehen, Ausdehnung. Farben ueber Punktwolke je Gruppe nicht moeglich -> eine Farbe je Aktor; daher nur ein Aktor mit Skalaren
        vtkNew<vtkPoints> pts;
        vtkNew<vtkCellArray> cells;
        vtkNew<vtkUnsignedCharArray> col;
        col->SetNumberOfComponents(3);
        auto add = [&](const std::array<double, 3>& q, unsigned char r, unsigned char gr, unsigned char b) {
            const vtkIdType id = pts->InsertNextPoint(q[0], q[1], q[2]);
            cells->InsertNextCell(1, &id);
            col->InsertNextTuple3(r, gr, b);
        };
        const double qu = 0.25 * g.len;
        add(vpoint(v, g, g.um, g.zm), 60, 220, 255);                                                   // Mitte: verschieben
        add(vpoint(v, g, g.um, v.z1 + 0.12 * std::max(g.hgt, 1.0)), 90, 230, 90);                      // Drehen
        add(vpoint(v, g, v.u0, g.zm), 255, 150, 40);                                                   // u0
        add(vpoint(v, g, v.u1, g.zm), 255, 150, 40);                                                   // u1
        add(vpoint(v, g, g.um - qu, v.z0), 255, 150, 40);                                              // z0
        add(vpoint(v, g, g.um - qu, v.z1), 255, 150, 40);                                              // z1
        vtkNew<vtkPolyData> poly;
        poly->SetPoints(pts);
        poly->SetVerts(cells);
        poly->GetPointData()->SetScalars(col);
        vtkNew<vtkPolyDataMapper> m;
        m->SetInputData(poly);
        m->SetColorModeToDirectScalars();
        a.balls->SetMapper(m);
    }
}

void PointCloudView::setVerticalPlanes(std::vector<VerticalPlane> planes)
{
    if (m_vDrag >= 0 && (QGuiApplication::mouseButtons() & Qt::LeftButton))
        return;                                            // waehrend des Ziehens nicht neu aufbauen
    m_vDrag = -1;                                          // Zug ohne Loslassen (verlorenes Release-Ereignis) nicht haengen lassen
    m_vMode = 0;
    clearVerticalActors();
    m_vPlanes = std::move(planes);
    m_vActors.resize(m_vPlanes.size());
    for (size_t i = 0; i < m_vPlanes.size(); ++i)
        buildVerticalActor(i);
    PF_RENDER();
}

// Griff unter der Maus: 1 Mitte, 2 Pfeil, 3 Drehkugel, 4 Ausdehnung (mask 1 u0, 2 u1, 4 z0, 8 z1)
int PointCloudView::verticalHit(const QPointF& p, int* modeOut, int* maskOut) const
{
    constexpr double kBall = 12.0, kArrow = 8.0;
    int best = -1, bestMode = 0, bestMask = 0;
    double bestD = 1e300;
    auto offer = [&](size_t i, double d, int mode, int mask) {
        if (d < bestD) { bestD = d; best = static_cast<int>(i); bestMode = mode; bestMask = mask; }
    };
    for (size_t i = 0; i < m_vPlanes.size(); ++i) {
        const VerticalPlane& v = m_vPlanes[i];
        const VGeo g = vgeo(v);
        auto ball = [&](const std::array<double, 3>& q, int mode, int mask) {
            QPointF s;
            if (projectToScreen(q[0], q[1], q[2], s)) {
                const double d = std::hypot(p.x() - s.x(), p.y() - s.y());
                if (d < kBall)
                    offer(i, d - 100.0, mode, mask);      // Kugeln gewinnen vor dem Pfeil
            }
        };
        const double qu = 0.25 * g.len;
        ball(vpoint(v, g, g.um, v.z1 + 0.12 * std::max(g.hgt, 1.0)), 3, 0);
        ball(vpoint(v, g, g.um, g.zm), 1, 0);
        ball(vpoint(v, g, v.u0, g.zm), 4, 1);
        ball(vpoint(v, g, v.u1, g.zm), 4, 2);
        ball(vpoint(v, g, g.um - qu, v.z0), 4, 4);
        ball(vpoint(v, g, g.um - qu, v.z1), 4, 8);
        const double L = 0.25 * std::max(std::min(g.len, g.hgt * 2.0), 1.0);
        const auto foot = vpoint(v, g, g.um, g.zm);
        QPointF a, b;
        if (projectToScreen(foot[0], foot[1], foot[2], a) && projectToScreen(foot[0] + L * g.nx, foot[1] + L * g.ny, foot[2], b)) {
            const double d = distToSegment(p, a, b);
            if (d < kArrow)
                offer(i, d, 2, 0);
        }
    }
    if (modeOut) *modeOut = bestMode;
    if (maskOut) *maskOut = bestMask;
    return best;
}

int PointCloudView::verticalPlaneAt(const QPointF& p) const
{
    if (m_vPlanes.empty())
        return -1;
    double o[3], d[3];
    screenRay(p, o, d);
    int best = -1;
    double bestT = 1e300;
    for (size_t i = 0; i < m_vPlanes.size(); ++i) {
        const VerticalPlane& v = m_vPlanes[i];
        const VGeo g = vgeo(v);
        const double denom = d[0] * g.nx + d[1] * g.ny;
        if (std::fabs(denom) < 1e-9)
            continue;
        const double t = ((v.cx - o[0]) * g.nx + (v.cy - o[1]) * g.ny) / denom;
        if (t <= 0 || t >= bestT)
            continue;
        const double x = o[0] + t * d[0], y = o[1] + t * d[1], z = o[2] + t * d[2];
        const double u = (x - v.cx) * g.tx + (y - v.cy) * g.ty;
        if (u >= v.u0 && u <= v.u1 && z >= v.z0 && z <= v.z1) {
            bestT = t;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// Ziehen eines Griffs der senkrechten Ebene m_vDrag; berechnet aus dem Zustand beim Anfassen (m_vStart) und der Mausposition neu
bool PointCloudView::verticalDragTo(const QPointF& pos, bool finished)
{
    if (m_vDrag < 0 || static_cast<size_t>(m_vDrag) >= m_vPlanes.size())
        return false;
    VerticalPlane& v = m_vPlanes[static_cast<size_t>(m_vDrag)];
    const VerticalPlane& s0 = m_vStart;
    const VGeo g0 = vgeo(s0);
    bool changed = false;
    if (m_vMode == 1 || m_vMode == 2 || (m_vMode == 4 && (m_vMask & 3))) {
        double x = 0, y = 0;
        if (secPlanePoint(pos, g0.zm, x, y)) {
            if (m_vMode == 1) {
                v.cx = s0.cx + (x - m_vX0);
                v.cy = s0.cy + (y - m_vY0);
            } else if (m_vMode == 2) {
                const double sN = (x - m_vX0) * g0.nx + (y - m_vY0) * g0.ny;
                v.cx = s0.cx + sN * g0.nx;
                v.cy = s0.cy + sN * g0.ny;
            } else {
                constexpr double kMin = 0.05;
                const double u = (x - s0.cx) * g0.tx + (y - s0.cy) * g0.ty;
                if (m_vMask & 1) v.u0 = std::min(u, s0.u1 - kMin);
                if (m_vMask & 2) v.u1 = std::max(u, s0.u0 + kMin);
            }
            changed = true;
        }
    } else if (m_vMode == 3) {
        double x = 0, y = 0;
        const double zr = s0.z1 + 0.12 * std::max(g0.hgt, 1.0);
        if (secPlanePoint(pos, zr, x, y)) {
            double az = s0.azimuth + (std::atan2(y - g0.py, x - g0.px) - m_vAng0);
            // Einrasten bei 0, 90, 180, 270 Grad (+- 1,5 Grad)
            const double quarter = 1.5707963267948966, snap = 0.02617993877991494;
            const double nearest = m_vSnapBase + std::round((az - m_vSnapBase) / quarter) * quarter;
            if (std::fabs(az - nearest) < snap)
                az = nearest;
            v.azimuth = az;
            // Drehpunkt bleibt die Mitte der Flaeche
            const double tx = std::cos(az), ty = std::sin(az);
            v.cx = g0.px - g0.um * tx;
            v.cy = g0.py - g0.um * ty;
            changed = true;
        }
    } else if (m_vMode == 4) {                              // Hoehe: Sehstrahl mit der senkrechten Ebene schneiden
        double o[3], d[3];
        screenRay(pos, o, d);
        const double denom = d[0] * g0.nx + d[1] * g0.ny;
        if (std::fabs(denom) > 1e-6) {
            const double t = ((s0.cx - o[0]) * g0.nx + (s0.cy - o[1]) * g0.ny) / denom;
            if (t > 0) {
                constexpr double kMin = 0.05;
                const double z = o[2] + t * d[2];
                if (m_vMask & 4) v.z0 = std::min(z, s0.z1 - kMin);
                if (m_vMask & 8) v.z1 = std::max(z, s0.z0 + kMin);
                changed = true;
            }
        }
    }
    if (changed) {
        buildVerticalActor(static_cast<size_t>(m_vDrag));
        PF_RENDER();
        emit verticalEdited(v.id, v.cx, v.cy, v.azimuth, v.u0, v.u1, v.z0, v.z1, finished);
    }
    return changed;
}

void PointCloudView::setHorizon(bool visible, const std::array<double, 6>& b, int level, double opacity, double yawRad, double pitchRad, double rollRad)
{
    if (!visible) {
        if (m_horizonFill) m_horizonFill->VisibilityOff();
        if (m_horizonGrid) m_horizonGrid->VisibilityOff();
        PF_RENDER();
        return;
    }
    const double cx = 0.5 * (b[0] + b[1]), cy = 0.5 * (b[2] + b[3]);
    const bool rotated = yawRad != 0.0 || pitchRad != 0.0 || rollRad != 0.0;
    // etwas groesser als die Szene; bei gedrehtem System die Diagonale, damit die Szene in jeder Drehung bedeckt ist
    const double half = rotated ? 0.5 * std::max(std::hypot(b[1] - b[0], b[3] - b[2]), 1.0) * 1.1
                                : 0.5 * std::max({b[1] - b[0], b[3] - b[2], 1.0}) * 1.25;
    const double z = level <= 0 ? b[4] : (level == 1 ? 0.5 * (b[4] + b[5]) : b[5]);
    const double zGrid = 0.0005 * half;                                           // Gitter knapp ueber der Flaeche (lokal)
    constexpr int kCells = 20;

    auto makeFill = [&] {
        vtkNew<vtkPoints> pts;
        pts->InsertNextPoint(-half, -half, 0.0);
        pts->InsertNextPoint(half, -half, 0.0);
        pts->InsertNextPoint(half, half, 0.0);
        pts->InsertNextPoint(-half, half, 0.0);
        vtkNew<vtkCellArray> cells;
        const vtkIdType quad[4] = {0, 1, 2, 3};
        cells->InsertNextCell(4, quad);
        vtkNew<vtkPolyData> poly;
        poly->SetPoints(pts);
        poly->SetPolys(cells);
        return poly;
    };
    auto makeGrid = [&] {
        vtkNew<vtkPoints> pts;
        vtkNew<vtkCellArray> lines;
        for (int i = 0; i <= kCells; ++i) {
            const double t = -half + 2.0 * half * i / kCells;
            const vtkIdType a = pts->InsertNextPoint(t, -half, zGrid);
            const vtkIdType bb = pts->InsertNextPoint(t, half, zGrid);
            const vtkIdType ids1[2] = {a, bb};
            lines->InsertNextCell(2, ids1);
            const vtkIdType c = pts->InsertNextPoint(-half, t, zGrid);
            const vtkIdType d = pts->InsertNextPoint(half, t, zGrid);
            const vtkIdType ids2[2] = {c, d};
            lines->InsertNextCell(2, ids2);
        }
        vtkNew<vtkPolyData> poly;
        poly->SetPoints(pts);
        poly->SetLines(lines);
        return poly;
    };

    if (!m_horizonFill) {
        m_horizonFill = vtkSmartPointer<vtkActor>::New();
        m_horizonGrid = vtkSmartPointer<vtkActor>::New();
        m_horizonFill->GetProperty()->SetColor(0.45, 0.62, 0.85);
        m_horizonFill->GetProperty()->SetLighting(false);
        m_horizonFill->GetProperty()->BackfaceCullingOff();
        m_horizonGrid->GetProperty()->SetColor(0.80, 0.88, 1.0);
        m_horizonGrid->GetProperty()->SetLighting(false);
        m_horizonGrid->GetProperty()->SetLineWidth(1.0f);
        m_horizonFill->UseBoundsOff();           // die Flaeche darf den Clipping-Bereich der Kamera nicht aufblaehen (Punkte verschwanden beim Drehen)
        m_horizonGrid->UseBoundsOff();
        m_renderer->AddActor(m_horizonFill);
        m_renderer->AddActor(m_horizonGrid);
    }
    {
        vtkNew<vtkPolyDataMapper> m;
        m->SetInputData(makeFill());
        m_horizonFill->SetMapper(m);
        vtkNew<vtkPolyDataMapper> g;
        g->SetInputData(makeGrid());
        m_horizonGrid->SetMapper(g);
    }
    {   // Lage: Mitte der Szene, Achsen des Koordinatensystems
        const double ca = std::cos(yawRad), sa = std::sin(yawRad), cb = std::cos(pitchRad), sb = std::sin(pitchRad), cg = std::cos(rollRad), sg = std::sin(rollRad);
        const double R[9] = {ca * cb, ca * sb * sg - sa * cg, ca * sb * cg + sa * sg,
                             sa * cb, sa * sb * sg + ca * cg, sa * sb * cg - ca * sg,
                             -sb,     cb * sg,                cb * cg};
        vtkNew<vtkMatrix4x4> mat;
        mat->Identity();
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                mat->SetElement(r, c, R[3 * r + c]);
        mat->SetElement(0, 3, cx);
        mat->SetElement(1, 3, cy);
        mat->SetElement(2, 3, z);
        m_horizonFill->SetUserMatrix(mat);
        m_horizonGrid->SetUserMatrix(mat);
    }
    m_horizonFill->GetProperty()->SetOpacity(std::clamp(opacity, 0.02, 1.0));
    m_horizonGrid->GetProperty()->SetOpacity(std::clamp(opacity * 2.0, 0.05, 1.0));
    m_horizonFill->VisibilityOn();
    m_horizonGrid->VisibilityOn();
    PF_RENDER();
}

void PointCloudView::setStationSpheres(const std::vector<std::array<double, 3>>& centers,
                                       const std::vector<base::Rgb8>& colors, base::Rgb8 fixedColor,
                                       double diameter, double opacity, std::vector<int> stationIdx)
{
    m_sphereCenters = centers;
    m_sphereIdx = std::move(stationIdx);
    m_sphereDiam = diameter;
    if (centers.empty() || diameter <= 0) {
        if (m_sphereActor)
            m_sphereActor->VisibilityOff();
        PF_RENDER();
        return;
    }
    vtkNew<vtkPoints> pts;
    pts->SetNumberOfPoints(static_cast<vtkIdType>(centers.size()));
    for (size_t i = 0; i < centers.size(); ++i)
        pts->SetPoint(static_cast<vtkIdType>(i), centers[i][0], centers[i][1], centers[i][2]);
    vtkNew<vtkPolyData> poly;
    poly->SetPoints(pts);
    const bool perStation = colors.size() == centers.size();
    if (perStation) {
        vtkNew<vtkUnsignedCharArray> c;
        c->SetNumberOfComponents(3);
        c->SetNumberOfTuples(static_cast<vtkIdType>(centers.size()));
        for (size_t i = 0; i < centers.size(); ++i)
            c->SetTuple3(static_cast<vtkIdType>(i), colors[i].r, colors[i].g, colors[i].b);
        poly->GetPointData()->SetScalars(c);
    }
    vtkNew<vtkSphereSource> sphere;
    sphere->SetRadius(diameter * 0.5);
    sphere->SetThetaResolution(24);
    sphere->SetPhiResolution(16);
    vtkNew<vtkGlyph3D> glyph;
    glyph->SetInputData(poly);
    glyph->SetSourceConnection(sphere->GetOutputPort());
    glyph->SetScaleModeToDataScalingOff();
    glyph->SetColorModeToColorByScalar();
    glyph->Update();
    vtkNew<vtkPolyDataMapper> mapper;
    mapper->SetInputConnection(glyph->GetOutputPort());
    if (perStation) {
        mapper->SetColorModeToDirectScalars();
        mapper->ScalarVisibilityOn();
    } else {
        mapper->ScalarVisibilityOff();
    }
    if (!m_sphereActor) {
        m_sphereActor = vtkSmartPointer<vtkActor>::New();
        m_sphereActor->GetProperty()->SetLighting(true);
        m_renderer->AddActor(m_sphereActor);
    }
    m_sphereActor->SetMapper(mapper);
    m_sphereActor->GetProperty()->SetColor(fixedColor.r / 255.0, fixedColor.g / 255.0, fixedColor.b / 255.0);
    m_sphereActor->GetProperty()->SetOpacity(std::clamp(opacity, 0.02, 1.0));
    m_sphereActor->VisibilityOn();
    PF_RENDER();
}

void PointCloudView::setTargetMarkers(const std::vector<std::array<double, 3>>& centers, double diameter, base::Rgb8 color)
{
    m_tgtCenters = centers;
    if (m_targetOverlay)
        m_targetOverlay->update();
    if (centers.empty() || diameter <= 0) {
        if (m_targetActor && m_targetActor->GetVisibility()) {
            m_targetActor->VisibilityOff();
            PF_RENDER();
        }
        return;
    }
    vtkNew<vtkPoints> pts;
    pts->SetNumberOfPoints(static_cast<vtkIdType>(centers.size()));
    for (size_t i = 0; i < centers.size(); ++i)
        pts->SetPoint(static_cast<vtkIdType>(i), centers[i][0], centers[i][1], centers[i][2]);
    vtkNew<vtkPolyData> poly;
    poly->SetPoints(pts);
    vtkNew<vtkSphereSource> sphere;
    sphere->SetRadius(diameter * 0.5);
    sphere->SetThetaResolution(16);
    sphere->SetPhiResolution(12);
    vtkNew<vtkGlyph3D> glyph;
    glyph->SetInputData(poly);
    glyph->SetSourceConnection(sphere->GetOutputPort());
    glyph->SetScaleModeToDataScalingOff();
    glyph->Update();
    vtkNew<vtkPolyDataMapper> mapper;
    mapper->SetInputConnection(glyph->GetOutputPort());
    mapper->ScalarVisibilityOff();
    if (!m_targetActor) {
        m_targetActor = vtkSmartPointer<vtkActor>::New();
        m_targetActor->GetProperty()->SetLighting(true);
        m_targetActor->PickableOff();
        m_renderer->AddActor(m_targetActor);
    }
    m_targetActor->SetMapper(mapper);
    m_targetActor->GetProperty()->SetColor(color.r / 255.0, color.g / 255.0, color.b / 255.0);
    m_targetActor->VisibilityOn();
    PF_RENDER();
}

bool PointCloudView::parallelProjection() const
{
    return m_renderer->GetActiveCamera()->GetParallelProjection() != 0;
}

void PointCloudView::setParallelProjection(bool on)
{
    vtkCamera* cam = m_renderer->GetActiveCamera();
    if ((cam->GetParallelProjection() != 0) == on)
        return;
    double pos[3], fp[3];
    cam->GetPosition(pos);
    cam->GetFocalPoint(fp);
    double dir[3] = {pos[0] - fp[0], pos[1] - fp[1], pos[2] - fp[2]};
    const double dist = std::max(1e-9, std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]));
    const double half = std::max(1e-6, std::tan(cam->GetViewAngle() * 0.5 * 3.14159265358979323846 / 180.0));
    if (on) {
        cam->SetParallelScale(dist * half);          // halbe Bildhoehe am Blickpunkt bleibt gleich
        cam->ParallelProjectionOn();
    } else {
        const double newDist = std::max(1e-9, cam->GetParallelScale() / half);
        cam->ParallelProjectionOff();
        cam->SetPosition(fp[0] + dir[0] / dist * newDist, fp[1] + dir[1] / dist * newDist, fp[2] + dir[2] / dist * newDist);
    }
    m_renderer->ResetCameraClippingRange();
    emit cameraChanged();
    if (renderWindow())
        PF_RENDER();
}

void PointCloudView::setViewDirection(double dx, double dy, double dz)
{
    const double len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len < 1e-12)
        return;
    dx /= len; dy /= len; dz /= len;
    vtkCamera* cam = m_renderer->GetActiveCamera();
    double pos[3], foc[3];
    cam->GetPosition(pos);
    cam->GetFocalPoint(foc);
    const double dist = std::max(1e-6, std::sqrt((pos[0] - foc[0]) * (pos[0] - foc[0]) + (pos[1] - foc[1]) * (pos[1] - foc[1])
                                                 + (pos[2] - foc[2]) * (pos[2] - foc[2])));
    cam->SetPosition(foc[0] + dx * dist, foc[1] + dy * dist, foc[2] + dz * dist);
    // Z des Koordinatensystems oben (ohne System: Szene-Z). Bei Blick (fast) entlang Z ist Y oben.
    const auto& R = m_frame;
    const double lz = dx * R[2] + dy * R[5] + dz * R[8];
    if (std::abs(lz) > 0.98)
        cam->SetViewUp(R[1], R[4], R[7]);
    else
        cam->SetViewUp(R[2], R[5], R[8]);
    cam->OrthogonalizeViewUp();
    m_renderer->ResetCameraClippingRange();
    PF_RENDER();
}

void PointCloudView::setBackground(float r, float g, float b)
{
    m_renderer->SetBackground(r, g, b);
    PF_RENDER();
}

void PointCloudView::setColorRanges(float zMin, float zMax, float iMin, float iMax)
{
    m_fixedRanges = true;
    m_zMin = zMin; m_zMax = zMax; m_iMin = iMin; m_iMax = iMax;
}

void PointCloudView::clearColorRanges()
{
    m_fixedRanges = false;
}

void PointCloudView::fitCamera(const std::array<double, 6>& b)
{
    double bounds[6] = {b[0], b[1], b[2], b[3], b[4], b[5]};
    m_renderer->ResetCamera(bounds);
    PF_RENDER();
}

CameraState PointCloudView::cameraState() const
{
    CameraState s;
    const double ratio = devicePixelRatioF();
    s.widthPx = std::max(1, static_cast<int>(width() * ratio));
    s.heightPx = std::max(1, static_cast<int>(height() * ratio));
    vtkCamera* cam = m_renderer->GetActiveCamera();
    const double aspect = static_cast<double>(s.widthPx) / static_cast<double>(s.heightPx);
    vtkMatrix4x4* m = cam->GetCompositeProjectionTransformMatrix(aspect, -1.0, 1.0);
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            s.viewProj[static_cast<size_t>(r * 4 + c)] = m->GetElement(r, c);
    {
        double v[3];
        cam->GetPosition(v);        for (int k = 0; k < 3; ++k) s.pose[static_cast<size_t>(k)] = v[k];
        cam->GetFocalPoint(v);      for (int k = 0; k < 3; ++k) s.pose[static_cast<size_t>(3 + k)] = v[k];
        cam->GetViewUp(v);          for (int k = 0; k < 3; ++k) s.pose[static_cast<size_t>(6 + k)] = v[k];
        s.pose[9] = cam->GetParallelProjection() ? cam->GetParallelScale() : cam->GetViewAngle();
        s.pose[10] = cam->GetParallelProjection() ? 1.0 : 0.0;
    }
    if (cam->GetParallelProjection()) {
        s.focalPx = (s.heightPx * 0.5) / std::max(cam->GetParallelScale(), 1e-9);
    } else {
        const double half = std::tan(cam->GetViewAngle() * 0.5 * 3.14159265358979323846 / 180.0);
        s.focalPx = (s.heightPx * 0.5) / std::max(half, 1e-9);
    }
    return s;
}

struct PreparedScene::Impl {
    vtkSmartPointer<vtkFloatArray> xyz;
    vtkSmartPointer<vtkUnsignedCharArray> colors;
    vtkSmartPointer<vtkPolyData> poly;       // Ausgabe des Eckpunkt-Filters: Punkte + Zellen + Farben
    std::shared_ptr<const std::vector<uint8_t>> hidden;     // nicht gezeichnete Punkte (nullptr: keine)
};
PreparedScene::PreparedScene() = default;
PreparedScene::~PreparedScene() = default;
PreparedScene::PreparedScene(PreparedScene&&) noexcept = default;
PreparedScene& PreparedScene::operator=(PreparedScene&&) noexcept = default;

BuildParams PointCloudView::buildParams() const
{
    BuildParams p;
    p.mode = m_mode;
    p.stationColors = m_stationColors;
    p.highlight = m_highlight;
    p.stationPos = m_stationPos;
    p.fixedRanges = m_fixedRanges;
    p.zMin = m_zMin; p.zMax = m_zMax; p.iMin = m_iMin; p.iMax = m_iMax;
    p.hideHorizontal = m_hideHorizontal;
    p.hideNoNormal = m_hideNoNormal;
    p.hiddenClasses = m_hiddenClasses;
    p.classColors = m_classColors;
    p.selection = m_selVolumes;
    p.horizontalAngle = static_cast<float>(m_horizontalAngle);
    return p;
}

// Baut Punkte, Farben und Zellen. Laeuft ohne Zugriff auf das Fenster und darf in einem Hintergrund-Thread laufen.
PreparedScene PointCloudView::prepare(core::PointCloudChunk&& chunk, BuildParams p)
{
    PreparedScene out;
    out.params = p;
    out.chunk = std::move(chunk);
    const core::PointCloudChunk& ch = out.chunk;
    const vtkIdType n = static_cast<vtkIdType>(ch.pointCount());
    if (n == 0)
        return out;

    vtkNew<vtkFloatArray> xyz;
    xyz->SetNumberOfComponents(3);
    xyz->SetNumberOfTuples(n);
    std::memcpy(xyz->GetPointer(0), ch.xyz.data(), sizeof(float) * 3 * static_cast<size_t>(n));
    vtkNew<vtkPoints> pts;
    pts->SetData(xyz);

    float zmin = 1e30f, zmax = -1e30f, imin = 1e30f, imax = -1e30f;
    const bool needZ = p.mode == ColorMode::Height && !p.fixedRanges;
    const bool needI = p.mode == ColorMode::Intensity && !p.fixedRanges && !ch.intensity.empty();
    if (needZ)
        for (vtkIdType i = 0; i < n; ++i) {
            zmin = std::min(zmin, ch.xyz[3 * i + 2]);
            zmax = std::max(zmax, ch.xyz[3 * i + 2]);
        }
    if (needI)
        for (vtkIdType i = 0; i < n; ++i) {
            imin = std::min(imin, ch.intensity[i]);
            imax = std::max(imax, ch.intensity[i]);
        }
    if (p.fixedRanges) {
        zmin = p.zMin; zmax = p.zMax;
        imin = p.iMin; imax = p.iMax;
    }
    const float irange = std::max(imax - imin, 1e-6f);   // Intensitaet darf auch negativ sein (z. B. PTS)
    // Reflektivitaet = Intensitaet x Entfernung^2 zum Standpunkt des Punkts; Bereich = Perzentile (2 % .. 99,5 %) einer Stichprobe
    const bool reflOk = p.mode == ColorMode::Reflectance && ch.intensity.size() == static_cast<size_t>(n)
                        && ch.stationIdx.size() == static_cast<size_t>(n) && !p.stationPos.empty();
    auto reflOf = [&](vtkIdType i, float* out) {
        const uint32_t si = ch.stationIdx[static_cast<size_t>(i)];
        if (si >= p.stationPos.size())
            return false;
        const auto& sp = p.stationPos[si];
        if (!std::isfinite(sp[0]))
            return false;
        const double dx = ch.xyz[3 * i] - sp[0], dy = ch.xyz[3 * i + 1] - sp[1], dz = ch.xyz[3 * i + 2] - sp[2];
        *out = static_cast<float>(ch.intensity[static_cast<size_t>(i)] * (dx * dx + dy * dy + dz * dz));
        return true;
    };
    float rLo = 0.f, rHi = 1.f;
    if (reflOk) {
        std::vector<float> sample;
        const vtkIdType step = std::max<vtkIdType>(1, n / 200000);
        for (vtkIdType i = 0; i < n; i += step) {
            float v;
            if (reflOf(i, &v))
                sample.push_back(v);
        }
        if (!sample.empty()) {
            auto at = [&](double q) {
                const size_t k = std::min(sample.size() - 1, static_cast<size_t>(q * static_cast<double>(sample.size() - 1)));
                std::nth_element(sample.begin(), sample.begin() + static_cast<std::ptrdiff_t>(k), sample.end());
                return sample[k];
            };
            rLo = at(0.02);
            rHi = at(0.995);
            if (!(rHi > rLo))
                rHi = rLo + 1e-6f;
        }
    }
    const float zrange = std::max(zmax - zmin, 1e-6f);

    // RGBA (4 Komponenten): VTK muss die Farben dann beim Zeichnen nicht mehr in RGBA umkopieren (spart bei 20 Mio.
    // Punkten einige hundert Millisekunden im Fenster-Thread).
    vtkNew<vtkUnsignedCharArray> colors;
    colors->SetNumberOfComponents(4);
    colors->SetNumberOfTuples(n);
    unsigned char* dst = colors->GetPointer(0);
    const bool useHighlight = !p.highlight.empty() && !ch.stationIdx.empty();
    const bool hasClass = ch.classId.size() == static_cast<size_t>(n);
    // Papierkorb/geloeschte Punkte (Klassenbit 6) werden nie gezeichnet
    const uint32_t hiddenClassMask = hasClass ? (p.hiddenClasses | (1u << core::kTrashBit)) : 0;
    // Horizontale Flaechen: Punkte bleiben im Feld (Auswahl, Messen), bekommen aber keine Zelle und Alpha 0
    std::vector<uint8_t> hidden;
    size_t hiddenCount = 0;
    if (p.hideHorizontal || p.hideNoNormal)
        hiddenCount = core::estimateHidden(ch.xyz, p.hideHorizontal, p.horizontalAngle, p.hideNoNormal, hidden);
    if (hiddenClassMask) {              // ausgeblendete Klassen (Boden, Vegetation ...) ebenfalls ohne Zelle
        if (hidden.empty())
            hidden.assign(static_cast<size_t>(n), 0);
        for (size_t k = 0; k < static_cast<size_t>(n); ++k)
            if (!hidden[k] && ((hiddenClassMask >> core::classBit(ch.classId[k])) & 1u)) {
                hidden[k] = 1;
                ++hiddenCount;
            }
    }
    for (vtkIdType i = 0; i < n; ++i) {
        base::Rgb8 c{200, 200, 200};
        switch (p.mode) {
        case ColorMode::Rgb:
            if (!ch.rgb.empty())
                c = {ch.rgb[3 * i], ch.rgb[3 * i + 1], ch.rgb[3 * i + 2]};
            break;
        case ColorMode::Intensity:
            if (!ch.intensity.empty()) {
                const float t = std::clamp((ch.intensity[i] - imin) / irange, 0.f, 1.f);
                const auto g = static_cast<uint8_t>(255.f * t);
                c = {g, g, g};
            }
            break;
        case ColorMode::Height: {
            const float t = (ch.xyz[3 * i + 2] - zmin) / zrange;
            c = {static_cast<uint8_t>(255 * t),
                 static_cast<uint8_t>(255 * (1.f - std::fabs(2.f * t - 1.f))),
                 static_cast<uint8_t>(255 * (1.f - t))};
            break;
        }
        case ColorMode::Normal:
            if (ch.normalRgb.size() == ch.xyz.size())
                c = {ch.normalRgb[3 * i], ch.normalRgb[3 * i + 1], ch.normalRgb[3 * i + 2]};
            break;
        case ColorMode::Reflectance:
            if (reflOk) {
                float v;
                if (reflOf(i, &v)) {
                    const float t = std::clamp((v - rLo) / (rHi - rLo), 0.f, 1.f);
                    const auto g = static_cast<uint8_t>(255.f * t);
                    c = {g, g, g};
                }
            }
            break;
        case ColorMode::Class:
            if (hasClass) {
                const auto& cc = p.classColors[std::min(5u, core::classBit(ch.classId[static_cast<size_t>(i)]))];
                c = {cc[0], cc[1], cc[2]};
            }
            break;
        case ColorMode::Station:
            if (!p.stationColors.empty() && !ch.stationIdx.empty())
                c = p.stationColors[ch.stationIdx[i] % p.stationColors.size()];
            break;
        }
        if (!p.selection.empty() && !(hiddenCount && hidden[static_cast<size_t>(i)])) {    // gewaehlte Punkte: kraeftig orange
            const double x = ch.xyz[3 * i], y = ch.xyz[3 * i + 1], z = ch.xyz[3 * i + 2];
            bool in = false;
            for (const auto& vol : p.selection) {
                bool all = !vol.empty();
                for (const auto& pl : vol)
                    if (pl[0] * x + pl[1] * y + pl[2] * z + pl[3] < 0.0) {
                        all = false;
                        break;
                    }
                if (all) {
                    in = true;
                    break;
                }
            }
            if (in) {
                c.r = static_cast<uint8_t>((c.r + 3 * 255) / 4);
                c.g = static_cast<uint8_t>((c.g + 3 * 110) / 4);
                c.b = static_cast<uint8_t>((c.b + 3 * 0) / 4);
            }
        }
        if (useHighlight) {
            const uint32_t si = ch.stationIdx[i];
            if (si < p.highlight.size() && p.highlight[si]) {      // ausgewaehlter Scan: nach Orange mischen
                c.r = static_cast<uint8_t>((c.r * 3 + 255 * 7) / 10);
                c.g = static_cast<uint8_t>((c.g * 3 + 140 * 7) / 10);
                c.b = static_cast<uint8_t>((c.b * 3 + 0 * 7) / 10);
            }
        }
        dst[4 * i] = c.r;
        dst[4 * i + 1] = c.g;
        dst[4 * i + 2] = c.b;
        dst[4 * i + 3] = (hiddenCount && hidden[static_cast<size_t>(i)]) ? 0 : 255;
    }

    vtkNew<vtkPolyData> poly;
    poly->SetPoints(pts);
    poly->GetPointData()->SetScalars(colors);
    out.impl = std::make_shared<PreparedScene::Impl>();
    out.impl->xyz = xyz;
    out.impl->colors = colors;
    if (hiddenCount)
        out.impl->hidden = std::make_shared<const std::vector<uint8_t>>(hidden);
    if (hiddenCount) {
        // nur die sichtbaren Punkte bekommen eine Eckpunkt-Zelle
        vtkNew<vtkCellArray> verts;
        verts->AllocateEstimate(n - static_cast<vtkIdType>(hiddenCount), 1);
        for (vtkIdType i = 0; i < n; ++i)
            if (!hidden[static_cast<size_t>(i)])
                verts->InsertNextCell(1, &i);
        poly->SetVerts(verts);
        out.impl->poly = poly;
    } else {
        vtkNew<vtkVertexGlyphFilter> glyph;
        glyph->SetInputData(poly);
        glyph->Update();
        out.impl->poly = glyph->GetOutput();
    }
    return out;
}

// Uebernimmt eine vorbereitete Szene (nur noch Zeiger setzen, kein Rechnen).
void PointCloudView::setPrepared(PreparedScene&& scene, bool resetCamera, bool adoptParams)
{
    BuildParams cur = buildParams();
    if (adoptParams) {
        cur.mode = scene.params.mode;
        cur.stationColors = scene.params.stationColors;
        cur.stationPos = scene.params.stationPos;
    }
    if (!scene.params.sameAs(cur)) {
        // Auswahl o. Ae. haben sich waehrend der Vorbereitung geaendert: neu aufbauen (langsamer Weg)
        m_chunk = std::move(scene.chunk);
        if (adoptParams) {
            m_mode = scene.params.mode;
            m_stationColors = std::move(scene.params.stationColors);
            m_stationPos = std::move(scene.params.stationPos);
        }
        rebuild(false);
    } else {
        commitPrepared(std::move(scene));
    }
    if (resetCamera && m_chunk.pointCount()) {
        double bb[6];
        m_actor->GetBounds(bb);
        m_renderer->ResetCamera(bb);
    }
    PF_RENDER();
}

void PointCloudView::commitPrepared(PreparedScene&& scene)
{
    m_chunk = std::move(scene.chunk);
    m_stationColors = std::move(scene.params.stationColors);
    m_stationPos = std::move(scene.params.stationPos);
    m_mode = scene.params.mode;
    m_hiddenMask = scene.impl ? scene.impl->hidden : nullptr;
    if (m_chunk.pointCount() == 0 || !scene.impl) {                // leere Szene: Punkte ausblenden
        m_actor->VisibilityOff();
        return;
    }
    m_actor->VisibilityOn();
    m_ptsArr = scene.impl->xyz;
    m_colArr = scene.impl->colors;
    if (m_previewActor) {                       // Vorschau gehoert zur alten Szene
        m_renderer->RemoveActor(m_previewActor);
        m_previewActor = nullptr;
    }
    m_preview = false;
    vtkNew<vtkPolyDataMapper> mapper;
    mapper->SetInputData(scene.impl->poly);
    mapper->SetColorModeToDirectScalars();
    m_actor->SetMapper(mapper);
    // Ausgeblendete Punkte tragen Alpha 0 im Farbfeld (sie haben keine Zelle). Sonst haelt VTK die ganze Szene wegen dieses
    // Alphas fuer durchscheinend und zeichnet sie ohne Tiefenpruefung: Fassaden werden "verwaschen" und durchsichtig.
    m_actor->ForceOpaqueOn();
    applyClipToMapper();
    if (!m_actorAdded) {
        m_renderer->AddActor(m_actor);
        m_actorAdded = true;
    }
}

void PointCloudView::rebuild(bool render)
{
    PreparedScene s = prepare(std::move(m_chunk), buildParams());
    commitPrepared(std::move(s));
    if (render)
        PF_RENDER();
}

void PointCloudView::applyClipToMapper()
{
    for (vtkActor* a : {m_actor.GetPointer(), m_previewActor.GetPointer()}) {
        vtkMapper* mapper = a ? vtkMapper::SafeDownCast(a->GetMapper()) : nullptr;
        if (!mapper)
            continue;
        if (m_clipOn)
            mapper->SetClippingPlanes(m_clipPlanes);
        else
            mapper->RemoveAllClippingPlanes();
    }
}

void PointCloudView::setClipBox(bool enabled, const std::array<double, 6>& b, double yaw, bool render)
{
    m_clipOn = enabled;
    if (enabled) {
        m_clipBounds = b;
        m_clipYaw = yaw;
        // Normalen zeigen ins Innere: behalten wird, was auf der positiven Seite liegt. Der Quader ist um die
        // Hochachse durch seine Mitte gedreht: Normalen und Aufpunkte der sechs Ebenen drehen mit.
        const double cx = 0.5 * (b[0] + b[1]), cy = 0.5 * (b[2] + b[3]), cz = 0.5 * (b[4] + b[5]);
        const double co = std::cos(yaw), si = std::sin(yaw);
        static const double normals[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        const double localOrigins[6][3] = {{b[0], cy, cz}, {b[1], cy, cz}, {cx, b[2], cz},
                                           {cx, b[3], cz}, {cx, cy, b[4]}, {cx, cy, b[5]}};
        m_clipPlanes->RemoveAllItems();
        for (int i = 0; i < 6; ++i) {
            const double n[3] = {co * normals[i][0] - si * normals[i][1], si * normals[i][0] + co * normals[i][1],
                                 normals[i][2]};
            const double dx = localOrigins[i][0] - cx, dy = localOrigins[i][1] - cy;
            const double o[3] = {cx + co * dx - si * dy, cy + si * dx + co * dy, localOrigins[i][2]};
            vtkNew<vtkPlane> plane;
            plane->SetNormal(n);
            plane->SetOrigin(o);
            m_clipPlanes->AddItem(plane);
        }
    }
    applyClipToMapper();
    if (render)
        PF_RENDER();
}

void PointCloudView::showClipBoxWidget(bool visible, const std::array<double, 6>& b, double yaw)
{
    if (!m_boxWidget) {
        if (!visible)
            return;
        m_boxRep = vtkSmartPointer<ClipBoxRep>::New();
        m_boxRep->SetPlaceFactor(1.0);
        m_boxWidget = vtkSmartPointer<vtkBoxWidget2>::New();
        m_boxWidget->SetRepresentation(m_boxRep);
        m_boxWidget->SetInteractor(renderWindow()->GetInteractor());
        m_boxWidget->RotationEnabledOff();            // gedreht wird nur um die Hochachse (Strg + Ziehen, eigene Behandlung)
        m_boxObserver = vtkSmartPointer<vtkCallbackCommand>::New();
        m_boxObserver->SetClientData(this);
        m_boxObserver->SetCallback(&onBoxEvent);
        m_boxWidget->AddObserver(vtkCommand::StartInteractionEvent, m_boxObserver);
        m_boxWidget->AddObserver(vtkCommand::InteractionEvent, m_boxObserver);
        m_boxWidget->AddObserver(vtkCommand::EndInteractionEvent, m_boxObserver);
        applyBoxStyle();
    }
    if (visible) {
        BoxState st{};
        for (int k = 0; k < 3; ++k) {
            st.c[k] = 0.5 * (b[static_cast<size_t>(2 * k)] + b[static_cast<size_t>(2 * k + 1)]);
            st.len[k] = b[static_cast<size_t>(2 * k + 1)] - b[static_cast<size_t>(2 * k)];
        }
        st.yaw = yaw;
        placeBox(st);
        m_boxWidget->SetCurrentRenderer(m_renderer);
        m_boxWidget->On();
    } else {
        m_boxWidget->Off();
    }
    PF_RENDER();
}

void PointCloudView::setBoxOutlines(const std::vector<std::array<double, 7>>& boxes, const std::vector<std::array<unsigned char, 3>>& colors,
                                    float lineWidth)
{
    if (boxes.empty()) {
        if (m_outlineActor)
            m_outlineActor->VisibilityOff();
        PF_RENDER();
        return;
    }
    vtkNew<vtkPoints> pts;
    vtkNew<vtkCellArray> lines;
    vtkNew<vtkUnsignedCharArray> cellColors;
    cellColors->SetNumberOfComponents(3);
    const bool useColors = colors.size() == boxes.size();
    static const int edges[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6}, {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (size_t bi = 0; bi < boxes.size(); ++bi) {
        const auto& b = boxes[bi];
        const double cx = 0.5 * (b[0] + b[1]), cy = 0.5 * (b[2] + b[3]);
        const double c = std::cos(b[6]), sn = std::sin(b[6]);
        const vtkIdType base = pts->GetNumberOfPoints();
        for (int k = 0; k < 8; ++k) {
            static const int sx[4] = {-1, 1, 1, -1}, sy[4] = {-1, -1, 1, 1};     // Ecken im Grundriss
            const double lx = sx[k & 3] * 0.5 * (b[1] - b[0]);
            const double ly = sy[k & 3] * 0.5 * (b[3] - b[2]);
            const double z = (k >= 4) ? b[5] : b[4];
            pts->InsertNextPoint(cx + c * lx - sn * ly, cy + sn * lx + c * ly, z);
        }
        for (const auto& e : edges) {
            vtkIdType ids[2] = {base + e[0], base + e[1]};
            lines->InsertNextCell(2, ids);
            if (useColors)
                cellColors->InsertNextTuple3(colors[bi][0], colors[bi][1], colors[bi][2]);
        }
    }
    vtkNew<vtkPolyData> poly;
    poly->SetPoints(pts);
    poly->SetLines(lines);
    if (useColors)
        poly->GetCellData()->SetScalars(cellColors);
    if (!m_outlineActor) {
        m_outlineActor = vtkSmartPointer<vtkActor>::New();
        vtkNew<vtkPolyDataMapper> mapper;
        m_outlineActor->SetMapper(mapper);
        m_outlineActor->GetProperty()->SetColor(1.0, 0.55, 0.0);
        m_outlineActor->GetProperty()->SetLineWidth(2.0f);
        m_outlineActor->GetProperty()->LightingOff();
        m_outlineActor->PickableOff();
        m_renderer->AddActor(m_outlineActor);
    }
    auto* outlineMapper = vtkPolyDataMapper::SafeDownCast(m_outlineActor->GetMapper());
    outlineMapper->SetInputData(poly);
    if (useColors) {
        outlineMapper->SetScalarModeToUseCellData();
        outlineMapper->SetColorModeToDirectScalars();
        outlineMapper->ScalarVisibilityOn();
    } else {
        outlineMapper->ScalarVisibilityOff();
    }
    m_outlineActor->GetProperty()->SetLineWidth(lineWidth);
    m_outlineActor->VisibilityOn();
    PF_RENDER();
}

void PointCloudView::setClipBoxStyle(double handlePx, const std::array<std::array<double, 3>, 7>& colors)
{
    m_boxHandlePx = handlePx;
    m_boxColors = colors;
    if (m_boxRep) {
        applyBoxStyle();
        if (m_boxWidget && m_boxWidget->GetEnabled())
            PF_RENDER();
    }
}

void PointCloudView::applyBoxStyle()
{
    if (!m_boxRep)
        return;
    auto* rep = static_cast<ClipBoxRep*>(m_boxRep.GetPointer());
    rep->SetHandleSize(m_boxHandlePx);
    rep->setColors(m_boxColors);
    if (rep->GetSelectedHandleProperty())
        rep->GetSelectedHandleProperty()->SetColor(1.0, 1.0, 1.0);     // Griff unter der Maus: weiss
}

PointCloudView::BoxState PointCloudView::readBoxState() const
{
    BoxState s{{0, 0, 0}, {1, 1, 1}, 0.0};
    if (!m_boxRep)
        return s;
    vtkNew<vtkPolyData> pd;
    m_boxRep->GetPolyData(pd);          // 0..7 Ecken, 8..13 Flaechenmitten (-x,+x,-y,+y,-z,+z), 14 Mittelpunkt
    if (!pd->GetPoints() || pd->GetNumberOfPoints() < 15)
        return s;
    double p[15][3];
    for (int i = 8; i < 15; ++i)
        pd->GetPoint(i, p[i]);
    for (int k = 0; k < 3; ++k) {
        s.c[k] = p[14][k];
        const double* a = p[8 + 2 * k];
        const double* b = p[9 + 2 * k];
        s.len[k] = std::sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]) + (b[2] - a[2]) * (b[2] - a[2]));
    }
    s.yaw = std::atan2(p[9][1] - p[8][1], p[9][0] - p[8][0]);
    return s;
}

// Setzt den Rahmen auf einen (um die Hochachse gedrehten) Quader.
void PointCloudView::placeBox(const BoxState& s)
{
    double bb[6];
    for (int k = 0; k < 3; ++k) {
        bb[2 * k] = s.c[k] - 0.5 * s.len[k];
        bb[2 * k + 1] = s.c[k] + 0.5 * s.len[k];
    }
    m_boxRep->PlaceWidget(bb);
    if (s.yaw != 0.0) {
        vtkNew<vtkTransform> t;
        t->PostMultiply();
        t->Translate(-s.c[0], -s.c[1], -s.c[2]);
        t->RotateZ(s.yaw * 180.0 / 3.14159265358979323846);
        t->Translate(s.c[0], s.c[1], s.c[2]);
        m_boxRep->SetTransform(t);
    }
}

std::array<double, 6> PointCloudView::clipBoxWidgetBounds() const
{
    const BoxState s = readBoxState();
    std::array<double, 6> r{};
    for (size_t k = 0; k < 3; ++k) {
        r[2 * k] = s.c[k] - 0.5 * s.len[k];
        r[2 * k + 1] = s.c[k] + 0.5 * s.len[k];
    }
    return r;
}

double PointCloudView::clipBoxWidgetYaw() const
{
    return readBoxState().yaw;
}

// Waehrend der Bearbeitung nur einen Teil der Punkte zeichnen, damit der Quader fluessig bleibt. Die Vorschau ist ein
// eigener, kleiner Akteur; die grosse Szene wird nur aus- und wieder eingeblendet (kein Neuaufbau auf der Grafikkarte).
void PointCloudView::setPreview(bool on)
{
    if (on == m_preview || !m_ptsArr || !m_colArr)
        return;
    constexpr vtkIdType kPreviewPoints = 2'000'000;
    const vtkIdType n = m_ptsArr->GetNumberOfTuples();
    if (on) {
        if (n <= kPreviewPoints + kPreviewPoints / 2)
            return;                                         // klein genug, keine Vorschau noetig
        if (!m_previewActor) {
            const vtkIdType stride = (n + kPreviewPoints - 1) / kPreviewPoints;
            const vtkIdType m = (n + stride - 1) / stride;      // Obergrenze; ausgeblendete Punkte (Alpha 0) werden uebersprungen
            vtkNew<vtkFloatArray> xyz;
            xyz->SetNumberOfComponents(3);
            xyz->SetNumberOfTuples(m);
            vtkNew<vtkUnsignedCharArray> col;
            col->SetNumberOfComponents(4);
            col->SetNumberOfTuples(m);
            const float* src = m_ptsArr->GetPointer(0);
            const unsigned char* sc = m_colArr->GetPointer(0);
            float* dst = xyz->GetPointer(0);
            unsigned char* dc = col->GetPointer(0);
            vtkIdType o = 0;
            for (vtkIdType i = 0; i < n && o < m; i += stride) {
                if (sc[4 * i + 3] == 0)
                    continue;                                        // ausgeblendeter Punkt
                std::memcpy(dst + 3 * o, src + 3 * i, 3 * sizeof(float));
                std::memcpy(dc + 4 * o, sc + 4 * i, 4);
                ++o;
            }
            xyz->SetNumberOfTuples(o);
            col->SetNumberOfTuples(o);
            vtkNew<vtkPoints> pts;
            pts->SetData(xyz);
            vtkNew<vtkPolyData> poly;
            poly->SetPoints(pts);
            poly->GetPointData()->SetScalars(col);
            vtkNew<vtkVertexGlyphFilter> glyph;
            glyph->SetInputData(poly);
            glyph->Update();
            vtkNew<vtkPolyDataMapper> mapper;
            mapper->SetInputConnection(glyph->GetOutputPort());
            mapper->SetColorModeToDirectScalars();
            m_previewActor = vtkSmartPointer<vtkActor>::New();
            m_previewActor->SetMapper(mapper);
            m_previewActor->ForceOpaqueOn();
            m_renderer->AddActor(m_previewActor);
        }
        m_previewActor->GetProperty()->SetPointSize(m_actor->GetProperty()->GetPointSize());
        if (auto* pm = vtkMapper::SafeDownCast(m_previewActor->GetMapper())) {
            if (m_clipOn)
                pm->SetClippingPlanes(m_clipPlanes);
            else
                pm->RemoveAllClippingPlanes();
        }
        m_previewActor->VisibilityOn();
        m_actor->VisibilityOff();
    } else {
        if (m_previewActor)
            m_previewActor->VisibilityOff();
        m_actor->VisibilityOn();
    }
    m_preview = on;
}

void PointCloudView::boxStarted()
{
    setPreview(true);
}

void PointCloudView::boxInteraction(bool finished)
{
    const BoxState s = readBoxState();
    const std::array<double, 6> b = clipBoxWidgetBounds();
    setClipBox(true, b, s.yaw, /*render=*/false);       // gezeichnet wird vom Interaktor
    if (finished) {
        setPreview(false);
        PF_RENDER();
    }
    emit clipBoxEdited(b, s.yaw, finished);
}

// Winkel (um die Hochachse durch die Quadermitte) des Punktes unter der Maus, auf der waagerechten Ebene durch die Mitte.
double PointCloudView::mouseAngle(const QPointF& pos, bool* ok) const
{
    *ok = false;
    const BoxState s = readBoxState();
    const double dpr = devicePixelRatioF();
    const double x = pos.x() * dpr, y = (height() - pos.y()) * dpr;
    double w0[4], w1[4];
    m_renderer->SetDisplayPoint(x, y, 0.0);
    m_renderer->DisplayToWorld();
    m_renderer->GetWorldPoint(w0);
    m_renderer->SetDisplayPoint(x, y, 1.0);
    m_renderer->DisplayToWorld();
    m_renderer->GetWorldPoint(w1);
    for (int k = 0; k < 3; ++k) {
        if (w0[3] != 0.0) w0[k] /= w0[3];
        if (w1[3] != 0.0) w1[k] /= w1[3];
    }
    const double dz = w1[2] - w0[2];
    if (std::fabs(dz) < 1e-12)
        return 0.0;
    const double t = (s.c[2] - w0[2]) / dz;
    const double px = w0[0] + t * (w1[0] - w0[0]) - s.c[0];
    const double py = w0[1] + t * (w1[1] - w0[1]) - s.c[1];
    if (px * px + py * py < 1e-18)
        return 0.0;
    *ok = true;
    return std::atan2(py, px);
}

int PointCloudView::actionFor(QMouseEvent* e) const
{
    const int bi = buttonIndex(e->button());
    const int mi = modIndex(e->modifiers());
    if (bi < 0 || mi < 0)
        return 0;
    const int code = mi * 3 + bi;
    if (m_mapRotate == code) return 2;
    if (m_mapPan == code) return 3;
    if (m_mapSelect >= 0 && m_mapSelect % 3 == bi) {
        const int selMod = m_mapSelect / 3;
        if (selMod == mi || (selMod == 0 && (mi == 1 || mi == 2)))   // Umschalt/Strg erweitern die Auswahl
            return 1;
    }
    return 0;
}

void PointCloudView::forwardMouse(QMouseEvent* e, int type, Qt::MouseButton btn)
{
    const auto t = static_cast<QEvent::Type>(type);
    if (t == QEvent::MouseButtonPress) {
        QMouseEvent ev(t, e->position(), e->globalPosition(), btn, btn, Qt::NoModifier);
        QVTKOpenGLNativeWidget::mousePressEvent(&ev);
    } else if (t == QEvent::MouseButtonRelease) {
        QMouseEvent ev(t, e->position(), e->globalPosition(), btn, Qt::NoButton, Qt::NoModifier);
        QVTKOpenGLNativeWidget::mouseReleaseEvent(&ev);
    } else {
        QMouseEvent ev(t, e->position(), e->globalPosition(), Qt::NoButton, m_fwdButton, Qt::NoModifier);
        QVTKOpenGLNativeWidget::mouseMoveEvent(&ev);
    }
}

bool PointCloudView::pickPivot(const QPointF& p, double* out) const
{
    const size_t n = m_chunk.pointCount();
    if (n == 0)
        return false;
    const CameraState cs = cameraState();
    const auto& M = cs.viewProj;
    const double W = std::max(1, width()), H = std::max(1, height());
    const double rad = std::max(8, m_pickRadius);
    const double r2 = rad * rad;
    double bestZ = 1e30;
    long best = -1;
    for (size_t i = 0; i < n; ++i) {
        const double x = m_chunk.xyz[3 * i], y = m_chunk.xyz[3 * i + 1], z = m_chunk.xyz[3 * i + 2];
        const double cw = M[12] * x + M[13] * y + M[14] * z + M[15];
        if (cw <= 1e-12)
            continue;
        const double dx = ((M[0] * x + M[1] * y + M[2] * z + M[3]) / cw + 1.0) * 0.5 * W - p.x();
        if (dx * dx > r2)
            continue;
        const double dy = (1.0 - (M[4] * x + M[5] * y + M[6] * z + M[7]) / cw) * 0.5 * H - p.y();
        if (dx * dx + dy * dy > r2)
            continue;
        const double nz = (M[8] * x + M[9] * y + M[10] * z + M[11]) / cw;
        if (nz < -1.0 || nz > 1.0 || nz >= bestZ)
            continue;
        if (m_clipOn && !core::clipContains(m_clipBounds, m_clipYaw, x, y, z))
            continue;
        bestZ = nz;
        best = static_cast<long>(i);
    }
    if (best < 0)
        return false;
    for (int k = 0; k < 3; ++k)
        out[k] = m_chunk.xyz[3 * static_cast<size_t>(best) + static_cast<size_t>(k)];
    return true;
}

void PointCloudView::centroidPivot(double* out) const
{
    const size_t n = m_chunk.pointCount();
    if (n == 0) {                                   // keine Punkte: Mitte der Szene bzw. Blickpunkt
        m_renderer->GetActiveCamera()->GetFocalPoint(out);
        return;
    }
    const size_t step = std::max<size_t>(1, n / 200000);
    double sum[3] = {0, 0, 0};
    size_t cnt = 0;
    for (size_t i = 0; i < n; i += step) {
        for (size_t k = 0; k < 3; ++k)
            sum[k] += m_chunk.xyz[3 * i + k];
        ++cnt;
    }
    for (int k = 0; k < 3; ++k)
        out[k] = sum[k] / static_cast<double>(std::max<size_t>(cnt, 1));
}

void PointCloudView::showOrbitMarker(bool on)
{
    if (!m_orbitOverlay) {
        if (!on)
            return;
        m_orbitOverlay = vtkSmartPointer<vtkRenderer>::New();
        m_orbitOverlay->SetLayer(1);
        m_orbitOverlay->SetPreserveColorBuffer(1);
        m_orbitOverlay->SetPreserveDepthBuffer(0);       // liegt immer vorn
        m_orbitOverlay->InteractiveOff();
        m_orbitOverlay->SetActiveCamera(m_renderer->GetActiveCamera());
        if (m_window->GetNumberOfLayers() < 2)
            m_window->SetNumberOfLayers(2);
        m_window->AddRenderer(m_orbitOverlay);
        const double col[3][3] = {{0.95, 0.2, 0.2}, {0.2, 0.8, 0.25}, {0.3, 0.5, 1.0}};
        for (int k = 0; k < 3; ++k) {
            vtkNew<vtkLineSource> ln;
            ln->SetPoint1(0, 0, 0);
            ln->SetPoint2(k == 0 ? 1 : 0, k == 1 ? 1 : 0, k == 2 ? 1 : 0);
            vtkNew<vtkPolyDataMapper> map;
            map->SetInputConnection(ln->GetOutputPort());
            auto a = vtkSmartPointer<vtkActor>::New();
            a->SetMapper(map);
            a->GetProperty()->SetColor(col[k][0], col[k][1], col[k][2]);
            a->GetProperty()->SetLineWidth(3.0f);
            a->GetProperty()->LightingOff();
            a->PickableOff();
            m_orbitOverlay->AddActor(a);
            m_orbitActors[k] = a;
        }
    }
    for (auto& a : m_orbitActors) {
        if (!a)
            continue;
        a->SetVisibility(on ? 1 : 0);
        if (on) {
            const double L = 45.0 * unitsPerPixel(m_orbitPivot);        // ca. 45 Pixel lang, unabhaengig vom Zoom
            a->SetPosition(m_orbitPivot[0], m_orbitPivot[1], m_orbitPivot[2]);
            a->SetScale(L, L, L);
        }
    }
    if (!on)
        PF_RENDER();
}

void PointCloudView::beginOrbit(const QPointF& p)
{
    if (!pickPivot(p, m_orbitPivot))
        centroidPivot(m_orbitPivot);
    m_orbiting = true;
    m_orbitLast = p;
    pivotDisplay(m_orbitDisp);
    showOrbitMarker(true);
}

bool PointCloudView::pivotDisplay(double* xy) const
{
    m_renderer->SetWorldPoint(m_orbitPivot[0], m_orbitPivot[1], m_orbitPivot[2], 1.0);
    m_renderer->WorldToDisplay();
    double d[3];
    m_renderer->GetDisplayPoint(d);
    xy[0] = d[0];
    xy[1] = d[1];
    return std::isfinite(d[0]) && std::isfinite(d[1]);
}

// Dreht die Kamera um m_orbitPivot (Azimut um die Hochachse der Ansicht, Elevation um die Bildschirm-Horizontale);
// gleiche Richtung und Geschwindigkeit wie vtkCamera::Azimuth/Elevation in rotateCamera(). Der Drehpunkt bleibt dabei exakt an
// derselben Stelle im Bild: Seine Lage im Kamerakoordinatensystem (rechts, oben, Blickrichtung) wird gemerkt und nach der
// Drehung wiederhergestellt (starre Drehung der Kamera um den Punkt).
void PointCloudView::orbitBy(double dx, double dy)
{
    constexpr double kDegPerPixel = 0.4;
    vtkCamera* cam = m_renderer->GetActiveCamera();
    auto cross = [](const double a[3], const double b[3], double* o) {
        o[0] = a[1] * b[2] - a[2] * b[1];
        o[1] = a[2] * b[0] - a[0] * b[2];
        o[2] = a[0] * b[1] - a[1] * b[0];
    };
    auto normalize = [](double* v) {
        const double l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (l > 1e-300)
            for (int k = 0; k < 3; ++k)
                v[k] /= l;
    };
    auto dot = [](const double a[3], const double b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    // Kamerabasis (rechts, oben, Blickrichtung) aus Lage, Blickpunkt und Hochrichtung
    auto basis = [&](double r[3], double u[3], double d[3]) {
        double pos[3], foc[3], up[3];
        cam->GetPosition(pos);
        cam->GetFocalPoint(foc);
        cam->GetViewUp(up);
        for (int k = 0; k < 3; ++k)
            d[k] = foc[k] - pos[k];
        normalize(d);
        cross(d, up, r);
        normalize(r);
        cross(r, d, u);
        normalize(u);
    };

    double r0[3], u0[3], d0[3], pos0[3], foc0[3];
    basis(r0, u0, d0);
    cam->GetPosition(pos0);
    cam->GetFocalPoint(foc0);
    const double dist = std::max(1e-12, std::sqrt((foc0[0] - pos0[0]) * (foc0[0] - pos0[0]) + (foc0[1] - pos0[1]) * (foc0[1] - pos0[1])
                                                  + (foc0[2] - pos0[2]) * (foc0[2] - pos0[2])));
    const double rel[3] = {m_orbitPivot[0] - pos0[0], m_orbitPivot[1] - pos0[1], m_orbitPivot[2] - pos0[2]};
    const double a = dot(rel, r0), b = dot(rel, u0), c = dot(rel, d0);      // Lage des Drehpunkts in der Kamera

    // Neue Ausrichtung: Basisvektoren starr drehen (Azimut um "oben", dann Elevation um die neue "rechts"-Achse)
    auto rotateVec = [](double v[3], const double axis[3], double angleDeg) {
        const double ang = angleDeg * 3.14159265358979323846 / 180.0, cs = std::cos(ang), sn = std::sin(ang);
        const double k[3] = {axis[0], axis[1], axis[2]};
        const double kv = k[0] * v[0] + k[1] * v[1] + k[2] * v[2];
        const double kx[3] = {k[1] * v[2] - k[2] * v[1], k[2] * v[0] - k[0] * v[2], k[0] * v[1] - k[1] * v[0]};
        double o[3];
        for (int i = 0; i < 3; ++i)
            o[i] = v[i] * cs + kx[i] * sn + k[i] * kv * (1.0 - cs);
        for (int i = 0; i < 3; ++i)
            v[i] = o[i];
    };
    double r[3] = {r0[0], r0[1], r0[2]}, u[3] = {u0[0], u0[1], u0[2]}, d[3] = {d0[0], d0[1], d0[2]};
    const double az = -dx * kDegPerPixel;
    const double el = dy * kDegPerPixel;
    if (m_turntable) {
        // Drehteller: Azimut um die Welt-Z-Achse, Elevation um die waagerechte Bildschirmachse (begrenzt vor den Polen);
        // die rechts-Achse bleibt waagerecht, die Platte kippt nie zur Seite.
        const double Zw[3] = {0, 0, 1};
        auto len3 = [](const double v[3]) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); };
        double dd[3] = {d0[0], d0[1], d0[2]};
        rotateVec(dd, Zw, az);
        double rr[3];
        cross(dd, Zw, rr);
        if (len3(rr) < 1e-3) {                       // Blick (fast) senkrecht: bisherige rechts-Achse um Z mitdrehen
            for (int k = 0; k < 3; ++k) rr[k] = r0[k];
            rotateVec(rr, Zw, az);
        }
        normalize(rr);
        double d2[3] = {dd[0], dd[1], dd[2]};
        const double axisEl2[3] = {-rr[0], -rr[1], -rr[2]};
        rotateVec(d2, axisEl2, el);
        normalize(d2);
        if (std::fabs(d2[2]) > 0.9998 && std::fabs(d2[2]) > std::fabs(dd[2]))
            for (int k = 0; k < 3; ++k) d2[k] = dd[k];          // nicht weiter auf den Pol zu
        cross(d2, Zw, r);
        if (len3(r) < 1e-3)
            for (int k = 0; k < 3; ++k) r[k] = rr[k];
        normalize(r);
        cross(r, d2, u);
        normalize(u);
        for (int k = 0; k < 3; ++k) d[k] = d2[k];
    } else {
        const double axisUp[3] = {u0[0], u0[1], u0[2]};
        rotateVec(r, axisUp, az);
        rotateVec(d, axisUp, az);                       // "oben" bleibt (Drehachse)
        const double axisEl[3] = {-r[0], -r[1], -r[2]};  // wie vtkCamera::Elevation
        rotateVec(u, axisEl, el);
        rotateVec(d, axisEl, el);
        normalize(d);
    }
    normalize(u);

    double pos[3], foc[3];
    for (int k = 0; k < 3; ++k) {
        pos[k] = m_orbitPivot[k] - (a * r[k] + b * u[k] + c * d[k]);   // Drehpunkt behaelt seine Lage in der Kamera
        foc[k] = pos[k] + d[k] * dist;
    }
    cam->SetPosition(pos);
    cam->SetFocalPoint(foc);
    cam->SetViewUp(u);
    cam->OrthogonalizeViewUp();

    // Gegenprobe mit VTKs eigener Projektion: Liegt der Drehpunkt nicht mehr dort im Bild, wo er beim Druecken lag, wird die
    // Kamera in der Bildebene nachgefuehrt (zwei Schritte reichen; Pixel je Weltmeter aus der Projektion gemessen).
    for (int iter = 0; iter < 2; ++iter) {
        double now[2];
        if (!pivotDisplay(now))
            break;
        const double ex = m_orbitDisp[0] - now[0], ey = m_orbitDisp[1] - now[1];
        if (std::abs(ex) < 0.05 && std::abs(ey) < 0.05)
            break;
        double rr[3], uu[3], dd[3];
        basis(rr, uu, dd);
        const double eps = std::max(1e-6, dist * 1e-3);
        double probe[2];
        const double saved[3] = {m_orbitPivot[0], m_orbitPivot[1], m_orbitPivot[2]};
        double ppuX = 0, ppuY = 0;
        for (int k = 0; k < 3; ++k)
            m_orbitPivot[k] = saved[k] + rr[k] * eps;
        if (pivotDisplay(probe))
            ppuX = (probe[0] - now[0]) / eps;
        for (int k = 0; k < 3; ++k)
            m_orbitPivot[k] = saved[k] + uu[k] * eps;
        if (pivotDisplay(probe))
            ppuY = (probe[1] - now[1]) / eps;
        for (int k = 0; k < 3; ++k)
            m_orbitPivot[k] = saved[k];
        if (std::abs(ppuX) < 1e-12 || std::abs(ppuY) < 1e-12)
            break;
        // Drehpunkt soll um (ex, ey) Pixel im Bild wandern = Kamera um das Negative davon verschieben
        double shift[3];
        for (int k = 0; k < 3; ++k)
            shift[k] = -(ex / ppuX * rr[k] + ey / ppuY * uu[k]);
        double cp[3], cf[3];
        cam->GetPosition(cp);
        cam->GetFocalPoint(cf);
        for (int k = 0; k < 3; ++k) {
            cp[k] += shift[k];
            cf[k] += shift[k];
        }
        cam->SetPosition(cp);
        cam->SetFocalPoint(cf);
    }
    m_renderer->ResetCameraClippingRange();
    showOrbitMarker(true);
    PF_RENDER();
}

void PointCloudView::setMouseMapping(int selectCode, int rotateCode, int panCode)
{
    m_mapSelect = selectCode;
    m_mapRotate = rotateCode;
    m_mapPan = panCode;
}

void PointCloudView::setSelectionMode(int mode)
{
    m_selMode = std::clamp(mode, 0, 3);
    setCursor(baseCursor());
    if (m_selMode == 0 && m_selecting) {
        m_selecting = false;
        if (m_band)
            m_band->hide();
    }
}

void PointCloudView::setSelectionParams(int pickRadiusPx)
{
    m_pickRadius = std::clamp(pickRadiusPx, 1, 100);
}

void PointCloudView::setSelectionTarget(int target)
{
    m_selTarget = std::clamp(target, 0, 2);
}

int PointCloudView::sphereAt(const QPointF& p) const
{
    if (m_sphereCenters.empty() || m_sphereIdx.size() != m_sphereCenters.size())
        return -1;
    const CameraState cs = cameraState();
    const auto& M = cs.viewProj;
    const double ratio = devicePixelRatioF();
    const double W = std::max(1, width()), H = std::max(1, height());
    const bool parallel = cs.pose[10] > 0.5;
    double bestZ = 1e30;
    int best = -1;
    for (size_t i = 0; i < m_sphereCenters.size(); ++i) {
        const double x = m_sphereCenters[i][0], y = m_sphereCenters[i][1], z = m_sphereCenters[i][2];
        const double cw = M[12] * x + M[13] * y + M[14] * z + M[15];
        if (cw <= 1e-12)
            continue;
        const double nz = (M[8] * x + M[9] * y + M[10] * z + M[11]) / cw;
        if (nz < -1.0 || nz > 1.0 || nz >= bestZ)
            continue;
        const double px = ((M[0] * x + M[1] * y + M[2] * z + M[3]) / cw + 1.0) * 0.5 * W;
        const double py = (1.0 - (M[4] * x + M[5] * y + M[6] * z + M[7]) / cw) * 0.5 * H;
        const double rPx = cs.focalPx * (m_sphereDiam * 0.5) / (parallel ? 1.0 : cw) / std::max(ratio, 1e-9);
        const double r = std::max(rPx, static_cast<double>(m_pickRadius));   // kleine Kugeln bleiben treffbar
        const double dx = px - p.x(), dy = py - p.y();
        if (dx * dx + dy * dy <= r * r) {
            bestZ = nz;
            best = static_cast<int>(i);
        }
    }
    return best >= 0 ? m_sphereIdx[static_cast<size_t>(best)] : -1;
}

void PointCloudView::doPickSphere(const QPointF& p, int op)
{
    std::vector<int> result;
    const int idx = sphereAt(p);
    if (idx >= 0)
        result.push_back(idx);
    emit stationsSelected(std::move(result), op);
}

void PointCloudView::mouseDoubleClickEvent(QMouseEvent* e)
{
    const bool widgetOn = m_boxWidget && m_boxWidget->GetEnabled();
    if (!widgetOn && !m_selecting && m_fwdButton == Qt::NoButton && actionFor(e) == 1) {
        const int idx = sphereAt(e->position());
        if (idx >= 0) {
            emit stationDoubleClicked(idx);
            e->accept();
            return;
        }
        const int sec = sectionPlaneAt(e->position());
        if (sec >= 0) {
            emit sectionDoubleClicked(m_secPlanes[static_cast<size_t>(sec)].id);
            e->accept();
            return;
        }
        const int vsec = verticalPlaneAt(e->position());
        if (vsec >= 0) {
            emit sectionDoubleClicked(m_vPlanes[static_cast<size_t>(vsec)].id);
            e->accept();
            return;
        }
    }
    mousePressEvent(e);
}

void PointCloudView::doWindowSpheres(const QPointF& a, const QPointF& b, int op)
{
    std::vector<int> result;
    if (!m_sphereCenters.empty() && m_sphereIdx.size() == m_sphereCenters.size()) {
        const CameraState cs = cameraState();
        const auto& M = cs.viewProj;
        const double W = std::max(1, width()), H = std::max(1, height());
        const double x0 = std::min(a.x(), b.x()), x1 = std::max(a.x(), b.x());
        const double y0 = std::min(a.y(), b.y()), y1 = std::max(a.y(), b.y());
        for (size_t i = 0; i < m_sphereCenters.size(); ++i) {
            const double x = m_sphereCenters[i][0], y = m_sphereCenters[i][1], z = m_sphereCenters[i][2];
            const double cw = M[12] * x + M[13] * y + M[14] * z + M[15];
            if (cw <= 1e-12)
                continue;
            const double nz = (M[8] * x + M[9] * y + M[10] * z + M[11]) / cw;
            if (nz < -1.0 || nz > 1.0)
                continue;
            const double px = ((M[0] * x + M[1] * y + M[2] * z + M[3]) / cw + 1.0) * 0.5 * W;
            const double py = (1.0 - (M[4] * x + M[5] * y + M[6] * z + M[7]) / cw) * 0.5 * H;
            if (px >= x0 && px <= x1 && py >= y0 && py <= y1)
                result.push_back(m_sphereIdx[i]);
        }
    }
    emit stationsSelected(std::move(result), op);
}

void PointCloudView::setHighlightedStations(std::vector<uint8_t> flags)
{
    if (flags == m_highlight)
        return;
    m_highlight = std::move(flags);
    if (m_chunk.pointCount() > 0)
        rebuild(true);
}

void PointCloudView::doPick(const QPointF& p, int op)
{
    if (m_selTarget == 0) {
        doPickSphere(p, op);
        return;
    }
    std::vector<int> result;
    const size_t n = m_chunk.pointCount();
    if (n > 0 && m_chunk.stationIdx.size() == n) {
        const CameraState cs = cameraState();
        const auto& M = cs.viewProj;
        const double W = std::max(1, width()), H = std::max(1, height());
        const double r2 = static_cast<double>(m_pickRadius) * m_pickRadius;
        double bestZ = 1e30;
        long best = -1;
        for (size_t i = 0; i < n; ++i) {
            const double x = m_chunk.xyz[3 * i], y = m_chunk.xyz[3 * i + 1], z = m_chunk.xyz[3 * i + 2];
            const double cw = M[12] * x + M[13] * y + M[14] * z + M[15];
            if (cw <= 1e-12)
                continue;
            const double px = ((M[0] * x + M[1] * y + M[2] * z + M[3]) / cw + 1.0) * 0.5 * W;
            const double dx = px - p.x();
            if (dx * dx > r2)
                continue;
            const double py = (1.0 - (M[4] * x + M[5] * y + M[6] * z + M[7]) / cw) * 0.5 * H;
            const double dy = py - p.y();
            if (dx * dx + dy * dy > r2)
                continue;
            const double nz = (M[8] * x + M[9] * y + M[10] * z + M[11]) / cw;
            if (nz < -1.0 || nz > 1.0 || nz >= bestZ)
                continue;
            if (m_clipOn && !core::clipContains(m_clipBounds, m_clipYaw, x, y, z))
                continue;
            bestZ = nz;
            best = static_cast<long>(i);
        }
        if (best >= 0)
            result.push_back(static_cast<int>(m_chunk.stationIdx[static_cast<size_t>(best)]));
    }
    emit stationsSelected(std::move(result), op);
}

void PointCloudView::doWindow(const QPointF& a, const QPointF& b, int op)
{
    if (m_selTarget == 0) {
        doWindowSpheres(a, b, op);
        return;
    }
    std::vector<int> result;
    const size_t n = m_chunk.pointCount();
    if (n > 0 && m_chunk.stationIdx.size() == n) {
        const CameraState cs = cameraState();
        const auto& M = cs.viewProj;
        const double W = std::max(1, width()), H = std::max(1, height());
        const double x0 = std::min(a.x(), b.x()), x1 = std::max(a.x(), b.x());
        const double y0 = std::min(a.y(), b.y()), y1 = std::max(a.y(), b.y());
        uint32_t maxIdx = 0;
        for (uint32_t s : m_chunk.stationIdx)
            maxIdx = std::max(maxIdx, s);
        std::vector<uint64_t> total(maxIdx + 1, 0), inside(maxIdx + 1, 0);
        for (size_t i = 0; i < n; ++i) {
            const double x = m_chunk.xyz[3 * i], y = m_chunk.xyz[3 * i + 1], z = m_chunk.xyz[3 * i + 2];
            const double cw = M[12] * x + M[13] * y + M[14] * z + M[15];
            if (cw <= 1e-12)
                continue;
            const double nz = (M[8] * x + M[9] * y + M[10] * z + M[11]) / cw;
            if (nz < -1.0 || nz > 1.0)
                continue;
            if (m_clipOn && !core::clipContains(m_clipBounds, m_clipYaw, x, y, z))
                continue;
            const uint32_t s = m_chunk.stationIdx[i];
            ++total[s];
            const double px = ((M[0] * x + M[1] * y + M[2] * z + M[3]) / cw + 1.0) * 0.5 * W;
            if (px < x0 || px > x1)
                continue;
            const double py = (1.0 - (M[4] * x + M[5] * y + M[6] * z + M[7]) / cw) * 0.5 * H;
            if (py >= y0 && py <= y1)
                ++inside[s];
        }
        for (size_t s = 0; s < total.size(); ++s) {
            if (inside[s] == 0)
                continue;
            if (m_selTarget == 2 || inside[s] == total[s])   // Teilscan: ein Punkt genuegt; gesamter Scan: alle
                result.push_back(static_cast<int>(s));
        }
    }
    emit stationsSelected(std::move(result), op);
}

void PointCloudView::doPointWindow(const QPointF& a, const QPointF& b, int op)
{
    const CameraState cs = cameraState();
    const auto& M = cs.viewProj;
    const double W = std::max(1, width()), H = std::max(1, height());
    const double nx0 = 2.0 * std::min(a.x(), b.x()) / W - 1.0, nx1 = 2.0 * std::max(a.x(), b.x()) / W - 1.0;
    const double ny1 = 1.0 - 2.0 * std::min(a.y(), b.y()) / H, ny0 = 1.0 - 2.0 * std::max(a.y(), b.y()) / H;   // oben/unten
    std::vector<std::array<double, 4>> planes;
    // Clip-Koordinaten: x = M[0..3]*p, y = M[4..7]*p, w = M[12..15]*p; Punkt liegt im Fenster, wenn nx0*w <= x <= nx1*w usw.
    auto comb = [&](int row, double s, double sign) {
        return std::array<double, 4>{sign * (M[row * 4 + 0] - s * M[12]), sign * (M[row * 4 + 1] - s * M[13]),
                                     sign * (M[row * 4 + 2] - s * M[14]), sign * (M[row * 4 + 3] - s * M[15])};
    };
    planes.push_back(comb(0, nx0, 1.0));
    planes.push_back(comb(0, nx1, -1.0));
    planes.push_back(comb(1, ny0, 1.0));
    planes.push_back(comb(1, ny1, -1.0));
    planes.push_back({M[12], M[13], M[14], M[15] - 1e-9});      // vor der Kamera (w > 0)
    emit pointWindowSelected(std::move(planes), op);
}

void PointCloudView::finishSelection(const QPointF& end)
{
    m_selecting = false;
    if (m_band)
        m_band->hide();
    const QPointF d = end - m_selStart;
    const bool moved = d.x() * d.x() + d.y() * d.y() >= 16.0;
    if (m_selMode == 3) {
        if (moved)
            doPointWindow(m_selStart, end, m_selOp);
        else
            emit pointWindowSelected({}, m_selOp);
    } else if (m_selMode == 2 && moved)
        doWindow(m_selStart, end, m_selOp);
    else
        doPick(m_selStart, m_selOp);
}

void PointCloudView::mousePressEvent(QMouseEvent* e)
{
    if (m_pointPick && e->button() == Qt::LeftButton && e->modifiers() == Qt::NoModifier) {
        m_ppPress = e->pos();
        m_ppValid = true;
    }
    if (e->button() == Qt::RightButton) {
        m_rcPress = e->pos();
        m_rcValid = true;
        m_rcMoved = false;
    }
    const bool widgetOn = m_boxWidget && m_boxWidget->GetEnabled();
    if (!m_vPlanes.empty() && !widgetOn && e->button() == Qt::LeftButton && modIndex(e->modifiers()) == 0 && !m_selecting && m_fwdButton == Qt::NoButton) {
        int mode = 0, mask = 0;
        const int h = verticalHit(e->position(), &mode, &mask);
        if (h >= 0) {
            const VerticalPlane& v = m_vPlanes[static_cast<size_t>(h)];
            const VGeo g = vgeo(v);
            double x = 0, y = 0;
            const double zr = mode == 3 ? v.z1 + 0.12 * std::max(g.hgt, 1.0) : g.zm;
            if (mode == 4 && (mask & 12)) {
                m_vDrag = h; m_vMode = mode; m_vMask = mask; m_vStart = v;
                e->accept();
                return;
            }
            if (secPlanePoint(e->position(), zr, x, y)) {
                m_vDrag = h; m_vMode = mode; m_vMask = mask; m_vStart = v;
                m_vX0 = x; m_vY0 = y;
                m_vAng0 = std::atan2(y - g.py, x - g.px);
                e->accept();
                return;
            }
        }
    }
    if (!m_secPlanes.empty() && !widgetOn && e->button() == Qt::LeftButton && modIndex(e->modifiers()) == 0 && !m_selecting && m_fwdButton == Qt::NoButton) {
        int mode = 0, mask = 0, edge = 0;
        const int h = sectionHit(e->position(), &mode, &mask, &edge);
        if (h >= 0) {
            const SectionPlane& s = m_secPlanes[static_cast<size_t>(h)];
            if (mode == 1) {                                   // Rand oder Ecke: Ausdehnung in der Ebene aendern
                double x = 0, y = 0;
                if (secPlanePoint(e->position(), s.z, x, y)) {
                    m_secDrag = h; m_secMode = 1; m_secMask = mask;
                    m_secExt0 = s.extent; m_secX0 = x; m_secY0 = y;
                    e->accept();
                    return;
                }
            } else {
                // Pfeil: senkrechte Achse durch die Mitte; Schnittbreite: senkrechte Achse durch die Mitte der gegriffenen Seite
                const double cx = 0.5 * (s.extent[0] + s.extent[1]), cy = 0.5 * (s.extent[2] + s.extent[3]);
                double px = cx, py = cy;
                if (mode == 2) {
                    const double xs[4] = {0.5 * (s.extent[0] + s.extent[1]), s.extent[1], 0.5 * (s.extent[0] + s.extent[1]), s.extent[0]};
                    const double ys[4] = {s.extent[2], 0.5 * (s.extent[2] + s.extent[3]), s.extent[3], 0.5 * (s.extent[2] + s.extent[3])};
                    px = xs[edge]; py = ys[edge];
                }
                m_gzDragPivot = {px, py, s.z};
                double t0 = 0;
                if (gizmoAxisParam(e->position(), 2, t0)) {
                    m_secDrag = h; m_secMode = mode; m_secMask = mask;
                    m_secT0 = t0;
                    m_secZ0 = s.z;
                    m_secThick0 = s.thickness;
                    e->accept();
                    return;
                }
            }
        }
    }
    if (m_gzVisible && !widgetOn && e->button() == Qt::LeftButton && modIndex(e->modifiers()) >= 0 && modIndex(e->modifiers()) <= 2
        && !m_selecting && m_fwdButton == Qt::NoButton) {
        const int h = gizmoHit(e->position());
        if (h >= 0) {
            gizmoBeginDrag(h, e->position());
            e->accept();
            return;
        }
    }
    if (e->button() == Qt::LeftButton && (e->modifiers() & Qt::ControlModifier) && widgetOn) {
        bool ok = false;
        const double a = mouseAngle(e->position(), &ok);
        if (ok) {
            m_rotating = true;
            m_rotLast = a;
            setPreview(true);
            e->accept();
            return;
        }
    }
    if (widgetOn && e->button() == Qt::LeftButton && modIndex(e->modifiers()) == 0) {
        QVTKOpenGLNativeWidget::mousePressEvent(e);        // linke Taste gehoert dem Begrenzungsquader
        return;
    }
    if (m_selecting || m_fwdButton != Qt::NoButton) {      // schon eine Taste aktiv
        e->accept();
        return;
    }
    const int act = actionFor(e);
    if (act == 1) {
        if (!widgetOn && m_selMode != 0) {
            m_selecting = true;
            m_selPhys = e->button();
            m_selStart = e->position();
            const int selMod = m_mapSelect / 3;
            m_selOp = selMod != 0 ? 0 : (e->modifiers() & Qt::ShiftModifier) ? 1 : (e->modifiers() & Qt::ControlModifier) ? 2 : 0;
        }
    } else if (act == 2 || act == 3) {
        m_fwdPhys = e->button();
        m_fwdButton = act == 2 ? Qt::MiddleButton : Qt::RightButton;
        if (act == 2)
            beginOrbit(e->position());                     // Drehen um den angeklickten Punkt bzw. den Schwerpunkt
        else
            forwardMouse(e, QEvent::MouseButtonPress, m_fwdButton);
    }
    e->accept();
}

void PointCloudView::mouseMoveEvent(QMouseEvent* e)
{
    if (m_rcValid && (e->pos() - m_rcPress).manhattanLength() > 4)
        m_rcMoved = true;
    if (m_vDrag >= 0) {
        verticalDragTo(e->position(), false);
        e->accept();
        return;
    }
    if (m_secDrag >= 0) {
        if (static_cast<size_t>(m_secDrag) < m_secPlanes.size()) {
            SectionPlane& s = m_secPlanes[static_cast<size_t>(m_secDrag)];
            if (m_secMode == 1) {
                double x = 0, y = 0;
                if (secPlanePoint(e->position(), s.z, x, y)) {
                    constexpr double kMin = 0.05;
                    const double dx = x - m_secX0, dy = y - m_secY0;
                    auto e0 = m_secExt0;
                    if (m_secMask & 1) e0[0] = std::min(e0[0] + dx, m_secExt0[1] - kMin);
                    if (m_secMask & 2) e0[1] = std::max(e0[1] + dx, m_secExt0[0] + kMin);
                    if (m_secMask & 4) e0[2] = std::min(e0[2] + dy, m_secExt0[3] - kMin);
                    if (m_secMask & 8) e0[3] = std::max(e0[3] + dy, m_secExt0[2] + kMin);
                    s.extent = e0;
                    buildSectionActor(static_cast<size_t>(m_secDrag));
                    PF_RENDER();
                    emit sectionEdited(s.id, s.extent, s.thickness, true, false);
                }
            } else {
                double t = 0;
                if (gizmoAxisParam(e->position(), 2, t)) {
                    if (m_secMode == 2) {               // Schnittbreite: Begrenzung folgt der Maus, die Ebene bleibt in der Mitte
                        const double dt = (t - m_secT0) * (m_secMask == 1 ? 1.0 : -1.0);
                        s.thickness = std::max(0.001, m_secThick0 + 2.0 * dt);
                        buildSectionActor(static_cast<size_t>(m_secDrag));
                        PF_RENDER();
                        emit sectionEdited(s.id, s.extent, s.thickness, false, false);
                    } else {
                        s.z = m_secZ0 + (t - m_secT0);
                        buildSectionActor(static_cast<size_t>(m_secDrag));
                        PF_RENDER();
                        emit sectionMoving(s.id, s.z);
                    }
                }
            }
        }
        e->accept();
        return;
    }
    if (m_gzDrag >= 0) {
        gizmoDrag(e->position(), (e->modifiers() & Qt::ShiftModifier) != 0);
        e->accept();
        return;
    }
    if (m_gzVisible && e->buttons() == Qt::NoButton && !m_rotating && !m_selecting && m_fwdButton == Qt::NoButton)
        gizmoSetHover(gizmoHit(e->position()));
    if (m_rotating) {
        bool ok = false;
        const double a = mouseAngle(e->position(), &ok);
        if (ok) {
            double d = a - m_rotLast;
            const double pi = 3.14159265358979323846;
            while (d > pi) d -= 2 * pi;
            while (d < -pi) d += 2 * pi;
            m_rotLast = a;
            BoxState s = readBoxState();
            s.yaw += d;
            placeBox(s);
            const std::array<double, 6> b = clipBoxWidgetBounds();
            setClipBox(true, b, s.yaw, /*render=*/false);
            PF_RENDER();
            emit clipBoxEdited(b, s.yaw, false);
        }
        e->accept();
        return;
    }
    if (m_orbiting) {
        const QPointF d = e->position() - m_orbitLast;
        m_orbitLast = e->position();
        orbitBy(d.x(), d.y());
        e->accept();
        return;
    }
    if (m_fwdButton != Qt::NoButton) {
        forwardMouse(e, QEvent::MouseMove, m_fwdButton);
        e->accept();
        return;
    }
    if (m_selecting) {
        if (m_selMode == 2 || m_selMode == 3) {
            const QPointF d = e->position() - m_selStart;
            if (d.x() * d.x() + d.y() * d.y() >= 16.0) {
                if (!m_band)
                    m_band = new QRubberBand(QRubberBand::Rectangle, this);
                m_band->setGeometry(QRect(m_selStart.toPoint(), e->position().toPoint()).normalized());
                m_band->show();
            }
        }
        e->accept();
        return;
    }
    QVTKOpenGLNativeWidget::mouseMoveEvent(e);
}

void PointCloudView::mouseReleaseEvent(QMouseEvent* e)
{
    if (m_pointPick && m_ppValid && e->button() == Qt::LeftButton) {
        m_ppValid = false;
        if ((e->pos() - m_ppPress).manhattanLength() < 5) {
            double p[3];
            if (pickPivot(e->position(), p))
                emit pointPicked(p[0], p[1], p[2]);
            else
                emit pointPickMissed();
            e->accept();
            return;
        }
    }
    if (e->button() == Qt::RightButton && m_rcValid) {
        m_rcValid = false;
        if (!m_rcMoved) {
            const QString id = targetAt(e->position());
            if (!id.isEmpty()) {
                const QPoint gp = e->globalPosition().toPoint();
                QTimer::singleShot(0, this, [this, id, gp] { emit targetContextRequested(id, gp); });
            }
        }
    }
    if (m_vDrag >= 0) {
        if (e->button() == Qt::LeftButton) {
            verticalDragTo(e->position(), true);
            m_vDrag = -1;
            m_vMode = 0;
        }
        e->accept();
        return;
    }
    if (m_secDrag >= 0) {
        if (e->button() == Qt::LeftButton) {
            const int idx = m_secDrag;
            m_secDrag = -1;
            if (static_cast<size_t>(idx) < m_secPlanes.size()) {
                const SectionPlane& s = m_secPlanes[static_cast<size_t>(idx)];
                if (m_secMode == 0)
                    emit sectionMoved(s.id, s.z);
                else
                    emit sectionEdited(s.id, s.extent, s.thickness, m_secMode == 1, true);
            }
            m_secMode = 0;
        }
        e->accept();
        return;
    }
    if (m_gzDrag >= 0) {
        if (e->button() == Qt::LeftButton)
            gizmoEndDrag();
        e->accept();
        return;
    }
    if (m_rotating && e->button() == Qt::LeftButton) {
        m_rotating = false;
        setPreview(false);
        PF_RENDER();
        emit clipBoxEdited(clipBoxWidgetBounds(), clipBoxWidgetYaw(), true);
        e->accept();
        return;
    }
    if (m_fwdButton != Qt::NoButton) {
        if (e->button() == m_fwdPhys) {
            if (m_orbiting) {
                m_orbiting = false;
                showOrbitMarker(false);
            } else
                forwardMouse(e, QEvent::MouseButtonRelease, m_fwdButton);
            m_fwdButton = Qt::NoButton;
            m_fwdPhys = Qt::NoButton;
        }
        e->accept();
        return;
    }
    if (m_selecting) {
        if (e->button() == m_selPhys)
            finishSelection(e->position());
        e->accept();
        return;
    }
    if (e->button() == Qt::LeftButton && m_boxWidget && m_boxWidget->GetEnabled()) {
        QVTKOpenGLNativeWidget::mouseReleaseEvent(e);
        return;
    }
    e->accept();
}

// =============================================================================================================
// Gizmo zum Verschieben und Drehen
// =============================================================================================================

namespace {
constexpr double kGzRing = 0.65;       // Ringradius im Verhaeltnis zur Pfeillaenge
constexpr double kGzArrowFrom = 0.22;  // Pfeil ist erst ab hier anklickbar (der Bereich um die Mitte gehoert den Ringen)
constexpr double kGzTolPx = 7.0;

// Achse k (0 X, 1 Y, 2 Z) und die Grundvektoren der Drehebene (u x v = Achse, rechtshaendig)
void gzAxis(int k, double e[3])
{
    e[0] = e[1] = e[2] = 0.0;
    e[k] = 1.0;
}
void gzPlane(int k, double u[3], double v[3])
{
    gzAxis((k + 1) % 3, u);
    gzAxis((k + 2) % 3, v);
}
double distToSegment(double px, double py, double ax, double ay, double bx, double by)
{
    const double dx = bx - ax, dy = by - ay;
    const double l2 = dx * dx + dy * dy;
    double t = l2 > 1e-12 ? ((px - ax) * dx + (py - ay) * dy) / l2 : 0.0;
    t = std::clamp(t, 0.0, 1.0);
    return std::hypot(px - (ax + t * dx), py - (ay + t * dy));
}
}  // namespace

QCursor PointCloudView::baseCursor() const
{
    return (m_selMode == 0 && !m_pointPick) ? QCursor(Qt::ArrowCursor) : QCursor(Qt::CrossCursor);
}

void PointCloudView::ensureGizmo()
{
    if (m_gzOverlay)
        return;
    setMouseTracking(true);                      // Hervorheben der Griffe ohne gedrueckte Taste
    m_gzOverlay = vtkSmartPointer<vtkRenderer>::New();
    m_gzOverlay->SetLayer(1);
    m_gzOverlay->SetPreserveColorBuffer(1);     // Hintergrund der Punkte bleibt
    m_gzOverlay->SetPreserveDepthBuffer(0);     // Tiefe wird geloescht: das Gizmo liegt immer vorn
    m_gzOverlay->InteractiveOff();
    m_gzOverlay->SetActiveCamera(m_renderer->GetActiveCamera());
    m_window->SetNumberOfLayers(2);
    m_window->AddRenderer(m_gzOverlay);

    for (int k = 0; k < 3; ++k) {
        vtkNew<vtkArrowSource> arrow;
        arrow->SetTipResolution(18);
        arrow->SetShaftResolution(12);
        arrow->SetTipLength(0.22);
        arrow->SetTipRadius(0.055);
        arrow->SetShaftRadius(0.014);
        vtkNew<vtkPolyDataMapper> map;
        map->SetInputConnection(arrow->GetOutputPort());
        m_gzActors[static_cast<size_t>(k)] = vtkSmartPointer<vtkActor>::New();
        m_gzActors[static_cast<size_t>(k)]->SetMapper(map);
        vtkNew<vtkRegularPolygonSource> ring;
        ring->SetNumberOfSides(96);
        ring->SetRadius(kGzRing);
        ring->SetGeneratePolygon(0);
        ring->SetGeneratePolyline(1);
        vtkNew<vtkPolyDataMapper> rmap;
        rmap->SetInputConnection(ring->GetOutputPort());
        m_gzActors[static_cast<size_t>(3 + k)] = vtkSmartPointer<vtkActor>::New();
        m_gzActors[static_cast<size_t>(3 + k)]->SetMapper(rmap);
        m_gzActors[static_cast<size_t>(3 + k)]->GetProperty()->SetLineWidth(3.0f);
    }
    for (auto& a : m_gzActors) {
        a->GetProperty()->LightingOff();
        a->PickableOff();
        m_gzOverlay->AddActor(a);
    }
    m_gzOutline = vtkSmartPointer<vtkOutlineSource>::New();
    vtkNew<vtkPolyDataMapper> omap;
    omap->SetInputConnection(m_gzOutline->GetOutputPort());
    m_gzBoxActor = vtkSmartPointer<vtkActor>::New();
    m_gzBoxActor->SetMapper(omap);
    m_gzBoxActor->GetProperty()->SetColor(1.0, 0.85, 0.1);
    m_gzBoxActor->GetProperty()->SetLineWidth(2.0f);
    m_gzBoxActor->GetProperty()->LightingOff();
    m_gzBoxActor->PickableOff();
    m_gzBoxActor->SetVisibility(0);
    m_gzOverlay->AddActor(m_gzBoxActor);

    m_gzLabel = new QLabel(this);
    m_gzLabel->setStyleSheet(QStringLiteral("background: rgba(30,30,30,210); color: white; padding: 3px 8px; border-radius: 3px;"));
    m_gzLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_gzLabel->move(12, 12);
    m_gzLabel->hide();
}

void PointCloudView::setGizmo(bool visible, const std::array<double, 3>& pivot)
{
    if (!visible && !m_gzOverlay) {
        m_gzVisible = false;
        return;
    }
    ensureGizmo();
    if (m_gzDrag >= 0 && (!visible || pivot != m_gzDragPivot))
        gizmoEndDrag();
    m_gzVisible = visible;
    m_gzPivot = pivot;
    if (!visible) {
        m_gzHover = -1;
        setCursor(baseCursor());
    }
    updateGizmo(true);
}

void PointCloudView::setGizmoSize(int px)
{
    const int v = std::clamp(px, 30, 600);
    if (v == m_gzSizePx)
        return;
    m_gzSizePx = v;
    if (m_gzVisible)
        updateGizmo(true);
}

void PointCloudView::setGizmoTiltAllowed(bool allowed)
{
    if (allowed == m_gzTiltAllowed)
        return;
    m_gzTiltAllowed = allowed;
    if (m_gzVisible)
        updateGizmo(true);
}

void PointCloudView::setGizmoTiltConfirm(std::function<bool(int)> confirm)
{
    m_gzTiltConfirm = std::move(confirm);
}

void PointCloudView::setGizmoAngleUnit(int unit)
{
    m_gzAngleUnit = unit == 1 ? 1 : 0;
}

// Welt-Einheiten je Bildschirmpixel (logisch) in der Tiefe des Punktes w.
double PointCloudView::unitsPerPixel(const double w[3]) const
{
    vtkCamera* cam = m_renderer->GetActiveCamera();
    const double H = std::max(1, height());
    if (cam->GetParallelProjection())
        return 2.0 * cam->GetParallelScale() / H;
    double pos[3], fp[3];
    cam->GetPosition(pos);
    cam->GetFocalPoint(fp);
    double dir[3] = {fp[0] - pos[0], fp[1] - pos[1], fp[2] - pos[2]};
    const double len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (len < 1e-12)
        return 1e-3;
    double depth = 0.0;
    for (int k = 0; k < 3; ++k)
        depth += (w[k] - pos[k]) * dir[k] / len;
    depth = std::max(depth, 1e-6);
    const double half = std::tan(cam->GetViewAngle() * 0.5 * 3.14159265358979323846 / 180.0);
    return 2.0 * depth * half / H;
}

bool PointCloudView::project(const double w[3], double& px, double& py) const
{
    const CameraState cs = cameraState();
    const auto& M = cs.viewProj;
    const double cw = M[12] * w[0] + M[13] * w[1] + M[14] * w[2] + M[15];
    if (cw <= 1e-12)
        return false;
    const double W = std::max(1, width()), H = std::max(1, height());
    px = ((M[0] * w[0] + M[1] * w[1] + M[2] * w[2] + M[3]) / cw + 1.0) * 0.5 * W;
    py = (1.0 - (M[4] * w[0] + M[5] * w[1] + M[6] * w[2] + M[7]) / cw) * 0.5 * H;
    return true;
}

bool PointCloudView::visiblePointBounds(std::array<double, 6>& out, double yaw) const
{
    if (!m_ptsArr || !m_colArr)
        return false;
    const CameraState cs = cameraState();
    const auto& M = cs.viewProj;
    const vtkIdType n = m_ptsArr->GetNumberOfTuples();
    if (n <= 0)
        return false;
    const vtkIdType stride = std::max<vtkIdType>(1, n / 1'500'000);
    const float* p = m_ptsArr->GetPointer(0);
    const unsigned char* col = m_colArr->GetPointer(0);
    out = {1e300, -1e300, 1e300, -1e300, 1e300, -1e300};
    bool any = false;
    const double yc = std::cos(yaw), ys = std::sin(yaw);
    for (vtkIdType i = 0; i < n; i += stride) {
        if (col[4 * i + 3] == 0)
            continue;                                           // ausgeblendeter Punkt
        const double x = p[3 * i], y = p[3 * i + 1], z = p[3 * i + 2];
        if (m_clipOn && !core::clipContains(m_clipBounds, m_clipYaw, x, y, z))
            continue;                                           // von der Begrenzung abgeschnitten, also nicht zu sehen
        const double cw = M[12] * x + M[13] * y + M[14] * z + M[15];
        if (cw <= 1e-12)
            continue;
        const double nx = (M[0] * x + M[1] * y + M[2] * z + M[3]) / cw;
        const double ny = (M[4] * x + M[5] * y + M[6] * z + M[7]) / cw;
        const double nz = (M[8] * x + M[9] * y + M[10] * z + M[11]) / cw;
        if (nx < -1 || nx > 1 || ny < -1 || ny > 1 || nz < -1 || nz > 1)
            continue;
        const double lx = yc * x + ys * y, ly = -ys * x + yc * y;          // im gedrehten System
        out[0] = std::min(out[0], lx); out[1] = std::max(out[1], lx);
        out[2] = std::min(out[2], ly); out[3] = std::max(out[3], ly);
        out[4] = std::min(out[4], z); out[5] = std::max(out[5], z);
        any = true;
    }
    if (any && yaw != 0.0) {                                                // Quader vor dem Drehen um die Mitte, in Szenenkoordinaten
        const double mx = 0.5 * (out[0] + out[1]), my = 0.5 * (out[2] + out[3]);
        const double hx = 0.5 * (out[1] - out[0]), hy = 0.5 * (out[3] - out[2]);
        const double cx = yc * mx - ys * my, cy = ys * mx + yc * my;
        out[0] = cx - hx; out[1] = cx + hx; out[2] = cy - hy; out[3] = cy + hy;
    }
    return any;
}

// Strahl durch den Bildpunkt p: Ursprung o (Nahebene) und Richtung d (normiert).
void PointCloudView::screenRay(const QPointF& p, double o[3], double d[3]) const
{
    const double dpr = devicePixelRatioF();
    const double x = p.x() * dpr, y = (height() - p.y()) * dpr;
    double w0[4], w1[4];
    m_renderer->SetDisplayPoint(x, y, 0.0);
    m_renderer->DisplayToWorld();
    m_renderer->GetWorldPoint(w0);
    m_renderer->SetDisplayPoint(x, y, 1.0);
    m_renderer->DisplayToWorld();
    m_renderer->GetWorldPoint(w1);
    for (int k = 0; k < 3; ++k) {
        if (w0[3] != 0.0) w0[k] /= w0[3];
        if (w1[3] != 0.0) w1[k] /= w1[3];
        o[k] = w0[k];
        d[k] = w1[k] - w0[k];
    }
    const double l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l > 1e-30)
        for (int k = 0; k < 3; ++k)
            d[k] /= l;
}

void PointCloudView::updateGizmo(bool render)
{
    if (!m_gzOverlay)
        return;
    const bool show = m_gzVisible;
    for (auto& a : m_gzActors)
        a->SetVisibility(show ? 1 : 0);
    m_gzBoxActor->SetVisibility(show && m_gzDrag >= 0 ? 1 : 0);
    if (show) {
        const bool translating = m_gzDrag >= 0 && m_gzDrag < 3;
        double c[3] = {m_gzPivot[0] + (translating ? m_gzDelta[0] : 0.0), m_gzPivot[1] + (translating ? m_gzDelta[1] : 0.0),
                       m_gzPivot[2] + (translating ? m_gzDelta[2] : 0.0)};
        const double L = m_gzSizePx * unitsPerPixel(c);
        const double axisCol[3][3] = {{0.92, 0.22, 0.22}, {0.22, 0.75, 0.22}, {0.27, 0.47, 0.96}};
        for (int h = 0; h < 6; ++h) {
            vtkNew<vtkTransform> t;
            t->Translate(c[0], c[1], c[2]);
            t->Scale(L, L, L);
            const int k = h % 3;
            if (h < 3) {                       // Pfeil: Quelle zeigt nach +X
                if (k == 1) t->RotateZ(90.0);
                if (k == 2) t->RotateY(-90.0);
            } else {                           // Ring: Quelle liegt in der XY-Ebene (Normale Z)
                if (k == 0) t->RotateY(90.0);
                if (k == 1) t->RotateX(-90.0);
            }
            vtkActor* a = m_gzActors[static_cast<size_t>(h)];
            a->SetUserTransform(t);
            const bool active = h == m_gzHover || h == m_gzDrag;
            double col[3] = {axisCol[k][0], axisCol[k][1], axisCol[k][2]};
            if (active) {
                col[0] = 1.0; col[1] = 0.88; col[2] = 0.1;
            } else if (h >= 3 && k < 2 && !m_gzTiltAllowed) {     // Neigung gesperrt: grau
                col[0] = col[1] = col[2] = 0.55;
            }
            a->GetProperty()->SetColor(col);
        }
        if (m_gzDrag >= 0) {                  // Vorschau-Rahmen
            vtkNew<vtkTransform> t;
            if (m_gzDrag < 3) {
                t->Translate(m_gzDelta[0], m_gzDelta[1], m_gzDelta[2]);
            } else {
                double e[3];
                gzAxis(m_gzDrag - 3, e);
                t->Translate(m_gzPivot[0], m_gzPivot[1], m_gzPivot[2]);
                t->RotateWXYZ(m_gzAngle * 180.0 / 3.14159265358979323846, e[0], e[1], e[2]);
                t->Translate(-m_gzPivot[0], -m_gzPivot[1], -m_gzPivot[2]);
            }
            m_gzBoxActor->SetUserTransform(t);
        }
    }
    if (render && renderWindow())
        PF_RENDER();
}

int PointCloudView::gizmoHit(const QPointF& p) const
{
    if (!m_gzVisible || !m_gzOverlay)
        return -1;
    double c[3] = {m_gzPivot[0], m_gzPivot[1], m_gzPivot[2]};
    const double L = m_gzSizePx * unitsPerPixel(c);
    double sx, sy;
    if (!project(c, sx, sy))
        return -1;
    int best = -1;
    double bestD = kGzTolPx;
    // Ringe
    for (int k = 0; k < 3; ++k) {
        double u[3], v[3];
        gzPlane(k, u, v);
        constexpr int N = 72;
        double lx = 0, ly = 0;
        bool haveLast = false;
        for (int i = 0; i <= N; ++i) {
            const double a = 2.0 * 3.14159265358979323846 * i / N;
            double w[3];
            for (int j = 0; j < 3; ++j)
                w[j] = c[j] + L * kGzRing * (std::cos(a) * u[j] + std::sin(a) * v[j]);
            double x, y;
            if (!project(w, x, y)) {
                haveLast = false;
                continue;
            }
            if (haveLast) {
                const double d = distToSegment(p.x(), p.y(), lx, ly, x, y);
                if (d < bestD) {
                    bestD = d;
                    best = 3 + k;
                }
            }
            lx = x; ly = y; haveLast = true;
        }
    }
    // Pfeile haben bei gleichem Abstand Vorrang (kleine Toleranz zugunsten des Pfeils)
    for (int k = 0; k < 3; ++k) {
        double e[3];
        gzAxis(k, e);
        double a[3], b[3];
        for (int j = 0; j < 3; ++j) {
            a[j] = c[j] + L * kGzArrowFrom * e[j];
            b[j] = c[j] + L * 1.0 * e[j];
        }
        double ax, ay, bx, by;
        if (!project(a, ax, ay) || !project(b, bx, by))
            continue;
        const double d = distToSegment(p.x(), p.y(), ax, ay, bx, by) - 1.5;
        if (d < bestD) {
            bestD = d;
            best = k;
        }
    }
    return best;
}

void PointCloudView::gizmoSetHover(int h)
{
    if (h == m_gzHover)
        return;
    m_gzHover = h;
    setCursor(h >= 0 ? QCursor(Qt::PointingHandCursor) : baseCursor());
    updateGizmo(true);
}

// Parameter des der Maus naechsten Punktes auf der Achse k durch den Drehpunkt (Welt-Einheiten ab dem Drehpunkt).
bool PointCloudView::gizmoAxisParam(const QPointF& p, int axis, double& t) const
{
    double o[3], r[3], e[3];
    screenRay(p, o, r);
    gzAxis(axis, e);
    const double b = r[axis];                                    // r . e
    const double denom = 1.0 - b * b;
    if (denom < 1e-4)
        return false;                                            // Achse zeigt (fast) zur Kamera
    const double w0[3] = {o[0] - m_gzDragPivot[0], o[1] - m_gzDragPivot[1], o[2] - m_gzDragPivot[2]};
    const double d = r[0] * w0[0] + r[1] * w0[1] + r[2] * w0[2];
    const double ee = w0[axis];                                  // e . w0
    t = (ee - b * d) / denom;
    return true;
}

// Winkel des Punktes unter der Maus in der Ebene senkrecht zur Achse k durch den Drehpunkt.
bool PointCloudView::gizmoPlaneAngle(const QPointF& p, int axis, double& angle) const
{
    double o[3], r[3];
    screenRay(p, o, r);
    const double rn = r[axis];                                   // r . e
    if (std::fabs(rn) < 0.08)
        return false;                                            // Ebene steht (fast) senkrecht zum Bild
    const double t = (m_gzDragPivot[axis] - o[axis]) / rn;
    double q[3];
    for (int j = 0; j < 3; ++j)
        q[j] = o[j] + t * r[j] - m_gzDragPivot[j];
    double u[3], v[3];
    gzPlane(axis, u, v);
    const double qu = q[0] * u[0] + q[1] * u[1] + q[2] * u[2];
    const double qv = q[0] * v[0] + q[1] * v[1] + q[2] * v[2];
    if (qu * qu + qv * qv < 1e-18)
        return false;
    angle = std::atan2(qv, qu);
    return true;
}

// Rahmen um die Punkte der gewaehlten Scans (Vorschau waehrend des Ziehens).
void PointCloudView::gizmoComputeBox()
{
    double b[6] = {1e300, -1e300, 1e300, -1e300, 1e300, -1e300};
    bool any = false;
    const size_t n = m_chunk.pointCount();
    if (!m_highlight.empty() && m_chunk.stationIdx.size() == n)
        for (size_t i = 0; i < n; ++i) {
            const uint32_t s = m_chunk.stationIdx[i];
            if (s >= m_highlight.size() || !m_highlight[s])
                continue;
            for (int k = 0; k < 3; ++k) {
                const double v = m_chunk.xyz[3 * i + static_cast<size_t>(k)];
                b[2 * k] = std::min(b[2 * k], v);
                b[2 * k + 1] = std::max(b[2 * k + 1], v);
            }
            any = true;
        }
    if (!any) {                                  // keine Punkte angezeigt: kleiner Rahmen um den Drehpunkt
        const double r = 0.5 * m_gzSizePx * unitsPerPixel(m_gzPivot.data());
        for (int k = 0; k < 3; ++k) {
            b[2 * k] = m_gzPivot[static_cast<size_t>(k)] - r;
            b[2 * k + 1] = m_gzPivot[static_cast<size_t>(k)] + r;
        }
    }
    m_gzOutline->SetBounds(b);
    m_gzOutline->Update();
}

bool PointCloudView::gizmoBeginDrag(int handle, const QPointF& p)
{
    m_gzDragPivot = m_gzPivot;
    const int axis = handle % 3;
    if (handle >= 3 && axis < 2 && !m_gzTiltAllowed) {
        // Neigung: erst nachfragen (Hinweisfenster). Der Aufrufer stellt dabei "Horizontale beibehalten" ab.
        if (!m_gzTiltConfirm || !m_gzTiltConfirm(axis))
            return false;
        m_gzTiltAllowed = true;
        if (!(QGuiApplication::mouseButtons() & Qt::LeftButton)) {     // waehrend des Hinweisfensters losgelassen
            updateGizmo(true);
            return false;
        }
    }
    double t0 = 0.0;
    if (handle < 3) {
        if (!gizmoAxisParam(p, axis, t0))
            return false;
    } else if (!gizmoPlaneAngle(p, axis, t0)) {
        return false;
    }
    gizmoComputeBox();
    m_gzDrag = handle;
    m_gzT0 = t0;
    m_gzLastAngle = t0;
    m_gzAngleRaw = 0.0;
    m_gzAngle = 0.0;
    m_gzDelta = {0, 0, 0};
    updateGizmo(true);
    return true;
}

void PointCloudView::gizmoDrag(const QPointF& p, bool snap)
{
    if (m_gzDrag < 0)
        return;
    const int axis = m_gzDrag % 3;
    const double pi = 3.14159265358979323846;
    QString text;
    if (m_gzDrag < 3) {
        double t;
        if (!gizmoAxisParam(p, axis, t))
            return;
        double d = t - m_gzT0;
        if (snap)
            d = std::round(d / 0.01) * 0.01;                 // Umschalt: auf Zentimeter
        m_gzDelta = {0, 0, 0};
        m_gzDelta[static_cast<size_t>(axis)] = d;
        text = QStringLiteral("Δ%1 = %2 m").arg(QChar(u'X' + axis)).arg(QLocale().toString(d, 'f', 3));
    } else {
        double a;
        if (!gizmoPlaneAngle(p, axis, a))
            return;
        double d = a - m_gzLastAngle;
        while (d > pi) d -= 2 * pi;
        while (d < -pi) d += 2 * pi;
        m_gzLastAngle = a;
        m_gzAngleRaw += d;
        const double step = snap ? 5.0 * pi / 180.0 : 0.0;
        m_gzAngle = snap ? std::round(m_gzAngleRaw / step) * step : m_gzAngleRaw;
        const double shown = m_gzAngleUnit == 1 ? m_gzAngle * 180.0 / pi : m_gzAngle * 200.0 / pi;
        text = QStringLiteral("Drehung um %1: %2 %3").arg(QChar(u'X' + axis)).arg(QLocale().toString(shown, 'f', 4))
                   .arg(m_gzAngleUnit == 1 ? QStringLiteral("°") : QStringLiteral("gon"));
    }
    if (m_gzDrag < 3)
        emit gizmoMoving(m_gzDelta, -1, 0.0);
    else
        emit gizmoMoving({0, 0, 0}, m_gzDrag - 3, m_gzAngle);
    if (m_gzLabel) {
        m_gzLabel->setText(text);
        m_gzLabel->adjustSize();
        m_gzLabel->show();
        m_gzLabel->raise();
    }
    updateGizmo(true);
}

void PointCloudView::gizmoEndDrag()
{
    if (m_gzDrag < 0)
        return;
    const int handle = m_gzDrag;
    const std::array<double, 3> delta = m_gzDelta;
    const double angle = m_gzAngle;
    m_gzDrag = -1;
    m_gzDelta = {0, 0, 0};
    m_gzAngle = 0.0;
    if (m_gzLabel)
        m_gzLabel->hide();
    updateGizmo(true);
    if (handle < 3) {
        if (std::fabs(delta[0]) + std::fabs(delta[1]) + std::fabs(delta[2]) > 1e-9)
            emit gizmoReleased(delta, -1, 0.0);
    } else if (std::fabs(angle) > 1e-9) {
        emit gizmoReleased({0, 0, 0}, handle - 3, angle);
    }
}

}  // namespace pc::render
