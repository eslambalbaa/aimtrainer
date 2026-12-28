aimtrainer_require_doctest()

add_executable(aimtrainer_assets_tests
    assets_tests.cpp
)

target_link_libraries(aimtrainer_assets_tests
    PRIVATE
        aimtrainer::assets
        aimtrainer::doctest
)

aimtrainer_apply_strict_warnings(aimtrainer_assets_tests)

add_test(NAME assets_tests COMMAND aimtrainer_assets_tests)
