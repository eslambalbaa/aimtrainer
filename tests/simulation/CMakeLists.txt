aimtrainer_require_doctest()

add_executable(aimtrainer_simulation_tests
    simulation_tests.cpp
)

target_link_libraries(aimtrainer_simulation_tests
    PRIVATE
        aimtrainer::simulation
        aimtrainer::doctest
)

aimtrainer_apply_strict_warnings(aimtrainer_simulation_tests)
add_test(NAME simulation_tests COMMAND aimtrainer_simulation_tests)
