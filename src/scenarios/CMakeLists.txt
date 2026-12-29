aimtrainer_require_json()

add_library(aimtrainer_scenarios STATIC
    movement.cpp
    scenario_schema.hpp
    scenario_schema.cpp
    scenario_parser.hpp
    scenario_parser.cpp
    scenario_repository.cpp
)
add_library(aimtrainer::scenarios ALIAS aimtrainer_scenarios)
target_link_libraries(aimtrainer_scenarios
    PUBLIC aimtrainer::core
    PRIVATE aimtrainer::json
)
aimtrainer_apply_strict_warnings(aimtrainer_scenarios)
