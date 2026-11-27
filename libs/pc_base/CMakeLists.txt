find_package(Eigen3 CONFIG REQUIRED)

pc_add_library(pc_base TYPE STATIC
    SOURCES src/Logging.cpp
    PUBLIC  Eigen3::Eigen)
set_target_properties(pc_base PROPERTIES POSITION_INDEPENDENT_CODE ON)

pc_add_test(test_pc_base pc::pc_base SOURCES tests/test_types.cpp)
