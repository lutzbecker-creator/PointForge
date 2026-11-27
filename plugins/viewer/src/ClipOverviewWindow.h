#pragma once
#include <pc/core/PointCloudChunk.h>
#include <pc/base/Types.h>
#include <QPoint>
#include <QPointF>
#include <QString>
#include <QWidget>
#include <array>
#include <set>
#include <vector>

namespace pc::core { class ApplicationContext; }
namespace pc::render { class PointCloudView; }
class QComboBox;
class QLabel;
class QPushButton;
class QRadioButton;
class QShowEvent;
class QHideEvent;

namespace pcviewer {

// Separates 3D-Fenster zur Auswahl von Ausschnitten: eine ausgeduennte Vorschau der ganzen Punktwolke und die Quader aller
// gespeicherten Ausschnitte (ohne "Gesamt"). Ausschnitte lassen sich anklicken (Umschalt = mehrere, Klick ins Leere hebt die
// Auswahl auf) oder ueber Punkte waehlen (Fenster aufziehen: alle Ausschnitte, in denen gewaehlte Punkte liegen). "Auswahl anzeigen"
// schaltet die gewaehlten Ausschnitte im Hauptfenster ein, "Gesamt" zeigt wieder die ganze Punktwolke.
class ClipOverviewWindow : public QWidget {
    Q_OBJECT
public:
    // ref: Bezugspunkt der Szene (Welt = Szene + ref), die Vorschau und die Quader liegen in Szenenkoordinaten.
    ClipOverviewWindow(pc::core::ApplicationContext& ctx, const std::array<double, 3>& ref, QWidget* parent);

    pc::render::PointCloudView* view() const { return m_view; }
    // Kamera auf die Szene richten (Aufsicht); danach kann die Vorschau berechnet werden.
    void fitScene(const std::array<double, 6>& sceneBounds);
    // Vorschau uebernehmen (Szenenkoordinaten). mode = pc::render::ColorMode als Zahl.
    void setPreview(pc::core::PointCloudChunk chunk, std::vector<pc::base::Rgb8> stationColors, int mode);
    void setMessage(const QString& text);
    // Neuer Bezugspunkt der Szene (Daten haben sich geaendert): Quader neu umrechnen.
    void setRef(const std::array<double, 3>& ref);

signals:
    void visibilityChanged();      // Fenster (oder sein Dock) wurde gezeigt oder versteckt

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    struct Item {
        QString id;
        std::array<double, 6> box{};     // Szenenkoordinaten
        double yaw = 0.0;
    };
    void reloadItems();                  // aus ViewManager::views()
    void redrawBoxes();                  // Rahmen mit Farben (gewaehlt / im Hauptfenster angezeigt / sonst)
    void updateLabel();
    void updateProjButton();             // Symbol/Hinweis des Schalters Zentral-/Parallelperspektive
    void setMode(int mode);              // 0 Box, 1 Punktwolke
    void onClick(const QPointF& pos, bool shift);
    void onPointWindow(const std::vector<std::array<double, 4>>& planes, int op);
    void applySelection(const std::set<QString>& hit, int op);
    void showSelection();                // gewaehlte Ausschnitte im Hauptfenster anzeigen
    std::vector<int> itemsAt(const QPointF& pos) const;   // Treffer, kleinste Flaeche zuerst

    pc::core::ApplicationContext& m_ctx;
    std::array<double, 3> m_ref;
    pc::render::PointCloudView* m_view = nullptr;
    QRadioButton* m_modeBox = nullptr;
    QRadioButton* m_modePoints = nullptr;
    QComboBox* m_ruleBox = nullptr;       // Punktauswahl: kleinste Box (Vorgabe) / alle Boxen
    QPushButton* m_projBtn = nullptr;
    QPushButton* m_showBtn = nullptr;
    QPushButton* m_allBtn = nullptr;
    QLabel* m_label = nullptr;
    std::vector<Item> m_items;
    std::set<QString> m_selected;
    int m_mode = 0;
    QString m_message;
    QPoint m_press;
    bool m_pressValid = false;
    QPointF m_lastClick{-100, -100};
    int m_cycle = 0;
};

}  // namespace pcviewer
