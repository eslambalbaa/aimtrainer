aimtrainer_require_tinygltf()
aimtrainer_require_json()

# Isolate tinygltf/stb implementation macros so third-party warnings never trip strict flags.
add_library(aimtrainer_tinygltf_impl OBJECT
    tinygltf_impl.cpp
)
target_link_libraries(aimtrainer_tinygltf_impl
    PRIVATE
        aimtrainer::tinygltf
        aimtrainer::json
)
if(MSVC)
    target_compile_options(aimtrainer_tinygltf_impl PRIVATE /W0)
else()
    target_compile_options(aimtrainer_tinygltf_impl PRIVATE -w)
endif()

add_library(aimtrainer_assets STATIC
    asset_loader.cpp
    gltf_loader.cpp
    primitives.cpp
    $<TARGET_OBJECTS:aimtrainer_tinygltf_impl>
)

add_library(aimtrainer::assets ALIAS aimtrainer_assets)

target_include_directories(aimtrainer_assets
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(aimtrainer_assets
    PUBLIC
        aimtrainer::core
    PRIVATE
        aimtrainer::tinygltf
        aimtrainer::json
)

aimtrainer_apply_strict_warnings(aimtrainer_assets)
