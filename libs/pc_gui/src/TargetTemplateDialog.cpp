#include <pc/gui/TargetTemplateDialog.h>
#include <pc/core/ApplicationContext.h>
#include <pc/core/TargetDetect.h>
#include <pc/core/Translation.h>
#include <QButtonGroup>
#include <QDialogButtonBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QSignalBlocker>
#include <QSizeF>
#include <algorithm>
#include <cmath>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <functional>

namespace pc::gui {

namespace {
QString tr_(const char* german) { return core::uiText(QString::fromUtf8(german)); }

struct PaperFormat { const char* name; double w, h; };          // Hochformat, mm
const PaperFormat kFormats[] = {
    {"A3 (297 × 420 mm)", 297, 420}, {"A4 (210 × 297 mm)", 210, 297}, {"A5 (148 × 210 mm)", 148, 210},
    {"A6 (105 × 148 mm)", 105, 148}, {"Letter (216 × 279 mm)", 215.9, 279.4}, {"Legal (216 × 356 mm)", 215.9, 355.6}};
}

// Bildflaeche zum Markieren. Zeichnet das Bild eingepasst und die Markierungen darueber; die Koordinaten sind Bildpixel.
class ImageMarker : public QWidget {
public:
    enum Mode { Center, Square, Number };

    explicit ImageMarker(QWidget* parent = nullptr) : QWidget(parent)
    {
        setMinimumSize(520, 360);
        setCursor(Qt::CrossCursor);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void setTemplate(core::TargetTemplate* t) { m_t = t; }
    void setImage(const QImage& img) { m_image = img; m_zoom = 1.0; m_pan = QPointF(); update(); }
    bool hasImage() const { return !m_image.isNull(); }
    QSize imageSize() const { return m_image.size(); }
    void setMode(Mode m) { m_mode = m; }
    std::function<void()> onChanged;

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.fillRect(rect(), QColor(40, 40, 44));
        if (m_image.isNull()) {
            p.setPen(QColor(200, 200, 205));
            p.drawText(rect(), Qt::AlignCenter, tr_("Noch kein Bild geladen"));
            return;
        }
        p.setRenderHint(QPainter::SmoothPixmapTransform, scale() < 2.0);
        p.drawImage(imageRect(), m_image);
        if (!m_t)
            return;
        p.setRenderHint(QPainter::Antialiasing);
        const double s = scale();
        auto toW = [&](double x, double y) { return QPointF(imageRect().left() + x * s, imageRect().top() + y * s); };
        // Mittelpunkt: rotes Fadenkreuz
        if (m_t->squarePx > 0 || m_centerSet) {
            const QPointF c = toW(m_t->centerX, m_t->centerY);
            p.setPen(QPen(QColor(230, 40, 40), 2));
            p.drawLine(c + QPointF(-12, 0), c + QPointF(12, 0));
            p.drawLine(c + QPointF(0, -12), c + QPointF(0, 12));
            p.drawEllipse(c, 6, 6);
        }
        // Feldkante: gruene Strecke
        if (m_hasLine) {
            p.setPen(QPen(QColor(40, 200, 80), 2));
            p.drawLine(toW(m_l1.x(), m_l1.y()), toW(m_l2.x(), m_l2.y()));
        }
        // Nummernfeld: blaues Rechteck
        if (m_t->hasNumberRect) {
            p.setPen(QPen(QColor(60, 140, 255), 2));
            p.setBrush(Qt::NoBrush);
            p.drawRect(QRectF(toW(m_t->numX, m_t->numY), toW(m_t->numX + m_t->numW, m_t->numY + m_t->numH)));
        }
    }

    void wheelEvent(QWheelEvent* e) override
    {
        if (m_image.isNull())
            return;
        const QPointF anchor = toImage(e->position());
        m_zoom = std::clamp(m_zoom * std::pow(1.25, e->angleDelta().y() / 120.0), 1.0, 60.0);
        const double s = scale();
        const double w = m_image.width() * s, h = m_image.height() * s;
        // Der Bildpunkt unter dem Mauszeiger bleibt dort
        m_pan = QPointF(e->position().x() - anchor.x() * s - (width() - w) / 2, e->position().y() - anchor.y() * s - (height() - h) / 2);
        clampPan();
        update();
    }

