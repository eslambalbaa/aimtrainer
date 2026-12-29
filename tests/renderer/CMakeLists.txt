aimtrainer_require_doctest()
aimtrainer_require_vulkan()

add_executable(aimtrainer_renderer_tests
    renderer_tests.cpp
)

add_dependencies(aimtrainer_renderer_tests aimtrainer_shaders)

target_include_directories(aimtrainer_renderer_tests PRIVATE "${CMAKE_SOURCE_DIR}/libs/vkforge/src")
target_compile_definitions(aimtrainer_renderer_tests PRIVATE
    AIMTRAINER_SHADER_DIR="${CMAKE_BINARY_DIR}/shaders"
)
target_link_libraries(aimtrainer_renderer_tests
    PRIVATE
        aimtrainer::renderer
        vkforge::vkforge
        aimtrainer::vulkan
        aimtrainer::doctest
)

aimtrainer_apply_strict_warnings(aimtrainer_renderer_tests)
add_test(NAME renderer_tests COMMAND aimtrainer_renderer_tests)
