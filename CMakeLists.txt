cmake_minimum_required(VERSION 3.28)
project(PointForge VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# $<CONFIG> sorgt dafuer, dass Ninja (Ordner oeffnen) und die Visual-Studio-Mappe
# dieselbe Struktur erzeugen: bin/Debug/PointForge.exe und bin/Debug/plugins/
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/$<CONFIG>)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/$<CONFIG>)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib/$<CONFIG>)

# Qt Network wird erst vom KI-Plugin benoetigt und dann ergaenzt.
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets OpenGLWidgets Test)

include(cmake/PcTargets.cmake)
enable_testing()

add_subdirectory(libs/pc_base)
add_subdirectory(libs/pc_core)
add_subdirectory(libs/pc_io)
add_subdirectory(libs/pc_render)
add_subdirectory(libs/pc_gui)

set(PC_PLUGINS viewer project import io_text io_e57 io_ptx_las io_las io_pcl registration python feature
               analysis classification ai)
foreach(p IN LISTS PC_PLUGINS)
    option(PC_BUILD_PLUGIN_${p} "Plugin ${p} bauen" ON)
    if(PC_BUILD_PLUGIN_${p} AND EXISTS ${CMAKE_SOURCE_DIR}/plugins/${p})
        add_subdirectory(plugins/${p})
    endif()
endforeach()

add_subdirectory(app)

# Visual Studio: PointForge ist das Startprojekt der Mappe (F5).
set_property(DIRECTORY ${CMAKE_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT pointcloud_app)

include(cmake/CheckDependencies.cmake)
pc_check_dependencies()