    void mouseDoubleClickEvent(QMouseEvent* e) override
    {
        if (e->button() == Qt::RightButton) {
            m_zoom = 1.0;
            m_pan = QPointF();
            update();
        }
    }

    void mousePressEvent(QMouseEvent* e) override
    {
        if (e->button() == Qt::RightButton || e->button() == Qt::MiddleButton) {
            m_panning = true;
            m_panLast = e->position();
            setCursor(Qt::ClosedHandCursor);
            return;
        }
        if (m_image.isNull() || !m_t || e->button() != Qt::LeftButton)
            return;
        m_press = toImage(e->position());
        m_dragging = true;
        if (m_mode == Center) {
            m_t->centerX = m_press.x();
            m_t->centerY = m_press.y();
            m_centerSet = true;
            done();
        }
    }

    void mouseMoveEvent(QMouseEvent* e) override
    {
        if (m_panning) {
            m_pan += e->position() - m_panLast;
            m_panLast = e->position();
            clampPan();
            update();
            return;
        }
        if (m_dragging && m_mode == Center) {          // Mittelpunkt mit gedrueckter Taste nachziehen
            const QPointF cur = toImage(e->position());
            m_t->centerX = cur.x();
            m_t->centerY = cur.y();
            done();
            return;
        }
        if (!m_dragging || m_mode == Center)
            return;
        const QPointF cur = toImage(e->position());
        if (m_mode == Square) {
            m_l1 = m_press; m_l2 = cur; m_hasLine = true;
        } else {
            m_t->hasNumberRect = true;
            m_t->numX = std::min(m_press.x(), cur.x());
            m_t->numY = std::min(m_press.y(), cur.y());
            m_t->numW = std::abs(cur.x() - m_press.x());
            m_t->numH = std::abs(cur.y() - m_press.y());
        }
        update();
    }

