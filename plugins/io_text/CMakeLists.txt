# Parser ohne Qt als statische Bibliothek, damit Plugin und Test denselben Code nutzen.
add_library(io_text_parsers STATIC
    src/TextImport.cpp
    src/AsciiParser.cpp
    src/PlyParser.cpp)
target_link_libraries(io_text_parsers PUBLIC pc::pc_core)
target_include_directories(io_text_parsers PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(io_text_parsers PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(io_text_parsers PRIVATE /W4 /permissive- /utf-8)
endif()

pc_add_plugin(plugin_io_text
    SOURCES src/TextImportModule.cpp
    PRIVATE io_text_parsers)

pc_add_test(test_io_text io_text_parsers SOURCES tests/test_parsers.cpp)
