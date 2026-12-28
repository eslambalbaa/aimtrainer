aimtrainer_require_doctest()

add_executable(aimtrainer_ui_tests
    ui_tests.cpp
)

target_include_directories(aimtrainer_ui_tests PRIVATE "${CMAKE_SOURCE_DIR}/src/ui")
target_link_libraries(aimtrainer_ui_tests
    PRIVATE
        aimtrainer::core
        aimtrainer::doctest
)

aimtrainer_apply_strict_warnings(aimtrainer_ui_tests)
add_test(NAME ui_tests COMMAND aimtrainer_ui_tests)
