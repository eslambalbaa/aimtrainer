aimtrainer_require_json()

add_library(aimtrainer_app_config STATIC
    config_io.hpp
    config_io.cpp
    frame_pacer.hpp
    frame_pacer.cpp
)
add_library(aimtrainer::app_config ALIAS aimtrainer_app_config)
target_include_directories(aimtrainer_app_config PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(aimtrainer_app_config
    PUBLIC
        aimtrainer::core
    PRIVATE
        aimtrainer::json
)
if(WIN32)
    target_link_libraries(aimtrainer_app_config PRIVATE winmm)
endif()
aimtrainer_apply_strict_warnings(aimtrainer_app_config)

add_executable(aimtrainer
    resource_locator.hpp
    scene_asset_cache.hpp
    scene_asset_cache.cpp
    scene_builder.hpp
    scene_builder.cpp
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
)

aimtrainer_apply_strict_warnings(aimtrainer)

# Build as a native Windows GUI subsystem binary so launching aimtrainer.exe from Explorer
# never opens a PowerShell or console window.
if(WIN32)
    set(AIMTRAINER_ICON_PATH "${CMAKE_SOURCE_DIR}/assets/icons/aimtrainer.ico")
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/aimtrainer.rc.in"
        "${CMAKE_CURRENT_BINARY_DIR}/aimtrainer.rc"
        @ONLY
    )
    target_sources(aimtrainer PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/aimtrainer.rc")
    set_target_properties(aimtrainer PROPERTIES WIN32_EXECUTABLE TRUE)
    target_link_libraries(aimtrainer PRIVATE shell32 user32)
endif()

# Link C/C++/winpthread runtimes statically on MinGW so standalone installed bundles run
# directly from Windows Explorer without requiring MSYS2 DLLs on PATH.
if(MINGW)
    target_link_options(aimtrainer PRIVATE -static)
endif()

# Mirror compiled SPIR-V shaders alongside the executable so launching from any
# working directory resolves shaders without relying on external paths.
add_custom_command(TARGET aimtrainer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:aimtrainer>/shaders"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_BINARY_DIR}/shaders"
        "$<TARGET_FILE_DIR:aimtrainer>/shaders"
    COMMENT "Staging compiled SPIR-V shaders next to aimtrainer executable"
)

install(TARGETS aimtrainer
    RUNTIME DESTINATION .
)
install(DIRECTORY "${CMAKE_BINARY_DIR}/shaders/"
    DESTINATION shaders
    FILES_MATCHING PATTERN "*.spv"
)
install(DIRECTORY "${CMAKE_SOURCE_DIR}/assets/"
    DESTINATION assets
)
install(DIRECTORY "${CMAKE_SOURCE_DIR}/scenarios/"
    DESTINATION scenarios
)
install(DIRECTORY "${CMAKE_SOURCE_DIR}/playlists/"
    DESTINATION playlists
)
