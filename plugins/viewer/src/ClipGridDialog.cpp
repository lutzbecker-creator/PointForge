#include "ClipGridDialog.h"
#include <pc/core/ApplicationContext.h>
#include <pc/core/TileGrid.h>
#include <pc/core/UndoStack.h>
#include <pc/core/ViewManager.h>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <cmath>

namespace pcviewer {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr int kMaxTiles = 2000;

QDoubleSpinBox* makeSpin(double lo, double hi, int dec, const QString& suffix = QString())
{
    auto* s = new QDoubleSpinBox;
    s->setRange(lo, hi);
    s->setDecimals(dec);
    s->setSingleStep(1.0);
    s->setKeyboardTracking(false);
    s->setSuffix(suffix);
    return s;
}
}  // namespace

ClipGridDialog::ClipGridDialog(core::ApplicationContext& ctx, std::function<std::array<double, 6>()> extent,
                               std::function<void(const std::vector<core::ClipRegion>&)> showPreview,
                               std::function<void()> hidePreview, QWidget* parent)
    : QDialog(parent), m_ctx(ctx), m_extent(std::move(extent)), m_showPreview(std::move(showPreview)),
      m_hidePreview(std::move(hidePreview))
{
    setWindowTitle(QStringLiteral("Ausschnitte als Raster erzeugen"));
    setAttribute(Qt::WA_DeleteOnClose);
    setModal(false);

    auto* root = new QVBoxLayout(this);
    auto* hint = new QLabel(QStringLiteral("Der Begrenzungsquader ist der erste Ausschnitt. Die Werte lassen sich hier eingeben oder durch "
                               "Ziehen des Quaders im Viewer ändern. Daraus entstehen Ausschnitte gleicher Größe nach rechts "
                               "(X des Quaders) und nach oben (Y des Quaders)."));
    hint->setWordWrap(true);
    root->addWidget(hint);

    auto* boxGroup = new QGroupBox(QStringLiteral("Begrenzungsquader"));
    auto* g = new QGridLayout(boxGroup);
    g->addWidget(new QLabel(QStringLiteral("Größe")), 0, 1);
    g->addWidget(new QLabel(QStringLiteral("Position (untere Ecke)")), 0, 2);
    const char* axes[3] = {"X", "Y", "Z"};
    for (int k = 0; k < 3; ++k) {
        m_size[k] = makeSpin(0.001, 1e7, 3, QStringLiteral(" m"));
        m_pos[k] = makeSpin(-1e9, 1e9, 3, QStringLiteral(" m"));
        g->addWidget(new QLabel(QString::fromLatin1(axes[k])), k + 1, 0);
        g->addWidget(m_size[k], k + 1, 1);
        g->addWidget(m_pos[k], k + 1, 2);
    }
    m_yaw = makeSpin(-360.0, 360.0, 1, QStringLiteral("°"));
    g->addWidget(new QLabel(QStringLiteral("Drehung")), 4, 0);
    g->addWidget(m_yaw, 4, 1);
    auto* cornerBtn = new QPushButton(QStringLiteral("Untere linke Ecke"));
    cornerBtn->setToolTip(QStringLiteral("Setzt den Quader in die untere linke Ecke des beim Start angezeigten Ausschnitts (bei Gesamt der Punktwolke): "
                                         "linke Kante an das kleinste X, untere Kante an das kleinste Y, Boden an das kleinste Z. "
                                         "Von dort wächst das Raster nach rechts und oben. Die Größe bleibt."));
    g->addWidget(cornerBtn, 4, 2);
    connect(cornerBtn, &QPushButton::clicked, this, [this] {
        if (!m_extent)
            return;
        const auto e = m_extent();                      // xmin,xmax,ymin,ymax,zmin,zmax (Welt)
        m_pos[0]->setValue(e[0]);
        m_pos[1]->setValue(e[2]);
        m_pos[2]->setValue(e[4]);
    });
    root->addWidget(boxGroup);

    auto* gridGroup = new QGroupBox(QStringLiteral("Raster"));
    auto* f = new QGridLayout(gridGroup);
    m_adjacent = new QRadioButton(QStringLiteral("Angrenzend (ohne Überlappung)"));
    m_overlapOn = new QRadioButton(QStringLiteral("Mit Überlappung"));
    m_adjacent->setChecked(true);
    f->addWidget(m_adjacent, 0, 0, 1, 3);
    f->addWidget(m_overlapOn, 1, 0, 1, 3);
    m_ov[0] = makeSpin(0.0, 1e7, 3, QStringLiteral(" m"));
    m_ov[1] = makeSpin(0.0, 1e7, 3, QStringLiteral(" m"));
    m_percent = new QCheckBox(QStringLiteral("in Prozent der Größe"));
    f->addWidget(new QLabel(QStringLiteral("Überlappung X")), 2, 0);
    f->addWidget(m_ov[0], 2, 1);
    f->addWidget(new QLabel(QStringLiteral("Überlappung Y")), 3, 0);
    f->addWidget(m_ov[1], 3, 1);
    f->addWidget(m_percent, 2, 2, 2, 1);
    m_count[0] = new QSpinBox;
    m_count[1] = new QSpinBox;
    for (QSpinBox* s : m_count) {
        s->setRange(1, 200);
        s->setValue(1);
        s->setKeyboardTracking(false);
    }
    m_count[0]->setValue(3);
    m_count[1]->setValue(2);
    f->addWidget(new QLabel(QStringLiteral("Anzahl in X (Spalten)")), 4, 0);
    f->addWidget(m_count[0], 4, 1);
    f->addWidget(new QLabel(QStringLiteral("Anzahl in Y (Zeilen)")), 5, 0);
    f->addWidget(m_count[1], 5, 1);
    auto* autoBtn = new QPushButton(QStringLiteral("Automatisch bis zum Rand des Ausschnitts"));
    autoBtn->setToolTip(QStringLiteral("Setzt die Anzahl so, dass das Raster vom Quader aus nach rechts und oben den beim Start der Funktion angezeigten Ausschnitt (bei Gesamt die ganze Punktwolke) bis zum Rand abdeckt."));
    f->addWidget(autoBtn, 4, 2, 2, 1);
    m_name = new QLineEdit(QStringLiteral("Raster"));
    f->addWidget(new QLabel(QStringLiteral("Name der Gruppe")), 6, 0);
    f->addWidget(m_name, 6, 1, 1, 2);
    root->addWidget(gridGroup);

    m_info = new QLabel;
    root->addWidget(m_info);

    auto* buttons = new QDialogButtonBox;
    m_previewBtn = buttons->addButton(QStringLiteral("Vorschau"), QDialogButtonBox::ActionRole);
    m_previewBtn->setCheckable(true);
    m_previewBtn->setToolTip(QStringLiteral("Zeigt die ganze Punktwolke (ausgedünnt) und die zu erzeugenden Quader als Rahmen. "
                                            "Noch einmal drücken beendet die Vorschau."));
    connect(m_previewBtn, &QPushButton::toggled, this, [this](bool) { refreshPreview(); });
    auto* createBtn = buttons->addButton(QStringLiteral("Ausschnitte erzeugen"), QDialogButtonBox::AcceptRole);
    buttons->addButton(QStringLiteral("Schließen"), QDialogButtonBox::RejectRole);
    root->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    connect(createBtn, &QPushButton::clicked, this, &ClipGridDialog::create);
    connect(autoBtn, &QPushButton::clicked, this, &ClipGridDialog::autoCount);

    // Felder -> Quader
    for (int k = 0; k < 3; ++k) {
        connect(m_size[k], qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this] { pushToView(); });
        connect(m_pos[k], qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this] { pushToView(); });
    }
    connect(m_yaw, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this] { pushToView(); });
    // Quader im Viewer geaendert -> Felder
    connect(&m_ctx.views(), &core::ViewManager::clipChanged, this, [this] { pullFromView(); });
    auto preview = [this] { updatePreview(); };
    connect(m_adjacent, &QRadioButton::toggled, this, [this] {
        for (QDoubleSpinBox* s : m_ov)
            s->setEnabled(m_overlapOn->isChecked());
        m_percent->setEnabled(m_overlapOn->isChecked());
        updatePreview();
    });
    connect(m_percent, &QCheckBox::toggled, this, [this](bool on) {
        m_updating = true;
        for (QDoubleSpinBox* s : m_ov) {
            s->setSuffix(on ? QStringLiteral(" %") : QStringLiteral(" m"));
            s->setMaximum(on ? 99.9 : 1e7);
            if (on)
                s->setValue(qMin(s->value(), 99.9));
        }
        m_updating = false;
        updatePreview();
    });
    for (QDoubleSpinBox* s : m_ov)
        connect(s, qOverload<double>(&QDoubleSpinBox::valueChanged), this, preview);
    for (QSpinBox* s : m_count)
        connect(s, qOverload<int>(&QSpinBox::valueChanged), this, preview);
    for (QDoubleSpinBox* s : m_ov)
        s->setEnabled(false);
    m_percent->setEnabled(false);

    pullFromView();
}

