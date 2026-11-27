# Prueft die Abhaengigkeitsregeln aus Dokument 2, Kapitel 4.
# Aufruf am Ende der obersten CMakeLists.txt, nachdem alle Targets definiert sind.

function(pc_check_dependencies)
    get_property(_targets GLOBAL PROPERTY PC_ALL_TARGETS)
    set(_errors "")
    foreach(t IN LISTS _targets)
        get_target_property(_libs ${t} LINK_LIBRARIES)
        if(NOT _libs)
            continue()
        endif()
        foreach(l IN LISTS _libs)
            # Regel: kein Plugin haengt von einem anderen Plugin ab
            if(t MATCHES "^plugin_" AND l MATCHES "plugin_")
                list(APPEND _errors "${t} -> ${l} (Plugin auf Plugin)")
            endif()
            # Regel: nur der Viewer nutzt pc_render und pc_gui
            if(t MATCHES "^plugin_" AND NOT t STREQUAL "plugin_viewer"
               AND l MATCHES "pc_(render|gui)")
                list(APPEND _errors "${t} -> ${l} (nur plugin_viewer erlaubt)")
            endif()
            # Regel: pc_core kennt weder Plugins noch UI noch Rendering
            if(t STREQUAL "pc_core" AND l MATCHES "pc_(render|gui|io)|plugin_|VTK::")
                list(APPEND _errors "${t} -> ${l} (Core darf nicht nach oben)")
            endif()
            # Regel: pc_base ist frei von Qt, VTK und PCL
            if(t STREQUAL "pc_base" AND l MATCHES "Qt6::|VTK::|pcl")
                list(APPEND _errors "${t} -> ${l} (pc_base muss Qt-frei bleiben)")
            endif()
        endforeach()
    endforeach()
    if(_errors)
        string(REPLACE ";" "\n  " _msg "${_errors}")
        message(FATAL_ERROR "Verbotene Abhaengigkeiten:\n  ${_msg}")
    endif()
    message(STATUS "Abhaengigkeitspruefung bestanden")
endfunction()
