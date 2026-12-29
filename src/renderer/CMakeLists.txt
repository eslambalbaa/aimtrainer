aimtrainer_require_vulkan()

# Delegate shader compilation to the standalone vkforge library (single source of truth).
add_custom_target(aimtrainer_shaders DEPENDS vkforge_shaders)

add_library(aimtrainer_renderer STATIC
    gpu_types.hpp
    vulkan_renderer.cpp
)
add_library(aimtrainer::renderer ALIAS aimtrainer_renderer)

add_dependencies(aimtrainer_renderer aimtrainer_shaders)

target_include_directories(aimtrainer_renderer PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(aimtrainer_renderer
    PUBLIC
        aimtrainer::core
        vkforge::vkforge
    PRIVATE
        aimtrainer::vulkan
)

aimtrainer_apply_strict_warnings(aimtrainer_renderer)
