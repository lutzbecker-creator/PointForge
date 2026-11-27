add_executable(pointcloud_app src/main.cpp)
target_link_libraries(pointcloud_app PRIVATE
    pc::pc_core pc::pc_io pc::pc_gui pc::pc_render Qt6::Widgets)
set_target_properties(pointcloud_app PROPERTIES OUTPUT_NAME PointForge)   # PointForge.exe
if(MSVC)
    target_compile_options(pointcloud_app PRIVATE /W4 /permissive- /utf-8)
endif()

# Qt findet sonst sein Windows-Plugin nicht ("no Qt platform plugin could be initialized").
# Die Plugins muessen im Ordner platforms/ bzw. styles/ neben der EXE liegen.
# $<TARGET_FILE:...> liefert je nach Konfiguration qwindowsd.dll (Debug) oder qwindows.dll.
if(WIN32)
    if(TARGET Qt6::QWindowsIntegrationPlugin)
        add_custom_command(TARGET pointcloud_app POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:pointcloud_app>/platforms"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "$<TARGET_FILE:Qt6::QWindowsIntegrationPlugin>"
                    "$<TARGET_FILE_DIR:pointcloud_app>/platforms/"
            VERBATIM)
    else()
        message(WARNING "Qt6::QWindowsIntegrationPlugin nicht gefunden: "
                        "qwindows.dll muss von Hand nach bin/<Konfiguration>/platforms kopiert werden.")
    endif()
    if(TARGET Qt6::QModernWindowsStylePlugin)
        add_custom_command(TARGET pointcloud_app POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:pointcloud_app>/styles"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "$<TARGET_FILE:Qt6::QModernWindowsStylePlugin>"
                    "$<TARGET_FILE_DIR:pointcloud_app>/styles/"
            VERBATIM)
    endif()
    # JPEG-Bilder (360-Grad-Bilder aus E57-Dateien lesen und schreiben) brauchen das Qt-Plugin qjpeg im Ordner imageformats/.
    if(TARGET Qt6::QJpegPlugin)
        add_custom_command(TARGET pointcloud_app POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:pointcloud_app>/imageformats"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "$<TARGET_FILE:Qt6::QJpegPlugin>"
                    "$<TARGET_FILE_DIR:pointcloud_app>/imageformats/"
            VERBATIM)
    else()
        message(WARNING "Qt6::QJpegPlugin nicht gefunden: qjpeg.dll muss von Hand nach bin/<Konfiguration>/imageformats "
                        "kopiert werden (sonst fehlen die 360-Grad-Bilder).")
    endif()
endif()

# Plugins mitbauen, aber nicht linken: sie werden zur Laufzeit geladen.
foreach(p IN LISTS PC_PLUGINS)
    if(TARGET plugin_${p})
        add_dependencies(pointcloud_app plugin_${p})
    endif()
endforeach()

# Uebersetzungsdateien (translations/pointforge_<code>.ts) neben die EXE legen; PointForge liest sie beim Start.
file(GLOB PF_TRANSLATIONS "${CMAKE_SOURCE_DIR}/translations/pointforge_*.ts")
if(PF_TRANSLATIONS)
    add_custom_command(TARGET pointcloud_app POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:pointcloud_app>/translations"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${PF_TRANSLATIONS} "$<TARGET_FILE_DIR:pointcloud_app>/translations/"
        VERBATIM)
endif()

# Hilfetexte (help/<code>/*.md, toc.txt) neben die EXE legen; das Hilfefenster liest sie zur Laufzeit.
if(EXISTS "${CMAKE_SOURCE_DIR}/help")
    add_custom_command(TARGET pointcloud_app POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/help" "$<TARGET_FILE_DIR:pointcloud_app>/help"
        VERBATIM)
endif()