std::array<double, 6> ClipGridDialog::boxFromFields() const
{
    std::array<double, 6> b{};
    for (int k = 0; k < 3; ++k) {
        b[2 * k] = m_pos[k]->value();
        b[2 * k + 1] = m_pos[k]->value() + m_size[k]->value();
    }
    return b;
}

void ClipGridDialog::pullFromView()
{
    if (m_updating)
        return;
    const auto& vm = m_ctx.views();
    if (!vm.clipActive() || vm.multi())
        return;
    m_updating = true;
    const auto& b = vm.clipBox();
    for (int k = 0; k < 3; ++k) {
        m_size[k]->setValue(b[2 * k + 1] - b[2 * k]);
        m_pos[k]->setValue(b[2 * k]);
    }
    m_yaw->setValue(vm.clipYaw() * 180.0 / kPi);
    m_updating = false;
    updatePreview();
}

void ClipGridDialog::pushToView()
{
    if (m_updating)
        return;
    auto& vm = m_ctx.views();
    const auto b = boxFromFields();
    if (!core::ViewManager::isValid(b))
        return;
    m_updating = true;                 // setClip loest clipChanged aus, die Felder bleiben unveraendert
    vm.setClip(b, m_yaw->value() * kPi / 180.0);
    m_updating = false;
    updatePreview();
}

