cmake_minimum_required(VERSION 3.24)

project(vkforge
    VERSION 1.0.0
    DESCRIPTION "Standalone, window-system-agnostic C++20 Vulkan 1.3+ high-FPS PBR renderer library"
    LANGUAGES CXX
)

option(VKFORGE_BUILD_SHADERS "Compile vkforge GLSL shaders to SPIR-V" ON)
option(VKFORGE_FETCH_GLSLANG "Fetch and build Khronos glslang if no SPIR-V compiler is found" OFF)
set(VKFORGE_SHADER_OUTPUT_DIR "${CMAKE_BINARY_DIR}/shaders" CACHE PATH
    "Output directory for compiled vkforge SPIR-V shaders")

# Reuse Vulkan/volk/VMA targets if already provided by a parent project, otherwise
# fetch pinned releases automatically so vkforge works as a zero-setup drop-in library.
if(NOT TARGET vkforge_vulkan_deps)
    add_library(vkforge_vulkan_deps INTERFACE)
    if(TARGET Vulkan::Headers AND TARGET volk::volk AND TARGET GPUOpen::VulkanMemoryAllocator)
        target_link_libraries(vkforge_vulkan_deps INTERFACE
            Vulkan::Headers
            volk::volk
            GPUOpen::VulkanMemoryAllocator
        )
    else()
        include(FetchContent)
        if(NOT TARGET Vulkan::Headers)
            FetchContent_Declare(vkforge_VulkanHeaders
                GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
                GIT_TAG vulkan-sdk-1.4.304.0
                GIT_SHALLOW TRUE
                SYSTEM
            )
            FetchContent_MakeAvailable(vkforge_VulkanHeaders)
        endif()
        if(NOT TARGET volk::volk)
            set(VOLK_PULL_IN_VULKAN OFF CACHE BOOL "" FORCE)
            FetchContent_Declare(vkforge_volk
                GIT_REPOSITORY https://github.com/zeux/volk.git
                GIT_TAG 1.4.304
                GIT_SHALLOW TRUE
                SYSTEM
            )
            FetchContent_MakeAvailable(vkforge_volk)
            if(TARGET volk)
                target_link_libraries(volk PUBLIC Vulkan::Headers)
            endif()
        endif()
        if(NOT TARGET GPUOpen::VulkanMemoryAllocator)
            set(VMA_BUILD_DOCUMENTATION OFF CACHE BOOL "" FORCE)
            set(VMA_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
            FetchContent_Declare(vkforge_VMA
                GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git
                GIT_TAG v3.3.0
                GIT_SHALLOW TRUE
                SYSTEM
            )
            FetchContent_MakeAvailable(vkforge_VMA)
        endif()
        target_link_libraries(vkforge_vulkan_deps INTERFACE
            Vulkan::Headers
            volk::volk
            GPUOpen::VulkanMemoryAllocator
        )
    endif()
    target_compile_definitions(vkforge_vulkan_deps INTERFACE
        VK_NO_PROTOTYPES
        VMA_STATIC_VULKAN_FUNCTIONS=0
        VMA_DYNAMIC_VULKAN_FUNCTIONS=0
    )
    if(APPLE)
        target_compile_definitions(vkforge_vulkan_deps INTERFACE VK_ENABLE_BETA_EXTENSIONS)
    endif()
endif()

if(VKFORGE_BUILD_SHADERS)
    set(_vkforge_shader_hints "${CMAKE_SOURCE_DIR}/third_party/tools")
    if(DEFINED ENV{VULKAN_SDK} AND NOT "$ENV{VULKAN_SDK}" STREQUAL "")
        list(APPEND _vkforge_shader_hints "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin")
    endif()

    find_program(_vkforge_glslc NAMES glslc HINTS ${_vkforge_shader_hints})
    find_program(_vkforge_glslang NAMES glslangValidator glslang HINTS ${_vkforge_shader_hints})

    if(_vkforge_glslc)
        set(_vkforge_compiler "${_vkforge_glslc}")
        set(_vkforge_kind "glslc")
    elseif(_vkforge_glslang)
        set(_vkforge_compiler "${_vkforge_glslang}")
        set(_vkforge_kind "glslang")
    elseif(TARGET glslang-standalone)
        set(_vkforge_compiler "$<TARGET_FILE:glslang-standalone>")
        set(_vkforge_kind "glslang")
    elseif(VKFORGE_FETCH_GLSLANG)
        include(FetchContent)
        set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
        set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
        set(BUILD_TESTING OFF)
        set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
        set(ALLOW_EXTERNAL_SPIRV_TOOLS OFF CACHE BOOL "" FORCE)
        set(SKIP_GLSLANG_INSTALL ON CACHE BOOL "" FORCE)
        FetchContent_Declare(vkforge_glslang
            GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git
            GIT_TAG 15.1.0
            GIT_SHALLOW TRUE
            SYSTEM
        )
        FetchContent_MakeAvailable(vkforge_glslang)
        set(_vkforge_compiler "$<TARGET_FILE:glslang-standalone>")
        set(_vkforge_kind "glslang")
    else()
        message(FATAL_ERROR
            "vkforge: No SPIR-V compiler (glslc or glslangValidator) found. "
            "Install Vulkan SDK or pass -DVKFORGE_FETCH_GLSLANG=ON."
        )
    endif()

    file(MAKE_DIRECTORY "${VKFORGE_SHADER_OUTPUT_DIR}")
    set(_vkforge_spv_outputs "")
    foreach(_shader_file
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/pbr.vert"
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/pbr.frag"
    )
        get_filename_component(_shader_name "${_shader_file}" NAME)
        set(_spv_out "${VKFORGE_SHADER_OUTPUT_DIR}/${_shader_name}.spv")
        if(_vkforge_kind STREQUAL "glslc")
            set(_cmd "${_vkforge_compiler}" --target-env=vulkan1.3 -O "${_shader_file}" -o "${_spv_out}")
        else()
            set(_cmd "${_vkforge_compiler}" --target-env vulkan1.3 -V "${_shader_file}" -o "${_spv_out}")
        endif()
        add_custom_command(
            OUTPUT "${_spv_out}"
            COMMAND ${_cmd}
            DEPENDS "${_shader_file}"
            COMMENT "vkforge: Compiling SPIR-V shader ${_shader_name}"
            VERBATIM
        )
        list(APPEND _vkforge_spv_outputs "${_spv_out}")
    endforeach()

    add_custom_target(vkforge_shaders ALL DEPENDS ${_vkforge_spv_outputs})
endif()

add_library(vkforge STATIC
    include/vkforge/types.hpp
    include/vkforge/renderer.hpp
    include/vkforge/vkforge.hpp
    src/gpu_types.hpp
    src/vk_raii.hpp
    src/vma_impl.cpp
    src/vulkan_renderer.cpp
)
add_library(vkforge::vkforge ALIAS vkforge)

if(TARGET vkforge_shaders)
    add_dependencies(vkforge vkforge_shaders)
endif()

target_compile_features(vkforge PUBLIC cxx_std_20)
target_include_directories(vkforge
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_link_libraries(vkforge PRIVATE vkforge_vulkan_deps)

if(MSVC)
    target_compile_options(vkforge PRIVATE /W4 /permissive-)
    set_source_files_properties(src/vma_impl.cpp PROPERTIES COMPILE_OPTIONS "/W0")
else()
    target_compile_options(vkforge PRIVATE -Wall -Wextra -Wpedantic)
    set_source_files_properties(src/vma_impl.cpp PROPERTIES COMPILE_OPTIONS "-w")
endif()
