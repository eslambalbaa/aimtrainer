aimtrainer_require_doctest()

add_executable(aimtrainer_math_tests
    math_tests.cpp
)

target_link_libraries(aimtrainer_math_tests
    PRIVATE
        aimtrainer::core
        aimtrainer::doctest
)

aimtrainer_apply_strict_warnings(aimtrainer_math_tests)

add_test(NAME aimtrainer_math_tests COMMAND aimtrainer_math_tests)

add_executable(aimtrainer_math_scalar_tests
    math_tests.cpp
)

target_link_libraries(aimtrainer_math_scalar_tests
    PRIVATE
        aimtrainer::core
        aimtrainer::doctest
)

target_compile_definitions(aimtrainer_math_scalar_tests
    PRIVATE
        AIM_MATH_FORCE_SCALAR=1
)

aimtrainer_apply_strict_warnings(aimtrainer_math_scalar_tests)

add_test(NAME aimtrainer_math_scalar_tests COMMAND aimtrainer_math_scalar_tests)
