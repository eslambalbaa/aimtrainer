aimtrainer_require_imgui()

add_library(aimtrainer_ui STATIC
    ui_helpers.hpp
    ui_style.hpp
    ui_style.cpp
    ui_shell.hpp
    ui_shell.cpp
    ui_hud_views.hpp
    ui_hud_views.cpp
    ui_menu_views.hpp
    ui_menu_views.cpp
    ui_settings_view.hpp
    ui_settings_view.cpp
    vk_descriptor_pool_raii.hpp
    imgui_ui.cpp
)
add_library(aimtrainer::ui ALIAS aimtrainer_ui)

target_include_directories(aimtrainer_ui PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(aimtrainer_ui
    PUBLIC
        aimtrainer::core
    PRIVATE
        aimtrainer::imgui
)

aimtrainer_apply_strict_warnings(aimtrainer_ui)
