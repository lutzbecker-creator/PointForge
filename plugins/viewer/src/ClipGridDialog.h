#pragma once
#include <pc/core/ClipBox.h>
#include <pc/core/TileGrid.h>
#include <QDialog>
#include <array>
#include <functional>
#include <vector>

namespace pc::core { class ApplicationContext; }
class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QRadioButton;
class QSpinBox;
class QPushButton;
class QCloseEvent;

namespace pcviewer {

namespace core = pc::core;

// Raster von Ausschnitten: zeigt Groesse und Position des Begrenzungsquaders (aenderbar; der Quader laesst sich auch im Viewer
// ziehen, die Werte werden uebernommen) und erzeugt daraus wie in einer Tabelle Ausschnitte gleicher Groesse, angrenzend oder mit
// einer Ueberlappung (core::tileGridTiles). Das Fenster bleibt offen, solange man den Quader im Viewer bearbeitet.
class ClipGridDialog : public QDialog {
    Q_OBJECT
public:
    // extent liefert die Gesamtausdehnung der Punktwolke in Weltkoordinaten (fuer "Automatisch bis zum Rand").
    // showPreview zeigt die Quader als Rahmen (und die ganze Punktwolke), hidePreview nimmt sie wieder weg.
    ClipGridDialog(core::ApplicationContext& ctx, std::function<std::array<double, 6>()> extent,
                   std::function<void(const std::vector<core::ClipRegion>&)> showPreview, std::function<void()> hidePreview,
                   QWidget* parent);

protected:
    void closeEvent(QCloseEvent* e) override;

private:
    void pullFromView();      // Quader -> Felder
    void pushToView();        // Felder -> Quader
    void updatePreview();
    void refreshPreview();    // Rahmen im Viewer nachfuehren, wenn die Vorschau an ist
    bool currentParams(core::TileGridParams& p) const;
    void autoCount();
    void create();
    std::array<double, 6> boxFromFields() const;
    double overlap(int axis) const;

    core::ApplicationContext& m_ctx;
    std::function<std::array<double, 6>()> m_extent;
    std::function<void(const std::vector<core::ClipRegion>&)> m_showPreview;
    std::function<void()> m_hidePreview;
    QPushButton* m_previewBtn = nullptr;
    bool m_updating = false;
    QDoubleSpinBox* m_size[3] = {};
    QDoubleSpinBox* m_pos[3] = {};
    QDoubleSpinBox* m_yaw = nullptr;
    QRadioButton* m_adjacent = nullptr;
    QRadioButton* m_overlapOn = nullptr;
    QDoubleSpinBox* m_ov[2] = {};
    QCheckBox* m_percent = nullptr;
    QSpinBox* m_count[2] = {};
    QLineEdit* m_name = nullptr;
    QLabel* m_info = nullptr;
};

}  // namespace pcviewer
