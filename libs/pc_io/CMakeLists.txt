find_package(unofficial-sqlite3 CONFIG REQUIRED)

pc_add_library(pc_io TYPE SHARED
    SOURCES src/ProjectStore.cpp
    PUBLIC  pc::pc_core
    PRIVATE unofficial::sqlite3::sqlite3)

pc_add_test(test_pc_io pc::pc_io SOURCES tests/test_projectstore.cpp)
