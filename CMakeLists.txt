cmake_minimum_required(VERSION 3.24)
project(rumble_racing_pc VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(RR_BUILD_TESTS "Build platform/game unit and regression tests" ON)

# -----------------------------------------------------------------------------
# Portable Platform Layer (Desktop today; Emscripten/WebAssembly ready)
# -----------------------------------------------------------------------------
add_library(rr_platform STATIC
    src/platform/platform.cpp
)

target_include_directories(rr_platform
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

if(MSVC)
    target_compile_options(rr_platform PRIVATE /W4)
else()
    target_compile_options(rr_platform PRIVATE -Wall -Wextra -Wpedantic)
endif()

# -----------------------------------------------------------------------------
# Native PC Port Executable (src/engine/ and src/game/ will be added here)
# -----------------------------------------------------------------------------
add_executable(rumble_racing_pc
    src/main.cpp
)

target_link_libraries(rumble_racing_pc PRIVATE rr_platform)

# -----------------------------------------------------------------------------
# Tests
# -----------------------------------------------------------------------------
if(RR_BUILD_TESTS)
    enable_testing()
    add_executable(rr_platform_tests
        tests/test_platform_smoke.cpp
    )
    target_link_libraries(rr_platform_tests PRIVATE rr_platform)
    add_test(NAME rr_platform_smoke COMMAND rr_platform_tests)
endif()
