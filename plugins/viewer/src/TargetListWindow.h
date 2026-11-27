#pragma once
#include <QHash>
#include <QImage>
#include <QPointer>
#include <QStringList>
#include <QWidget>

namespace pc::core { class ApplicationContext; }
class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QTableWidget;
class QTableWidgetItem;

namespace pcviewer {

// Tabelle aller erkannten Zielpunkte: Scan, Punktnummer (editierbar), Ausschnitt in RGB und Intensitaet und weitere Angaben.
// Wird nach der Zielerkennung gezeigt und ist zugleich das Fenster zum Nachbearbeiten (Befehl "target.list").
// Klick auf den Scan waehlt den Standpunkt, Klick auf einen Ausschnitt oeffnet das 360°-Fenster am Ziel.
class TargetListWindow : public QWidget {
    Q_OBJECT
public:
    explicit TargetListWindow(pc::core::ApplicationContext& ctx, QWidget* parent = nullptr);
    // Nur diese Standpunkte zeigen (z. B. die eben erkannten); leer = Filter aus.
    void setRecentStations(const QStringList& stationIds, const QString& info);
    void refresh();

private:
    struct Thumb {
        QString key;                 // Signatur aus Scan, Ort und Ausschnittgroesse
        QImage rgb, intensity;       // null = nicht vorhanden
        bool done = false;
    };
    void onCellClicked(int row, int col);
    void onItemChanged(QTableWidgetItem* item);
    void deleteSelected();
    void updateSummary();
    void markDuplicates();

    pc::core::ApplicationContext& m_ctx;
    QTableWidget* m_table = nullptr;
    QLabel* m_info = nullptr;
    QLabel* m_summary = nullptr;
    QCheckBox* m_onlyOpen = nullptr;
    QCheckBox* m_onlySelected = nullptr;
    QCheckBox* m_onlyRecent = nullptr;
    QDoubleSpinBox* m_radius = nullptr;
    struct Suggest { QString number, fromId; double distance = 0, similarity = -1; };
    QHash<QString, Suggest> m_suggestions;   // Ziel-ID -> vorgeschlagene Nummer
    QStringList m_recent;
    QHash<QString, Thumb> m_thumbs;   // je Ziel-ID
    bool m_updating = false;
};

}  // namespace pcviewer
