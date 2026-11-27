#pragma once
#include <pc_gui_export.h>
#include <pc/core/RegistrationManager.h>
#include <QDialog>
#include <QString>
#include <QStringList>
#include <vector>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QDoubleSpinBox;
class QListWidget;
class QWidget;

namespace pc::core { class ApplicationContext; }

namespace pc::gui {

// Faktor Bogenmass -> Anzeigeeinheit (0 = Gon, 1 = Grad) und Text eines Parameters mit Einheit.
PC_GUI_EXPORT double angleFactor(int unit);
PC_GUI_EXPORT QString formatParam(const core::TransformParam& p, double internalValue, int angleUnit);

// Auswahlfenster fuer die Transformation eines Scans oder einer Registriergruppe: Transformationsart waehlen,
// Parameter eintragen, Ergebnis (Standpunktkoordinaten) ansehen und anwenden.
class PC_GUI_EXPORT TransformDialog : public QDialog {
public:
    enum class Target { Scan, Group };
    TransformDialog(core::ApplicationContext& ctx, Target target, const QString& id, QWidget* parent = nullptr);

private:
    void buildParams(const std::vector<double>& internalValues);
    core::TransformSpec currentSpec() const;
    void onModelChanged();
    void reload();
    void updateTiltEnabled();
    void updatePreview();
    bool applyNow();
    QString commandLine(const core::TransformSpec& spec) const;

    core::ApplicationContext& m_ctx;
    Target m_target;
    QString m_id;
    QString m_modelId;                       // Art, zu der die Eingabefelder gerade gehoeren
    QComboBox* m_combo = nullptr;
    QCheckBox* m_keep = nullptr;             // nur fuer Scans: Horizontale beibehalten
    QLabel* m_description = nullptr;
    QLabel* m_warning = nullptr;
    QLabel* m_preview = nullptr;
    QWidget* m_paramBox = nullptr;
    QFormLayout* m_form = nullptr;
    std::vector<QDoubleSpinBox*> m_spins;
    int m_angleUnit = 0;
};

// Registriergruppen verwalten: anlegen aus der aktuellen Auswahl, Mitglieder, Transformation der Gruppe,
// Uebergabe an die Mitglieder.
class PC_GUI_EXPORT RegistrationGroupsDialog : public QDialog {
public:
    explicit RegistrationGroupsDialog(core::ApplicationContext& ctx, QWidget* parent = nullptr);

private:
    void refreshGroups(const QString& keepId = {});
    void refreshMembers();
    QString currentGroup() const;
    QStringList selectedScanIds() const;     // Scans der im Viewer oder Projektbrowser gewaehlten Standpunkte

    core::ApplicationContext& m_ctx;
    QListWidget* m_groups = nullptr;
    QListWidget* m_members = nullptr;
    QLabel* m_info = nullptr;
};

// Anzeigename eines Scans (Datensatz).
PC_GUI_EXPORT QString scanDisplayName(const core::ApplicationContext& ctx, const QString& scanId);
// Scans (Datensaetze) der aktuell gewaehlten Standpunkte.
PC_GUI_EXPORT QStringList selectedScans(const core::ApplicationContext& ctx);

}  // namespace pc::gui
