pc_add_library(pc_gui TYPE SHARED
    # Header mit Q_OBJECT stehen mit in der Quellliste, damit Qt-moc (AUTOMOC) sie findet.
    SOURCES src/CommandLine.cpp
            src/HelpWindow.cpp
            src/MainWindow.cpp
            src/OptionsDialog.cpp
            src/DockSideBars.cpp
            src/UiCustomizeDialog.cpp
            src/ProjectBrowser.cpp
            src/PropertiesPanel.cpp
            src/RegistrationDialogs.cpp
            src/RibbonBar.cpp
            src/TargetTemplateDialog.cpp
            resources/pc_gui.qrc
            include/pc/gui/CommandLine.h
            include/pc/gui/HelpWindow.h
            include/pc/gui/MainWindow.h
            include/pc/gui/OptionsDialog.h
            include/pc/gui/DockSideBars.h
            include/pc/gui/UiCustomizeDialog.h
            include/pc/gui/ProjectBrowser.h
            include/pc/gui/PropertiesPanel.h
            include/pc/gui/RegistrationDialogs.h
            include/pc/gui/RibbonBar.h
            include/pc/gui/TargetTemplateDialog.h
    PUBLIC  pc::pc_core Qt6::Widgets)
