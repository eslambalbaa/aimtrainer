# Local GLSL -> SPIR-V shader compilation helper.
# Searches project-local third_party/tools/, optional FetchContent glslang,
# read-only VULKAN_SDK lookup, and PATH without modifying any global state.

find_package(Python3 COMPONENTS Interpreter QUIET)

function(aimtrainer_find_shader_compiler out_compiler out_kind)
    set(_local_tools "${CMAKE_SOURCE_DIR}/third_party/tools")
    set(_hints "${_local_tools}")
    if(DEFINED ENV{VULKAN_SDK} AND NOT "$ENV{VULKAN_SDK}" STREQUAL "")
        list(APPEND _hints "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin")
    endif()

    find_program(_glslc_exe NAMES glslc HINTS ${_hints})
    if(_glslc_exe)
        set(${out_compiler} "${_glslc_exe}" PARENT_SCOPE)
        set(${out_kind} "glslc" PARENT_SCOPE)
        return()
    endif()

    find_program(_glslang_exe NAMES glslangValidator glslang HINTS ${_hints})
    if(_glslang_exe)
        set(${out_compiler} "${_glslang_exe}" PARENT_SCOPE)
        set(${out_kind} "glslang" PARENT_SCOPE)
        return()
    endif()

    if(TARGET glslang-standalone)
        set(${out_compiler} "$<TARGET_FILE:glslang-standalone>" PARENT_SCOPE)
        set(${out_kind} "glslang" PARENT_SCOPE)
        return()
    endif()

    set(${out_compiler} "" PARENT_SCOPE)
    set(${out_kind} "" PARENT_SCOPE)
endfunction()

function(aimtrainer_add_shaders target_name)
    cmake_parse_arguments(ARG "" "OUTPUT_DIR" "SOURCES" ${ARGN})
    if(NOT ARG_OUTPUT_DIR)
        set(ARG_OUTPUT_DIR "${CMAKE_BINARY_DIR}/shaders")
    endif()

    if(AIMTRAINER_FETCH_GLSLANG)
        aimtrainer_require_glslang()
    endif()

    aimtrainer_find_shader_compiler(_compiler _kind)
    if(NOT _compiler)
        message(FATAL_ERROR
            "No SPIR-V shader compiler (glslc or glslangValidator) was found. "
            "Place glslc/glslangValidator inside third_party/tools/ or configure with "
            "-DAIMTRAINER_FETCH_GLSLANG=ON to build glslang locally inside build/_deps."
        )
    endif()

    file(MAKE_DIRECTORY "${ARG_OUTPUT_DIR}")
    set(_spv_outputs "")

    foreach(_shader IN LISTS ARG_SOURCES)
        get_filename_component(_shader_abs "${_shader}" ABSOLUTE)
        get_filename_component(_shader_name "${_shader}" NAME)
        set(_spv_out "${ARG_OUTPUT_DIR}/${_shader_name}.spv")

        if(_kind STREQUAL "glslc")
            set(_cmd "${_compiler}" --target-env=vulkan1.3 -O "${_shader_abs}" -o "${_spv_out}")
        else()
            set(_cmd "${_compiler}" --target-env vulkan1.3 -V "${_shader_abs}" -o "${_spv_out}")
        endif()

        add_custom_command(
            OUTPUT "${_spv_out}"
            COMMAND ${_cmd}
            DEPENDS "${_shader_abs}"
            COMMENT "Compiling SPIR-V shader ${_shader_name}"
            VERBATIM
        )
        list(APPEND _spv_outputs "${_spv_out}")
    endforeach()

    add_custom_target(${target_name} ALL DEPENDS ${_spv_outputs})
endfunction()