    void mouseReleaseEvent(QMouseEvent* e) override
    {
        if (m_panning && e->button() != Qt::LeftButton) {
            m_panning = false;
            setCursor(Qt::CrossCursor);
            return;
        }
        if (!m_dragging)
            return;
        m_dragging = false;
        if (m_mode == Square && m_hasLine) {
            const QPointF d = m_l2 - m_l1;
            m_t->squarePx = std::hypot(d.x(), d.y());
        }
        Q_UNUSED(e);
        done();
    }

private:
    double scale() const
    {
        return m_zoom * std::min(double(width()) / m_image.width(), double(height()) / m_image.height());
    }
    QRectF imageRect() const
    {
        const double s = scale();
        const double w = m_image.width() * s, h = m_image.height() * s;
        return QRectF((width() - w) / 2 + m_pan.x(), (height() - h) / 2 + m_pan.y(), w, h);
    }
    // Das Bild darf nicht ganz aus dem Fenster geschoben werden
    void clampPan()
    {
        const double s = scale();
        const double w = m_image.width() * s, h = m_image.height() * s;
        const double mx = std::max(0.0, (w + width()) / 2 - 40), my = std::max(0.0, (h + height()) / 2 - 40);
        m_pan.setX(std::clamp(m_pan.x(), -mx, mx));
        m_pan.setY(std::clamp(m_pan.y(), -my, my));
    }
    QPointF toImage(const QPointF& w) const
    {
        const QRectF r = imageRect();
        const double s = scale();
        return QPointF(std::clamp((w.x() - r.left()) / s, 0.0, double(m_image.width())),
                       std::clamp((w.y() - r.top()) / s, 0.0, double(m_image.height())));
    }
    void done()
    {
        update();
        if (onChanged)
            onChanged();
    }

public:
    // Beim Bearbeiten: vorhandene Strecke aus der Feldkante rekonstruieren (waagerecht ab dem Mittelpunkt)
    void showExistingSquare()
    {
        if (m_t && m_t->squarePx > 0) {
            m_l1 = QPointF(m_t->centerX, m_t->centerY);
            m_l2 = m_l1 + QPointF(m_t->squarePx, 0);
            m_hasLine = true;
            m_centerSet = true;
        }
    }
    void reset() { m_hasLine = false; m_centerSet = false; }
    bool centerSet() const { return m_centerSet; }

private:
    core::TargetTemplate* m_t = nullptr;
    QImage m_image;
    Mode m_mode = Center;
    QPointF m_press, m_l1, m_l2;
    bool m_dragging = false, m_hasLine = false, m_centerSet = false, m_panning = false;
    double m_zoom = 1.0;
    QPointF m_pan, m_panLast;
};

TargetTemplateDialog::TargetTemplateDialog(core::ApplicationContext& ctx, const QString& id, QWidget* parent)
    : QDialog(parent), m_ctx(ctx)
{
    setProperty("helpTopic", QStringLiteral("zielmarken-vorlagen"));      // F1
    if (const core::TargetTemplate* t = ctx.targets().find(id)) {
        m_t = *t;
        m_isNew = false;
    }
    setWindowTitle(m_isNew ? tr_("Zielvorlage einlesen") : tr_("Zielvorlage bearbeiten"));
    resize(760, 640);

    auto* lay = new QVBoxLayout(this);
    auto* top = new QHBoxLayout;
    auto* fileBtn = new QPushButton(tr_("Bilddatei wählen …"));
    m_name = new QLineEdit(m_t.name);
    m_name->setPlaceholderText(tr_("Name der Vorlage"));
    top->addWidget(fileBtn);
    auto* autoBtn = new QPushButton(tr_("Muster neu suchen"));
    autoBtn->setToolTip(tr_("Sucht das Schachbrettmuster im Vorlagenbild noch einmal automatisch (setzt Mittelpunkt und Feldkante neu)"));
    top->addWidget(autoBtn);
    top->addWidget(m_name, 1);
    lay->addLayout(top);

    auto* modes = new QHBoxLayout;
    auto* group = new QButtonGroup(this);
    const char* labels[] = {"1. Mittelpunkt setzen/korrigieren (dort berühren sich die schwarzen Felder)",
                            "2. Feldkante ziehen (nur wenn die automatische Erkennung falsch liegt)",
                            "3. Nummernfeld aufziehen (optional)"};
    for (int i = 0; i < 3; ++i) {
        auto* rb = new QRadioButton(tr_(labels[i]));
        rb->setChecked(i == 0);
        group->addButton(rb, i);
        modes->addWidget(rb);
    }
    lay->addLayout(modes);

    m_marker = new ImageMarker;
    m_marker->setTemplate(&m_t);
    lay->addWidget(m_marker, 1);
    lay->addWidget(new QLabel(tr_("Mausrad: zoomen · rechte oder mittlere Maustaste ziehen: verschieben · Doppelklick mit der rechten Taste: ganzes Bild")));
    m_marker->onChanged = [this] { updateInfo(); };
    connect(group, &QButtonGroup::idClicked, this, [this](int i) { m_marker->setMode(static_cast<ImageMarker::Mode>(i)); });

    // Blattgroesse: Format waehlen oder Breite und Hoehe von Hand eintragen. Das Bild zeigt das ganze Blatt.
    auto* sheetRow = new QHBoxLayout;
    sheetRow->addWidget(new QLabel(tr_("Papierformat:")));
    m_format = new QComboBox;
    m_format->addItem(tr_("Eigene Maße"), QSizeF(0, 0));
    for (const auto& f : kFormats)
        m_format->addItem(QString::fromUtf8(f.name), QSizeF(f.w, f.h));
    sheetRow->addWidget(m_format);
    sheetRow->addWidget(new QLabel(tr_("Breite:")));
    m_widthMm = new QDoubleSpinBox;
    sheetRow->addWidget(m_widthMm);
    sheetRow->addWidget(new QLabel(tr_("Höhe:")));
    m_heightMm = new QDoubleSpinBox;
    sheetRow->addWidget(m_heightMm);
    for (QDoubleSpinBox* sp : {m_widthMm, m_heightMm}) {
        sp->setRange(1.0, 5000.0);
        sp->setDecimals(1);
        sp->setSuffix(QStringLiteral(" mm"));
    }
    sheetRow->addStretch(1);
    lay->addLayout(sheetRow);
    // Vorhandene Vorlage: Blattgroesse aus Maßstab und Bildgroesse zurueckrechnen; neue Vorlage: A4 vorschlagen.
    bool resetOldScale = false;
    {
        double w = 210.0, h = 297.0;
        if (m_t.metersPerPixel() > 0 && !m_t.image.isEmpty()) {
            QImage img;
            img.loadFromData(m_t.image);
            w = img.width() * m_t.metersPerPixel() * 1000.0;
            h = img.height() * m_t.metersPerPixel() * 1000.0;
            // Unplausibler Maßstab aus einer alten Vorlage (Blatt kleiner als 50 mm oder groesser als 2 m):
            // A4 im passenden Format annehmen und das Muster neu suchen.
            if (std::min(w, h) < 50.0 || std::max(w, h) > 2000.0) {
                const bool landscape = img.width() > img.height();
                w = landscape ? 297.0 : 210.0;
                h = landscape ? 210.0 : 297.0;
                resetOldScale = true;
            }
        }
        setSheetSize(w, h);
    }
    connect(m_format, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i <= 0)
            return;
        const QSizeF f = m_format->itemData(i).toSizeF();
        const QSize im = m_marker->imageSize();
        const bool landscape = m_marker->hasImage() && im.width() > im.height();
        QSignalBlocker b1(m_widthMm), b2(m_heightMm);
        m_widthMm->setValue(landscape ? std::max(f.width(), f.height()) : std::min(f.width(), f.height()));
        m_heightMm->setValue(landscape ? std::min(f.width(), f.height()) : std::max(f.width(), f.height()));
        updateInfo();
    });
    auto customSize = [this] {
        setSheetSize(m_widthMm->value(), m_heightMm->value());
        updateInfo();
    };
    connect(m_widthMm, &QDoubleSpinBox::valueChanged, this, customSize);
    connect(m_heightMm, &QDoubleSpinBox::valueChanged, this, customSize);

    m_info = new QLabel;
    m_info->setWordWrap(true);
    lay->addWidget(m_info);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    lay->addWidget(buttons);
    connect(fileBtn, &QPushButton::clicked, this, [this] { loadFile(); });
    connect(autoBtn, &QPushButton::clicked, this, [this] {
        if (!m_marker->hasImage())
            return;
        QImage img;
        img.loadFromData(m_t.image);
        autoDetect(img);
        updateInfo();
    });

    if (!m_t.image.isEmpty()) {
        QImage img;
        img.loadFromData(m_t.image);
        m_marker->setImage(img);
        m_marker->showExistingSquare();
        if (resetOldScale) {
            m_t.squarePx = 0;
            autoDetect(img);
            m_autoNote = tr_("Die gespeicherte Größe war unplausibel: Blatt als A4 angenommen und Muster neu gesucht. "
                             "Bitte Papierformat prüfen und mit OK speichern.");
        }
    }
    updateInfo();
}

