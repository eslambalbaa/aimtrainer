aimtrainer_require_doctest()

add_executable(aimtrainer_scenarios_tests scenario_tests.cpp)
target_link_libraries(aimtrainer_scenarios_tests
    PRIVATE aimtrainer::scenarios aimtrainer::doctest
)
target_compile_definitions(aimtrainer_scenarios_tests PRIVATE
    AIMTRAINER_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    AIMTRAINER_BINARY_DIR="${CMAKE_BINARY_DIR}"
)
aimtrainer_apply_strict_warnings(aimtrainer_scenarios_tests)
add_test(NAME aimtrainer_scenarios_tests COMMAND aimtrainer_scenarios_tests)
