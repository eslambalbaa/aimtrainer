cmake_minimum_required(VERSION 3.24)

# Allow pinned FetchContent dependencies that declare older cmake_minimum_required
# policies (e.g., doctest v2.4.11) to configure cleanly on CMake 4.x.
if(CMAKE_VERSION VERSION_GREATER_EQUAL "4.0")
    set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "Minimum policy version for third-party dependencies")
endif()

project(aimtrainer
    VERSION 1.0.0
    DESCRIPTION "Cross-platform C++20 / Vulkan 1.3+ 3D FPS Aim Trainer"
    LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(AIMTRAINER_WARNINGS_AS_ERRORS "Treat compiler warnings as errors on first-party targets" ON)
option(AIMTRAINER_ENABLE_TESTS "Enable unit and integration test targets" ON)
option(AIMTRAINER_FETCH_ALL_DEPS "Eagerly fetch all third-party dependencies during configure" OFF)
option(AIMTRAINER_FETCH_GLSLANG "Build Khronos glslang locally if no SPIR-V compiler is found" OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerWarnings)
include(Shaders)

# First-party header-only contracts + SIMD math library.
add_library(aimtrainer_core INTERFACE)
add_library(aimtrainer::core ALIAS aimtrainer_core)
target_include_directories(aimtrainer_core INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_compile_features(aimtrainer_core INTERFACE cxx_std_20)

# Local-only dependency management (FetchContent + optional vendored overrides in third_party/).
add_subdirectory(third_party)

# Pre-wire Vulkan dependencies before vkforge so both aimtrainer and vkforge share one fetch.
aimtrainer_require_vulkan()
if(AIMTRAINER_FETCH_GLSLANG)
    aimtrainer_require_glslang()
endif()
set(VKFORGE_FETCH_GLSLANG ${AIMTRAINER_FETCH_GLSLANG} CACHE BOOL "" FORCE)
set(VKFORGE_SHADER_OUTPUT_DIR "${CMAKE_BINARY_DIR}/shaders" CACHE PATH "" FORCE)
add_subdirectory(libs/vkforge)

# Subsystem modules.
set(_aimtrainer_modules
    platform
    assets
    renderer
    scenarios
    simulation
    audio
    stats
    ui
    app
)

foreach(_module IN LISTS _aimtrainer_modules)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/${_module}/CMakeLists.txt")
        add_subdirectory("src/${_module}")
    endif()
endforeach()

if(AIMTRAINER_ENABLE_TESTS)
    include(CTest)
    if(BUILD_TESTING)
        add_subdirectory(tests)
    endif()
endif()