void TargetTemplateDialog::loadFile()
{
    const QString path = QFileDialog::getOpenFileName(
        this, tr_("Bilddatei der Zielvorlage"), {},
        tr_("Bilder (*.png *.jpg *.jpeg *.bmp *.tif *.tiff);;Alle Dateien (*)"));
    if (path.isEmpty())
        return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, windowTitle(), tr_("Die Datei lässt sich nicht öffnen."));
        return;
    }
    const QByteArray data = f.readAll();
    QImage img;
    if (!img.loadFromData(data)) {
        QMessageBox::warning(this, windowTitle(),
                             tr_("Das Bild lässt sich nicht lesen. Unterstützt: PNG, JPEG, BMP, TIFF. "
                                 "Eine PDF-Datei bitte vorher als Bild speichern."));
        return;
    }
    m_t.image = data;
    m_t.imageFormat = QFileInfo(path).suffix().toLower();
    m_t.centerX = img.width() / 2.0;                 // Markierungen gelten fuer das neue Bild nicht mehr
    m_t.centerY = img.height() / 2.0;
    m_t.squarePx = 0;
    m_t.hasNumberRect = false;
    m_marker->reset();
    m_marker->setImage(img);
    autoDetect(img);
    if (m_format->currentIndex() > 0)                // Hoch-/Querformat nach dem Bild richten
        m_format->currentIndexChanged(m_format->currentIndex());
    if (m_name->text().trimmed().isEmpty())
        m_name->setText(QFileInfo(path).completeBaseName());
    updateInfo();
}

