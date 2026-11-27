# Dieses Plugin braucht libE57Format (vcpkg-Feature "io-e57"). Ohne die Bibliothek wird es uebersprungen.
find_package(E57Format CONFIG QUIET)
if(NOT E57Format_FOUND)
    message(STATUS "E57Format nicht gefunden: Plugin io_e57 wird uebersprungen "
                   "(vcpkg-Feature io-e57 aktivieren, siehe create_vs_solution.bat)")
    return()
endif()

add_library(io_e57_reader STATIC src/E57Import.cpp)
target_link_libraries(io_e57_reader PUBLIC pc::pc_core E57Format)
target_include_directories(io_e57_reader PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(io_e57_reader PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(io_e57_reader PRIVATE /W4 /permissive- /utf-8)
endif()

pc_add_plugin(plugin_io_e57
    SOURCES src/E57ImportModule.cpp
    PRIVATE io_e57_reader Qt6::Gui)

# Die Umrechnungen (Pose, Kugelkoordinaten, Farbe) werden ohne libE57Format getestet.
pc_add_test(test_io_e57 pc::pc_core SOURCES tests/test_e57convert.cpp)
target_include_directories(test_io_e57 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
pc_add_test(test_io_e57_compose pc::pc_core SOURCES tests/test_compose.cpp)
target_include_directories(test_io_e57_compose PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

# Das Plugin haengt von E57Format.dll und xerces-c*.dll ab. Fehlen sie neben der EXE, kann Windows das
# Plugin nicht laden und der E57-Import fehlt still im Importdialog. Deshalb neben die EXE kopieren.
if(WIN32)
    add_custom_command(TARGET plugin_io_e57 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/$<CONFIG>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_RUNTIME_DLLS:plugin_io_e57> "${CMAKE_BINARY_DIR}/bin/$<CONFIG>"
        COMMAND_EXPAND_LISTS
        VERBATIM)
endif()
