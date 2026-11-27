pc_add_plugin(plugin_viewer
    SOURCES src/ViewerModule.cpp src/TargetListWindow.cpp src/SectionWindow.cpp src/SectionCad.cpp src/VerticalSectionWindow.cpp src/SectionRender.cpp src/ClipGridDialog.cpp src/ClipOverviewWindow.cpp
    PRIVATE pc::pc_render pc::pc_gui Qt6::Widgets)
