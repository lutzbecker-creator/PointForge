include(GenerateExportHeader)

# Alle Targets merken, damit CheckDependencies sie pruefen kann.
function(_pc_register name)
    set_property(GLOBAL APPEND PROPERTY PC_ALL_TARGETS ${name})
endfunction()

function(pc_add_library name)
    cmake_parse_arguments(A "" "TYPE" "SOURCES;PUBLIC;PRIVATE" ${ARGN})
    add_library(${name} ${A_TYPE} ${A_SOURCES})
    add_library(pc::${name} ALIAS ${name})
    generate_export_header(${name}
        EXPORT_FILE_NAME ${CMAKE_CURRENT_BINARY_DIR}/exports/${name}_export.h)
    target_include_directories(${name} PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_BINARY_DIR}/exports)
    target_link_libraries(${name} PUBLIC ${A_PUBLIC} PRIVATE ${A_PRIVATE})
    target_compile_features(${name} PUBLIC cxx_std_20)
    if(A_TYPE STREQUAL "STATIC")
        string(TOUPPER ${name} _upper)
        target_compile_definitions(${name} PUBLIC ${_upper}_STATIC_DEFINE)
    endif()
    if(MSVC)
        target_compile_options(${name} PRIVATE /W4 /permissive- /utf-8 /wd4251)
    endif()
    _pc_register(${name})
endfunction()

function(pc_add_plugin name)
    cmake_parse_arguments(A "" "" "SOURCES;PRIVATE" ${ARGN})
    add_library(${name} MODULE ${A_SOURCES})
    target_link_libraries(${name} PRIVATE pc::pc_core ${A_PRIVATE})
    set_target_properties(${name} PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/$<CONFIG>/plugins
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/$<CONFIG>/plugins)
    if(MSVC)
        target_compile_options(${name} PRIVATE /W4 /permissive- /utf-8 /wd4251)
    endif()
    _pc_register(${name})
endfunction()

function(pc_add_test name target)
    cmake_parse_arguments(A "" "" "SOURCES" ${ARGN})
    add_executable(${name} ${A_SOURCES})
    target_link_libraries(${name} PRIVATE ${target} Qt6::Test)
    if(MSVC)
        target_compile_options(${name} PRIVATE /utf-8)
    endif()
    add_test(NAME ${name} COMMAND ${name})
endfunction()
