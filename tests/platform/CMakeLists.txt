aimtrainer_require_doctest()
aimtrainer_require_sdl3()

add_executable(aimtrainer_platform_tests
    platform_tests.cpp
)

target_include_directories(aimtrainer_platform_tests
    PRIVATE
        "${CMAKE_SOURCE_DIR}/src/platform"
)

target_link_libraries(aimtrainer_platform_tests
    PRIVATE
        aimtrainer::platform
        aimtrainer::sdl3
        aimtrainer::doctest
)

aimtrainer_apply_strict_warnings(aimtrainer_platform_tests)

add_test(NAME platform_tests COMMAND aimtrainer_platform_tests)
