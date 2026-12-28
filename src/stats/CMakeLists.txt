aimtrainer_require_json()

add_library(aimtrainer_stats STATIC
    stats_store.cpp
)

add_library(aimtrainer::stats ALIAS aimtrainer_stats)

target_link_libraries(aimtrainer_stats
    PUBLIC
        aimtrainer::core
    PRIVATE
        aimtrainer::json
)

aimtrainer_apply_strict_warnings(aimtrainer_stats)