// Setzt Breite und Hoehe und waehlt das passende Format in der Liste (oder "Eigene Maße").
void TargetTemplateDialog::setSheetSize(double wMm, double hMm)
{
    QSignalBlocker b1(m_widthMm), b2(m_heightMm), b3(m_format);
    m_widthMm->setValue(wMm);
    m_heightMm->setValue(hMm);
    int idx = 0;
    for (int i = 1; i < m_format->count(); ++i) {
        const QSizeF f = m_format->itemData(i).toSizeF();
        const double a = std::min(f.width(), f.height()), b = std::max(f.width(), f.height());
        if (std::abs(std::min(wMm, hMm) - a) < 1.0 && std::abs(std::max(wMm, hMm) - b) < 1.0)
            idx = i;
    }
    m_format->setCurrentIndex(idx);
}

// Das Bild zeigt das ganze Blatt: Maßstab = Blattgroesse / Bildgroesse (Mittel aus Breite und Hoehe); die wirkliche
// Feldkante folgt aus der Feldkante im Bild.
void TargetTemplateDialog::applySheetScale()
{
    m_aspectNote.clear();
    m_mmPerPx = 0;
    if (!m_marker->hasImage())
        return;
    const QSize im = m_marker->imageSize();
    const double sx = m_widthMm->value() / im.width(), sy = m_heightMm->value() / im.height();
    m_mmPerPx = 0.5 * (sx + sy);
    if (std::abs(sx / sy - 1.0) > 0.04)
        m_aspectNote = tr_("Achtung: Das Seitenverhältnis des Bildes passt nicht zu Breite und Höhe des Blatts (%1 : %2 mm je Pixel). "
                           "Bild auf das Blatt zuschneiden oder die Maße ändern.").arg(sx, 0, 'f', 3).arg(sy, 0, 'f', 3);
    m_t.squareM = m_t.squarePx > 0 ? m_t.squarePx * m_mmPerPx / 1000.0 : 0.0;
}

