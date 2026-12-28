aimtrainer_require_doctest()

add_executable(aimtrainer_core_tests
    core_tests.cpp
)

target_link_libraries(aimtrainer_core_tests
    PRIVATE
        aimtrainer::core
        aimtrainer::doctest
)

aimtrainer_apply_strict_warnings(aimtrainer_core_tests)

add_test(NAME aimtrainer_core_tests COMMAND aimtrainer_core_tests)
