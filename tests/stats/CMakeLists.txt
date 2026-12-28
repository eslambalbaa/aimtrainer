aimtrainer_require_doctest()

add_executable(aimtrainer_stats_tests
    stats_store_tests.cpp
)

target_link_libraries(aimtrainer_stats_tests
    PRIVATE
        aimtrainer::stats
        aimtrainer::doctest
)

target_compile_definitions(aimtrainer_stats_tests
    PRIVATE
        "AIM_STATS_TEST_TMP_ROOT=\"${CMAKE_CURRENT_BINARY_DIR}/stats-test-data\""
)

aimtrainer_apply_strict_warnings(aimtrainer_stats_tests)

add_test(NAME aimtrainer_stats_tests COMMAND aimtrainer_stats_tests)
