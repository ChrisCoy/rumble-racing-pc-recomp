cmake_minimum_required(VERSION 3.24)
project(rumble_racing_pc VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(RR_BUILD_TESTS "Build PC runtime/HAL unit and regression tests" ON)

# Path to the verified PS2 C decompilation submodule
set(RR_PS2_DECOMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ps2-decomp" CACHE PATH "Path to rumble-racing-ps2-decomp submodule")

# -----------------------------------------------------------------------------
# PC Runtime / HAL Library
# -----------------------------------------------------------------------------
add_library(rr_runtime STATIC
    src/hal/runtime.cpp
)

target_include_directories(rr_runtime
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

if(MSVC)
    target_compile_options(rr_runtime PRIVATE /W4)
else()
    target_compile_options(rr_runtime PRIVATE -Wall -Wextra -Wpedantic)
endif()

# -----------------------------------------------------------------------------
# Native PC Port Executable
# -----------------------------------------------------------------------------
add_executable(rumble_racing_pc
    src/main.cpp
)

target_link_libraries(rumble_racing_pc PRIVATE rr_runtime)

# -----------------------------------------------------------------------------
# Tests
# -----------------------------------------------------------------------------
if(RR_BUILD_TESTS)
    enable_testing()
    add_executable(rr_runtime_tests
        tests/test_runtime_smoke.cpp
    )
    target_link_libraries(rr_runtime_tests PRIVATE rr_runtime)
    add_test(NAME rr_runtime_smoke COMMAND rr_runtime_tests)
endif()
