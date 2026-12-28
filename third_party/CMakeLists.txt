include(FetchContent)

# All third-party dependencies are strictly scoped to the project tree.
# If a dependency is vendored directly under third_party/<name>, CMake uses it
# without network access; otherwise FetchContent downloads the pinned tag into
# ${CMAKE_BINARY_DIR}/_deps.

set(FETCHCONTENT_QUIET OFF)

function(_aimtrainer_declare_dep name repo tag)
    set(_vendored_dir "${CMAKE_SOURCE_DIR}/third_party/${name}")
    if(EXISTS "${_vendored_dir}")
        set("FETCHCONTENT_SOURCE_DIR_${name}" "${_vendored_dir}" CACHE PATH "" FORCE)
    endif()
    FetchContent_Declare(${name}
        GIT_REPOSITORY "${repo}"
        GIT_TAG "${tag}"
        GIT_SHALLOW TRUE
        SYSTEM
    )
endfunction()

function(aimtrainer_require_vulkan)
    if(TARGET aimtrainer::vulkan)
        return()
    endif()

    _aimtrainer_declare_dep(VulkanHeaders
        https://github.com/KhronosGroup/Vulkan-Headers.git
        vulkan-sdk-1.4.304.0
    )
    FetchContent_MakeAvailable(VulkanHeaders)

    # Prevent volk from probing system VULKAN_SDK or global paths.
    set(VOLK_PULL_IN_VULKAN OFF CACHE BOOL "" FORCE)
    _aimtrainer_declare_dep(volk
        https://github.com/zeux/volk.git
        1.4.304
    )
    FetchContent_MakeAvailable(volk)

    # Wire fetched Vulkan-Headers directly into volk targets.
    if(TARGET volk)
        target_link_libraries(volk PUBLIC Vulkan::Headers)
    endif()
    if(TARGET volk_headers)
        target_link_libraries(volk_headers INTERFACE Vulkan::Headers)
    endif()

    set(VMA_BUILD_DOCUMENTATION OFF CACHE BOOL "" FORCE)
    set(VMA_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
    _aimtrainer_declare_dep(VulkanMemoryAllocator
        https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git
        v3.3.0
    )
    FetchContent_MakeAvailable(VulkanMemoryAllocator)

    add_library(aimtrainer_vulkan INTERFACE)
    add_library(aimtrainer::vulkan ALIAS aimtrainer_vulkan)
    target_link_libraries(aimtrainer_vulkan INTERFACE
        Vulkan::Headers
        volk::volk
        GPUOpen::VulkanMemoryAllocator
    )
    target_compile_definitions(aimtrainer_vulkan INTERFACE
        VK_NO_PROTOTYPES
        VMA_STATIC_VULKAN_FUNCTIONS=0
        VMA_DYNAMIC_VULKAN_FUNCTIONS=0
    )
    if(APPLE)
        target_compile_definitions(aimtrainer_vulkan INTERFACE
            VK_ENABLE_BETA_EXTENSIONS
        )
    endif()
endfunction()

function(aimtrainer_require_sdl3)
    if(TARGET aimtrainer::sdl3)
        return()
    endif()

    # Keep SDL3 lean: video + raw input + Vulkan surface only.
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
    set(SDL_AUDIO OFF CACHE BOOL "" FORCE)
    # SDL 3.2.10 references SDL_VIRTUAL_JoystickDriver in SDL_joystick.c even when
    # SDL_JOYSTICK=OFF; enabling joystick + virtual joystick (without libusb/hidapi
    # joystick drivers) avoids the undefined static-link symbol on MinGW/Debug builds.
    set(SDL_JOYSTICK ON CACHE BOOL "" FORCE)
    set(SDL_HAPTIC OFF CACHE BOOL "" FORCE)
    set(SDL_HIDAPI ON CACHE BOOL "" FORCE)
    set(SDL_HIDAPI_JOYSTICK OFF CACHE BOOL "" FORCE)
    set(SDL_HIDAPI_LIBUSB OFF CACHE BOOL "" FORCE)
    set(SDL_VIRTUAL_JOYSTICK ON CACHE BOOL "" FORCE)
    set(SDL_SENSOR OFF CACHE BOOL "" FORCE)
    set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
    set(SDL_POWER OFF CACHE BOOL "" FORCE)
    set(SDL_DIALOG OFF CACHE BOOL "" FORCE)
    set(SDL_RENDER OFF CACHE BOOL "" FORCE)
    set(SDL_GPU OFF CACHE BOOL "" FORCE)
    set(SDL_OPENGL OFF CACHE BOOL "" FORCE)
    set(SDL_OPENGLES OFF CACHE BOOL "" FORCE)
    set(SDL_DIRECTX OFF CACHE BOOL "" FORCE)
    set(SDL_VULKAN ON CACHE BOOL "" FORCE)

    _aimtrainer_declare_dep(SDL3
        https://github.com/libsdl-org/SDL.git
        release-3.2.10
    )
    FetchContent_MakeAvailable(SDL3)

    add_library(aimtrainer_sdl3 INTERFACE)
    add_library(aimtrainer::sdl3 ALIAS aimtrainer_sdl3)
    target_link_libraries(aimtrainer_sdl3 INTERFACE SDL3::SDL3-static)
endfunction()

function(aimtrainer_require_json)
    if(TARGET aimtrainer::json)
        return()
    endif()

    set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
    set(JSON_Install OFF CACHE BOOL "" FORCE)
    _aimtrainer_declare_dep(nlohmann_json
        https://github.com/nlohmann/json.git
        v3.12.0
    )
    FetchContent_MakeAvailable(nlohmann_json)

    add_library(aimtrainer_json INTERFACE)
    add_library(aimtrainer::json ALIAS aimtrainer_json)
    target_link_libraries(aimtrainer_json INTERFACE nlohmann_json::nlohmann_json)
endfunction()

function(aimtrainer_require_miniaudio)
    if(TARGET aimtrainer::miniaudio)
        return()
    endif()

    set(MINIAUDIO_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(MINIAUDIO_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(MINIAUDIO_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    set(MINIAUDIO_NO_EXTRA_NODES ON CACHE BOOL "" FORCE)
    set(MINIAUDIO_NO_LIBVORBIS ON CACHE BOOL "" FORCE)
    set(MINIAUDIO_NO_LIBOPUS ON CACHE BOOL "" FORCE)

    _aimtrainer_declare_dep(miniaudio
        https://github.com/mackron/miniaudio.git
        0.11.22
    )
    FetchContent_MakeAvailable(miniaudio)

    add_library(aimtrainer_miniaudio INTERFACE)
    add_library(aimtrainer::miniaudio ALIAS aimtrainer_miniaudio)
    target_include_directories(aimtrainer_miniaudio SYSTEM INTERFACE "${miniaudio_SOURCE_DIR}")
    if(UNIX AND NOT APPLE)
        target_link_libraries(aimtrainer_miniaudio INTERFACE dl pthread m)
    elseif(APPLE)
        target_link_libraries(aimtrainer_miniaudio INTERFACE
            "-framework CoreAudio"
            "-framework AudioToolbox"
            "-framework CoreFoundation"
        )
    endif()
endfunction()

function(aimtrainer_require_tinygltf)
    if(TARGET aimtrainer::tinygltf)
        return()
    endif()

    set(TINYGLTF_HEADER_ONLY ON CACHE BOOL "" FORCE)
    set(TINYGLTF_BUILD_LOADER_EXAMPLE OFF CACHE BOOL "" FORCE)
    set(TINYGLTF_INSTALL OFF CACHE BOOL "" FORCE)
    _aimtrainer_declare_dep(tinygltf
        https://github.com/syoyo/tinygltf.git
        v2.9.6
    )
    FetchContent_MakeAvailable(tinygltf)

    add_library(aimtrainer_tinygltf INTERFACE)
    add_library(aimtrainer::tinygltf ALIAS aimtrainer_tinygltf)
    target_include_directories(aimtrainer_tinygltf SYSTEM INTERFACE "${tinygltf_SOURCE_DIR}")
endfunction()

function(aimtrainer_require_imgui)
    if(TARGET aimtrainer::imgui)
        return()
    endif()

    aimtrainer_require_sdl3()
    aimtrainer_require_vulkan()

    _aimtrainer_declare_dep(imgui
        https://github.com/ocornut/imgui.git
        v1.91.9
    )
    FetchContent_MakeAvailable(imgui)

    add_library(aimtrainer_imgui STATIC
        "${imgui_SOURCE_DIR}/imgui.cpp"
        "${imgui_SOURCE_DIR}/imgui_draw.cpp"
        "${imgui_SOURCE_DIR}/imgui_tables.cpp"
        "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
        "${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp"
        "${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp"
    )
    add_library(aimtrainer::imgui ALIAS aimtrainer_imgui)
    target_include_directories(aimtrainer_imgui SYSTEM PUBLIC
        "${imgui_SOURCE_DIR}"
        "${imgui_SOURCE_DIR}/backends"
    )
    target_link_libraries(aimtrainer_imgui PUBLIC
        aimtrainer::sdl3
        aimtrainer::vulkan
    )
    target_compile_definitions(aimtrainer_imgui PUBLIC
        IMGUI_IMPL_VULKAN_USE_VOLK
        VK_NO_PROTOTYPES
    )
    # Suppress warnings inside third-party Dear ImGui translation units.
    if(MSVC)
        target_compile_options(aimtrainer_imgui PRIVATE /W0)
    else()
        target_compile_options(aimtrainer_imgui PRIVATE -w)
    endif()
endfunction()

function(aimtrainer_require_doctest)
    if(TARGET aimtrainer::doctest)
        return()
    endif()

    set(DOCTEST_WITH_TESTS OFF CACHE BOOL "" FORCE)
    set(DOCTEST_WITH_MAIN_IN_STATIC_LIB OFF CACHE BOOL "" FORCE)
    set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)
    _aimtrainer_declare_dep(doctest
        https://github.com/doctest/doctest.git
        v2.4.11
    )
    FetchContent_MakeAvailable(doctest)

    add_library(aimtrainer_doctest INTERFACE)
    add_library(aimtrainer::doctest ALIAS aimtrainer_doctest)
    target_link_libraries(aimtrainer_doctest INTERFACE doctest::doctest)
    # doctest v2.4.11 includes <ciso646>, which emits #warning under Clang + libstdc++ 16 in C++20.
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(aimtrainer_doctest INTERFACE "-Wno-#warnings")
    endif()
endfunction()

function(aimtrainer_require_glslang)
    if(TARGET glslang-standalone)
        return()
    endif()

    set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
    set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
    set(BUILD_TESTING OFF)
    set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
    set(ALLOW_EXTERNAL_SPIRV_TOOLS OFF CACHE BOOL "" FORCE)
    set(SKIP_GLSLANG_INSTALL ON CACHE BOOL "" FORCE)

    _aimtrainer_declare_dep(glslang
        https://github.com/KhronosGroup/glslang.git
        15.1.0
    )
    FetchContent_MakeAvailable(glslang)
endfunction()

if(AIMTRAINER_FETCH_ALL_DEPS)
    aimtrainer_require_vulkan()
    aimtrainer_require_sdl3()
    aimtrainer_require_json()
    aimtrainer_require_miniaudio()
    aimtrainer_require_tinygltf()
    aimtrainer_require_imgui()
    if(AIMTRAINER_ENABLE_TESTS)
        aimtrainer_require_doctest()
    endif()
endif()
