aimtrainer_require_vulkan()

aimtrainer_add_shaders(aimtrainer_shaders
    OUTPUT_DIR "${CMAKE_BINARY_DIR}/shaders"
    SOURCES
        "${CMAKE_SOURCE_DIR}/shaders/pbr.vert"
        "${CMAKE_SOURCE_DIR}/shaders/pbr.frag"
)

add_library(aimtrainer_renderer STATIC
    gpu_types.hpp
    vk_raii.hpp
    vma_impl.cpp
    vulkan_renderer.cpp
)
add_library(aimtrainer::renderer ALIAS aimtrainer_renderer)

add_dependencies(aimtrainer_renderer aimtrainer_shaders)

target_include_directories(aimtrainer_renderer PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(aimtrainer_renderer
    PUBLIC
        aimtrainer::core
    PRIVATE
        aimtrainer::vulkan
)

aimtrainer_apply_strict_warnings(aimtrainer_renderer)

# Suppress third-party warnings strictly inside the single VMA implementation unit.
if(MSVC)
    set_source_files_properties(vma_impl.cpp PROPERTIES COMPILE_OPTIONS "/W0")
else()
    set_source_files_properties(vma_impl.cpp PROPERTIES COMPILE_OPTIONS "-w")
endif()
