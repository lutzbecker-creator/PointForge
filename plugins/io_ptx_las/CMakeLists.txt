# Leser ohne Qt als statische Bibliothek, damit Plugin und Test denselben Code nutzen.
add_library(io_ptx_las_reader STATIC src/PtxLasReader.cpp)
target_link_libraries(io_ptx_las_reader PUBLIC pc::pc_core)
target_include_directories(io_ptx_las_reader PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(io_ptx_las_reader PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(io_ptx_las_reader PRIVATE /W4 /permissive- /utf-8)
endif()

pc_add_plugin(plugin_io_ptx_las
    SOURCES src/PtxLasImportModule.cpp
    PRIVATE io_ptx_las_reader)

# Test ohne Qt (einfache Pruefungen, Rueckgabewert 0 = bestanden)
add_executable(test_io_ptx_las tests/test_ptxlas.cpp)
target_link_libraries(test_io_ptx_las PRIVATE io_ptx_las_reader)
add_test(NAME test_io_ptx_las COMMAND test_io_ptx_las)
