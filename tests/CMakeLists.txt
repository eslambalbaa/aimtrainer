# Discovers per-subsystem test suites once created by their owning tasks.

set(_aimtrainer_test_suites
    math
    core
    platform
    assets
    renderer
    scenarios
    simulation
    audio
    stats
    ui
    integration
)

foreach(_suite IN LISTS _aimtrainer_test_suites)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_suite}/CMakeLists.txt")
        add_subdirectory("${_suite}")
    endif()
endforeach()
