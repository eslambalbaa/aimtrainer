add_library(aimtrainer_simulation STATIC
    hit_detection.hpp
    simulation_engine.cpp
)
add_library(aimtrainer::simulation ALIAS aimtrainer_simulation)

target_include_directories(aimtrainer_simulation PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(aimtrainer_simulation
    PUBLIC
        aimtrainer::core
)

aimtrainer_apply_strict_warnings(aimtrainer_simulation)
