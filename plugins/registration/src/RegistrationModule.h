#pragma once
#include <pc/core/IApplicationModule.h>
#include <QString>

// Reiter "Registrieren": Transformation je Scan, Registriergruppen und deren Uebergabe an die Mitglieder.
// Die Berechnung der Transformation (Best-Fit mit Targets, ICP) folgt spaeter und wird als weitere
// Transformationsart bzw. Methode ergaenzt (core::RegistrationManager::registerModel).
class RegistrationModule : public QObject, public pc::core::IApplicationModule {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PC_MODULE_IID FILE "../registration.json")
    Q_INTERFACES(pc::core::IApplicationModule)
public:
    QString moduleId() const override    { return QStringLiteral("pc.registration"); }
    QString displayName() const override { return QStringLiteral("Registrierung"); }
    bool initialize(pc::core::ApplicationContext& ctx) override;
    void registerCommands(pc::core::CommandRegistry& reg) override;
    void registerExtensions(pc::core::ExtensionRegistry&) override {}
    void shutdown() override {}
};
