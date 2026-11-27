#pragma once
#include <QObject>
#include <QString>
#include <QStringList>

namespace pc::core {

class ApplicationContext;
class CommandRegistry;
class ExtensionRegistry;

class IApplicationModule {
public:
    virtual ~IApplicationModule() = default;
    virtual QString     moduleId() const = 0;           // z. B. "pc.viewer"
    virtual QString     displayName() const = 0;
    virtual QStringList requiredModules() const { return {}; }
    virtual bool initialize(ApplicationContext& ctx) = 0;
    virtual void registerCommands(CommandRegistry& reg) = 0;
    virtual void registerExtensions(ExtensionRegistry& ext) = 0;
    virtual void shutdown() = 0;
};

}  // namespace pc::core

#define PC_MODULE_IID "de.pointforge.IApplicationModule/1"
Q_DECLARE_INTERFACE(pc::core::IApplicationModule, PC_MODULE_IID)