double ClipGridDialog::overlap(int axis) const
{
    if (!m_overlapOn->isChecked())
        return 0.0;
    const double v = m_ov[axis]->value();
    return m_percent->isChecked() ? v / 100.0 * m_size[axis]->value() : v;
}

void ClipGridDialog::updatePreview()
{
    core::TileGridParams p;
    p.box = boxFromFields();
    p.yaw = m_yaw->value() * kPi / 180.0;
    p.overlapX = overlap(0);
    p.overlapY = overlap(1);
    p.countX = m_count[0]->value();
    p.countY = m_count[1]->value();
    const int n = p.countX * p.countY;
    if (!core::tileGridValid(p))
        m_info->setText(QStringLiteral("Die Überlappung muss kleiner als die Größe des Quaders sein."));
    else
        m_info->setText(QStringLiteral("%1 Ausschnitte (%2 × %3), Schrittweite %4 m × %5 m")
                            .arg(n).arg(p.countX).arg(p.countY)
                            .arg(m_size[0]->value() - p.overlapX, 0, 'f', 3).arg(m_size[1]->value() - p.overlapY, 0, 'f', 3));
    refreshPreview();
}

bool ClipGridDialog::currentParams(core::TileGridParams& p) const
{
    p.box = boxFromFields();
    p.yaw = m_yaw->value() * kPi / 180.0;
    p.overlapX = overlap(0);
    p.overlapY = overlap(1);
    p.countX = m_count[0]->value();
    p.countY = m_count[1]->value();
    return core::tileGridValid(p);
}

void ClipGridDialog::refreshPreview()
{
    if (!m_previewBtn || !m_showPreview || !m_hidePreview)
        return;
    core::TileGridParams p;
    if (m_previewBtn->isChecked() && currentParams(p) && static_cast<int>(p.countX) * p.countY <= kMaxTiles)
        m_showPreview(core::tileGridTiles(p));
    else
        m_hidePreview();
}

void ClipGridDialog::closeEvent(QCloseEvent* e)
{
    if (m_hidePreview)
        m_hidePreview();
    QDialog::closeEvent(e);
}

void ClipGridDialog::autoCount()
{
    if (!m_extent)
        return;
    core::TileGridParams p;
    p.box = boxFromFields();
    p.yaw = m_yaw->value() * kPi / 180.0;
    p.overlapX = overlap(0);
    p.overlapY = overlap(1);
    int nx = 1, ny = 1;
    core::tileGridCover(p, m_extent(), nx, ny);
    m_count[0]->setValue(qMin(nx, m_count[0]->maximum()));
    m_count[1]->setValue(qMin(ny, m_count[1]->maximum()));
}

void ClipGridDialog::create()
{
    core::TileGridParams p;
    p.box = boxFromFields();
    p.yaw = m_yaw->value() * kPi / 180.0;
    p.overlapX = overlap(0);
    p.overlapY = overlap(1);
    p.countX = m_count[0]->value();
    p.countY = m_count[1]->value();
    if (!core::tileGridValid(p) || !core::ViewManager::isValid(p.box)) {
        QMessageBox::warning(this, windowTitle(), QStringLiteral("Quader oder Überlappung sind ungültig."));
        return;
    }
    const auto tiles = core::tileGridTiles(p);
    const int n = static_cast<int>(tiles.size());
    if (n > kMaxTiles) {
        QMessageBox::warning(this, windowTitle(), QStringLiteral("Es würden %1 Ausschnitte entstehen (höchstens %2).").arg(n).arg(kMaxTiles));
        return;
    }
    if (n > 200 && QMessageBox::question(this, windowTitle(), QStringLiteral("%1 Ausschnitte erzeugen?").arg(n)) != QMessageBox::Yes)
        return;

    auto& vm = m_ctx.views();
    const bool block = m_ctx.undo().beginBlock(QStringLiteral("views"), QStringLiteral("Ausschnitte als Raster erzeugen"));
    const QString gid = vm.addGroup(m_name->text().trimmed().isEmpty() ? QStringLiteral("Raster") : m_name->text().trimmed());
    const QString prefix = m_name->text().trimmed().isEmpty() ? QStringLiteral("Raster") : m_name->text().trimmed();
    for (int j = 0; j < p.countY; ++j)
        for (int i = 0; i < p.countX; ++i) {
            const auto& t = tiles[static_cast<size_t>(j) * static_cast<size_t>(p.countX) + static_cast<size_t>(i)];
            vm.addView(QStringLiteral("%1 Z%2 S%3").arg(prefix).arg(j + 1).arg(i + 1), t.box, t.yaw, gid);
        }
    if (block)
        m_ctx.undo().endBlock();
    close();        // Vorschau wird in closeEvent beendet
}

}  // namespace pcviewer