// Sucht im Vorlagenbild automatisch das Schachbrettmuster (Mittelpunkt und Feldkante).
void TargetTemplateDialog::autoDetect(const QImage& img)
{
    m_autoNote.clear();
    const QImage rgb = img.convertToFormat(QImage::Format_RGB888);
    std::vector<uint8_t> buf(static_cast<size_t>(rgb.width()) * static_cast<size_t>(rgb.height()) * 3);
    for (int y = 0; y < rgb.height(); ++y)
        std::copy_n(rgb.constScanLine(y), static_cast<size_t>(rgb.width()) * 3, buf.begin() + static_cast<std::ptrdiff_t>(y) * rgb.width() * 3);
    core::GrayImage g = core::grayFromRgb(buf.data(), rgb.width(), rgb.height());
    const int f = std::max(1, static_cast<int>(std::ceil(std::max(g.w, g.h) / 1200.0)));
    g = core::downscaleGray(g, f);
    core::CheckerOptions o;
    o.wrapX = false;
    // Das Schachbrett ist ein grosses Detail des Blattes: kleine Treffer (Schrift, Ziffern, Staub) ausschliessen
    o.minSquarePx = std::max(6.0, 0.04 * std::min(g.w, g.h));
    o.maxSquarePx = std::max(o.minSquarePx + 4.0, 0.3 * std::min(g.w, g.h));
    o.scaleSteps = 14;
    o.minScore = 0.35;
    o.minContrast = 0.15;
    const auto hits = core::detectCheckerboards(g, o);
    if (hits.empty()) {
        m_autoNote = tr_("Das Schachbrettmuster wurde nicht automatisch gefunden: bitte Mittelpunkt setzen und eine Feldkante ziehen.");
        return;
    }
    const core::CheckerHit& h = hits.front();
    m_t.centerX = h.x * f;
    m_t.centerY = h.y * f;
    m_t.squarePx = h.sizePx * f;
    m_marker->showExistingSquare();
    m_autoNote = tr_("Muster automatisch erkannt (Mittelpunkt und Feldkante); bei Bedarf Mittelpunkt korrigieren.");
    updateInfo();
}

void TargetTemplateDialog::updateInfo()
{
    applySheetScale();
    QStringList parts;
    parts << (m_marker->hasImage() ? QStringLiteral("✔ ") + tr_("Bild") : QStringLiteral("✘ ") + tr_("Bild"));
    parts << (m_t.squarePx > 0 ? QStringLiteral("✔ ") + tr_("Feldkante: %1 Pixel").arg(m_t.squarePx, 0, 'f', 1)
                               : QStringLiteral("✘ ") + tr_("Feldkante im Bild"));
    parts << (m_t.squareM > 0 ? QStringLiteral("✔ ") + tr_("Größe: %1 mm").arg(m_t.squareM * 1000.0, 0, 'f', 1)
                              : QStringLiteral("✘ ") + tr_("wirkliche Größe"));
    parts << (m_t.hasNumberRect ? QStringLiteral("✔ ") + tr_("Nummernfeld") : QStringLiteral("– ") + tr_("Nummernfeld (optional)"));
    QString text = parts.join(QStringLiteral("    "));
    if (m_t.metersPerPixel() > 0)
        text += QStringLiteral("\n") + tr_("Maßstab: %1 mm je Bildpixel").arg(m_t.metersPerPixel() * 1000.0, 0, 'f', 3);
    if (m_t.squareM > 0 && (m_t.squareM < 0.005 || m_t.squareM > 1.0))
        text += QStringLiteral("\n") + tr_("Achtung: Die Feldkante wirkt unplausibel (unter 5 mm oder über 1 m). Bitte Papierformat, Mittelpunkt und Feldkante prüfen.");
    if (!m_autoNote.isEmpty())
        text += QStringLiteral("\n") + m_autoNote;
    if (!m_aspectNote.isEmpty())
        text += QStringLiteral("\n") + m_aspectNote;
    m_info->setText(text);
}

void TargetTemplateDialog::accept()
{
    m_t.name = m_name->text().trimmed();
    applySheetScale();
    QString err = core::TargetManager::validate(m_t);
    if (err.isEmpty() && !m_marker->centerSet())
        err = QStringLiteral("Der Mittelpunkt des Musters ist noch nicht gesetzt (Schritt 1).");
    if (!err.isEmpty()) {
        QMessageBox::information(this, windowTitle(), core::uiText(err));
        return;
    }
    if (m_t.squareM < 0.005 || m_t.squareM > 1.0) {
        QMessageBox::warning(this, windowTitle(),
                             tr_("Die Feldkante (%1 mm) ist unplausibel. Bitte Papierformat, Mittelpunkt und \"Muster neu suchen\" prüfen.")
                                 .arg(m_t.squareM * 1000.0, 0, 'f', 1));
        return;
    }
    if (m_isNew)
        m_ctx.targets().add(m_t);
    else
        m_ctx.targets().update(m_t);
    QDialog::accept();
}

}  // namespace pc::gui
