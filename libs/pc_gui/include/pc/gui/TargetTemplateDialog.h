#pragma once
#include <pc_gui_export.h>
#include <pc/core/TargetManager.h>
#include <QDialog>
#include <QString>

class QComboBox;
class QImage;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;

namespace pc::core { class ApplicationContext; }

namespace pc::gui {

// Zielvorlage einlesen oder bearbeiten: Bilddatei laden, im Bild den Mittelpunkt des Musters, die Kantenlaenge eines
// Feldes und (optional) das Feld der Punktnummer markieren und die wirkliche Groesse eintragen.
// Bilder: alles, was Qt lesen kann (PNG, JPEG, BMP, TIFF ...). PDF muss vorher als Bild gespeichert werden.
class PC_GUI_EXPORT TargetTemplateDialog : public QDialog {
public:
    // id leer: neue Vorlage; sonst wird die Vorlage bearbeitet.
    TargetTemplateDialog(core::ApplicationContext& ctx, const QString& id, QWidget* parent = nullptr);

private:
    void loadFile();
    void updateInfo();
    void applySheetScale();     // Maßstab aus Blattgroesse und Bildgroesse
    void setSheetSize(double wMm, double hMm);
    void autoDetect(const QImage& img);     // Muster im Vorlagenbild suchen
    void accept() override;

    core::ApplicationContext& m_ctx;
    core::TargetTemplate m_t;
    bool m_isNew = true;
    QLineEdit* m_name = nullptr;
    QDoubleSpinBox* m_squareMm = nullptr;
    QComboBox* m_format = nullptr;
    QDoubleSpinBox* m_widthMm = nullptr;
    QDoubleSpinBox* m_heightMm = nullptr;
    double m_mmPerPx = 0;
    QString m_aspectNote, m_autoNote;
    QLabel* m_info = nullptr;
    class ImageMarker* m_marker = nullptr;
};

}  // namespace pc::gui
