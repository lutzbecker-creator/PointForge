#pragma once
#include <pc_gui_export.h>
#include <QDialog>

namespace pc::core { class SettingsRegistry; class ApplicationContext; }

namespace pc::gui {

// Optionen-Fenster: links der Baum der Kategorien, rechts die Einstellungen der gewaehlten Kategorie.
// Die Seiten entstehen aus den SettingDescriptor-Eintraegen der SettingsRegistry (Module melden sie selbst an).
class PC_GUI_EXPORT OptionsDialog : public QDialog {
public:
    explicit OptionsDialog(core::SettingsRegistry& settings, QWidget* parent = nullptr, core::ApplicationContext* ctx = nullptr);
    ~OptionsDialog() override;

private:
    struct Impl;
    Impl* d;
};

}  // namespace pc::gui
