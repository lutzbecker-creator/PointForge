find_package(VTK CONFIG REQUIRED COMPONENTS
    CommonCore CommonDataModel CommonMath FiltersCore FiltersSources RenderingCore
    RenderingOpenGL2 InteractionStyle InteractionWidgets GUISupportQt)

pc_add_library(pc_render TYPE SHARED
    # Der Header steht mit in der Quellliste, damit Qt-moc (AUTOMOC) ihn findet (Q_OBJECT).
    SOURCES src/PointCloudView.cpp
            src/ViewCube.cpp
            src/PanoramaWindow.cpp
            include/pc/render/PointCloudView.h
            include/pc/render/ViewCube.h
            include/pc/render/PanoramaWindow.h
    PUBLIC  pc::pc_core Qt6::Widgets VTK::GUISupportQt
    PRIVATE VTK::CommonCore VTK::CommonDataModel VTK::CommonMath VTK::FiltersCore VTK::FiltersSources
            VTK::RenderingCore VTK::RenderingOpenGL2 VTK::InteractionStyle VTK::InteractionWidgets)

# Registriert die VTK-Render-Fabriken (OpenGL2) in dieser Bibliothek.
vtk_module_autoinit(TARGETS pc_render MODULES ${VTK_LIBRARIES})
