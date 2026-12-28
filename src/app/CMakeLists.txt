aimtrainer_require_json()

add_library(aimtrainer_app_config STATIC
    config_io.hpp
    config_io.cpp
)
add_library(aimtrainer::app_config ALIAS aimtrainer_app_config)
target_include_directories(aimtrainer_app_config PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(aimtrainer_app_config
    PUBLIC
        aimtrainer::core
    PRIVATE
        aimtrainer::json
)
aimtrainer_apply_strict_warnings(aimtrainer_app_config)

add_executable(aimtrainer
    resource_locator.hpp
    application.hpp
    application.cpp
    main.cpp
)

add_dependencies(aimtrainer aimtrainer_shaders)

target_compile_definitions(aimtrainer PRIVATE
    AIMTRAINER_DEFAULT_PROJECT_ROOT="${CMAKE_SOURCE_DIR}"
    AIMTRAINER_DEFAULT_SHADER_DIR="${CMAKE_BINARY_DIR}/shaders"
)

target_link_libraries(aimtrainer
    PRIVATE
        aimtrainer::core
        aimtrainer::app_config
        aimtrainer::platform
        aimtrainer::assets
        aimtrainer::renderer
        aimtrainer::scenarios
        aimtrainer::simulation
        aimtrainer::audio
        aimtrainer::stats
        aimtrainer::ui
        aimtrainer::json
)

aimtrainer_apply_strict_warnings(aimtrainer)

# Mirror compiled SPIR-V shaders alongside the executable so launching from any
# working directory resolves shaders without relying on external paths.
add_custom_command(TARGET aimtrainer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:aimtrainer>/shaders"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_BINARY_DIR}/shaders"
        "$<TARGET_FILE_DIR:aimtrainer>/shaders"
    COMMENT "Staging compiled SPIR-V shaders next to aimtrainer executable"
)
