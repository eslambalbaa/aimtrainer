aimtrainer_require_sdl3()
aimtrainer_require_vulkan()

add_library(aimtrainer_platform STATIC
    input_mapping.cpp
    platform_sdl3.cpp
)

add_library(aimtrainer::platform ALIAS aimtrainer_platform)

target_include_directories(aimtrainer_platform
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(aimtrainer_platform
    PUBLIC
        aimtrainer::core
    PRIVATE
        aimtrainer::sdl3
        Vulkan::Headers
)

if(WIN32)
    target_link_libraries(aimtrainer_platform PRIVATE dwmapi user32)
endif()

aimtrainer_apply_strict_warnings(aimtrainer_platform)
