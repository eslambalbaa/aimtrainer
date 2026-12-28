aimtrainer_require_doctest()

add_executable(aimtrainer_audio_tests audio_tests.cpp)
target_link_libraries(aimtrainer_audio_tests
    PRIVATE aimtrainer::audio aimtrainer::doctest
)
target_include_directories(aimtrainer_audio_tests PRIVATE
    "${CMAKE_SOURCE_DIR}/src/audio"
)
target_compile_definitions(aimtrainer_audio_tests PRIVATE
    AIMTRAINER_BINARY_DIR="${CMAKE_BINARY_DIR}"
)
aimtrainer_apply_strict_warnings(aimtrainer_audio_tests)
add_test(NAME aimtrainer_audio_tests COMMAND aimtrainer_audio_tests)
set_tests_properties(aimtrainer_audio_tests PROPERTIES
    ENVIRONMENT "AIMTRAINER_AUDIO_HEADLESS=1"
)
