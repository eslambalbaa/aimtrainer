aimtrainer_require_doctest()

add_executable(aimtrainer_integration_tests
    integration_tests.cpp
)

target_compile_definitions(aimtrainer_integration_tests PRIVATE
    AIMTRAINER_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    AIMTRAINER_BINARY_DIR="${CMAKE_BINARY_DIR}"
)

target_link_libraries(aimtrainer_integration_tests
    PRIVATE
        aimtrainer::core
        aimtrainer::app_config
        aimtrainer::assets
        aimtrainer::scenarios
        aimtrainer::simulation
        aimtrainer::audio
        aimtrainer::stats
        aimtrainer::doctest
)

aimtrainer_apply_strict_warnings(aimtrainer_integration_tests)
add_test(NAME integration_tests COMMAND aimtrainer_integration_tests)
set_tests_properties(integration_tests PROPERTIES
    ENVIRONMENT "AIMTRAINER_AUDIO_HEADLESS=1"
)
