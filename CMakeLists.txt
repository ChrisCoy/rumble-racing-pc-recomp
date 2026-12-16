cmake_minimum_required(VERSION 3.24)
project(rumble_racing_pc VERSION 0.1.0 LANGUAGES C CXX ASM)

# Default to RelWithDebInfo (-O2 -g) for single-config generators (e.g. Ninja) when unset,
# so native code, tests, and legacy game code aren't silently built at -O0.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "RelWithDebInfo" CACHE STRING "Build type (Debug, Release, RelWithDebInfo, MinSizeRel)" FORCE)
endif()

# MinGW: link the GCC runtime statically so a different libstdc++-6.dll earlier in PATH
# (e.g. Git for Windows) cannot shadow the toolchain's own and cause "Entry Point Not Found".
if(MINGW)
    add_link_options(-static-libgcc -static-libstdc++)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(RR_BUILD_TESTS "Build platform/game unit and regression tests" ON)
set(RR_VIDEO_BACKEND "RAYLIB" CACHE STRING "Video/window/input backend: RAYLIB | NULL")
set_property(CACHE RR_VIDEO_BACKEND PROPERTY STRINGS RAYLIB NULL)
set(RR_AUDIO_BACKEND "MINIAUDIO" CACHE STRING "Audio backend: MINIAUDIO | NULL")
set_property(CACHE RR_AUDIO_BACKEND PROPERTY STRINGS MINIAUDIO NULL)

# -----------------------------------------------------------------------------
# Portable Platform Layer (Desktop today; Emscripten/WebAssembly ready)
# Third-party headers (raylib, miniaudio) are PRIVATE to this target.
# -----------------------------------------------------------------------------
set(RR_PLATFORM_SOURCES
    src/platform/common/fs_native.cpp
    src/platform/common/time_native.cpp
)

if(RR_VIDEO_BACKEND STREQUAL "RAYLIB")
    include(FetchContent)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
    set(CUSTOMIZE_BUILD ON CACHE BOOL "" FORCE)
    FetchContent_Declare(raylib
        GIT_REPOSITORY https://github.com/raysan5/raylib.git
        GIT_TAG        5.5
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(raylib)
    list(APPEND RR_PLATFORM_SOURCES
        src/platform/raylib/video_raylib.cpp
        src/platform/raylib/input_raylib.cpp
    )
elseif(RR_VIDEO_BACKEND STREQUAL "NULL")
    list(APPEND RR_PLATFORM_SOURCES
        src/platform/null/video_null.cpp
        src/platform/null/input_null.cpp
    )
else()
    message(FATAL_ERROR "Unknown RR_VIDEO_BACKEND '${RR_VIDEO_BACKEND}'")
endif()

if(RR_AUDIO_BACKEND STREQUAL "MINIAUDIO")
    list(APPEND RR_PLATFORM_SOURCES src/platform/miniaudio/audio_miniaudio.cpp)
elseif(RR_AUDIO_BACKEND STREQUAL "NULL")
    list(APPEND RR_PLATFORM_SOURCES src/platform/null/audio_null.cpp)
else()
    message(FATAL_ERROR "Unknown RR_AUDIO_BACKEND '${RR_AUDIO_BACKEND}'")
endif()

include(FetchContent)
FetchContent_Declare(libmpeg2
    URL https://download.videolan.org/contrib/libmpeg2/libmpeg2-0.5.1.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_GetProperties(libmpeg2)
if(NOT libmpeg2_POPULATED)
    FetchContent_Populate(libmpeg2)
endif()
add_library(rr_libmpeg2 STATIC
    "${libmpeg2_SOURCE_DIR}/libmpeg2/alloc.c"
    "${libmpeg2_SOURCE_DIR}/libmpeg2/cpu_accel.c"
    "${libmpeg2_SOURCE_DIR}/libmpeg2/cpu_state.c"
    "${libmpeg2_SOURCE_DIR}/libmpeg2/decode.c"
    "${libmpeg2_SOURCE_DIR}/libmpeg2/header.c"
    "${libmpeg2_SOURCE_DIR}/libmpeg2/idct.c"
    "${libmpeg2_SOURCE_DIR}/libmpeg2/motion_comp.c"
    "${libmpeg2_SOURCE_DIR}/libmpeg2/slice.c"
)
target_include_directories(rr_libmpeg2
    PUBLIC  "${libmpeg2_SOURCE_DIR}/include"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/libmpeg2" "${libmpeg2_SOURCE_DIR}/libmpeg2"
)
target_compile_definitions(rr_libmpeg2 PRIVATE HAVE_CONFIG_H)
if(NOT MSVC)
    target_compile_options(rr_libmpeg2 PRIVATE -O2 -w)
endif()
list(APPEND RR_PLATFORM_SOURCES src/platform/libmpeg2/media_libmpeg2.cpp)

add_library(rr_platform STATIC ${RR_PLATFORM_SOURCES})

target_include_directories(rr_platform
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(rr_platform PRIVATE rr_libmpeg2)

if(RR_VIDEO_BACKEND STREQUAL "RAYLIB")
    target_link_libraries(rr_platform PRIVATE raylib)
endif()
if(RR_AUDIO_BACKEND STREQUAL "MINIAUDIO")
    target_include_directories(rr_platform PRIVATE third_party/miniaudio)
    if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
        target_link_libraries(rr_platform PRIVATE pthread dl m)
    endif()
endif()

# Warnings only on our own sources (not on vendored miniaudio).
if(MSVC)
    target_compile_options(rr_platform PRIVATE /W4)
else()
    target_compile_options(rr_platform PRIVATE -Wall -Wextra)
endif()

# -----------------------------------------------------------------------------
# Native engine layer (100% native C++20, no PS2 addressing): asset parsers, rendering glue.
# -----------------------------------------------------------------------------
add_library(rr_compat STATIC src/compat/rr_compat.cpp)
target_include_directories(rr_compat PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
if(MSVC)
    target_compile_options(rr_compat PRIVATE /W4)
else()
    target_compile_options(rr_compat PRIVATE -Wall -Wextra)
endif()

# 32-bit builds: the PS2 RAM window is part of the executable image (see src/compat/arena_image.c). Executables that
# use the arena list ${RR_ARENA_OBJECTS} FIRST among their sources and add ${RR_ARENA_LINK_OPTIONS}.
if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    add_library(rr_arena_image OBJECT src/compat/arena_image.c)
    set(RR_ARENA_OBJECTS $<TARGET_OBJECTS:rr_arena_image>)
    set(RR_ARENA_LINK_OPTIONS
        -Wl,--image-base=0x100000 -Wl,--disable-dynamicbase -Wl,--disable-reloc-section
        -Wl,/merge:.text=.arena -Wl,/merge:.rdata=.arena -Wl,/merge:.data=.arena -Wl,/merge:.buildid=.arena)
else()
    set(RR_ARENA_OBJECTS "")
    set(RR_ARENA_LINK_OPTIONS "")
endif()

add_library(rr_engine STATIC
    src/engine/resource/chunk_file.cpp
    src/engine/graphics/texture/txf.cpp
    src/engine/graphics/scene/obf.cpp
    src/engine/graphics/scene/o3d.cpp
    src/engine/graphics/viewer.cpp
    src/engine/util/png_writer.cpp
)
target_include_directories(rr_engine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(rr_engine PUBLIC rr_platform)
if(MSVC)
    target_compile_options(rr_engine PRIVATE /W4)
else()
    target_compile_options(rr_engine PRIVATE -Wall -Wextra)
endif()

# -----------------------------------------------------------------------------
# Legacy game code: decompiled PS2 C from the ps2-decomp submodule, compiled natively on top of rr_compat.
# A host ps2types.h is generated at configure time (tools/gen_host_shim.py); the list of files that
# compile cleanly lives in src/game/legacy_sources.cmake (regenerate with tools/probe_legacy.py).
# -----------------------------------------------------------------------------
option(RR_LEGACY_TRACE "Instrument legacy functions (-finstrument-functions) for crash tracing in rr_legacy_exp" OFF)
option(RR_BUILD_LEGACY "Compile decompiled legacy game code (needs Python 3 and the ps2-decomp submodule)" ON)
if(RR_BUILD_LEGACY AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/ps2-decomp/include/ps2types.h")
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        # 32-bit target: PS2 pointers are native pointers, so the original headers/sources are used with a minimal prep.
        if(CMAKE_SIZEOF_VOID_P EQUAL 4)
            set(RR_LEGACY_MODE_ARG 32)
            set(RR_LEGACY_LIST_FILE "src/game/legacy_sources32.txt")
            set(RR_LEGACY_GEN_DIR "src/game/generated32")
        else()
            set(RR_LEGACY_MODE_ARG "")
            set(RR_LEGACY_LIST_FILE "src/game/legacy_sources.txt")
            set(RR_LEGACY_GEN_DIR "src/game/generated")
        endif()
        set(RR_HOST_INC "${CMAKE_BINARY_DIR}/host_shim/inc")
        set(RR_LEGACY_SRC_DIR "${CMAKE_BINARY_DIR}/legacy_src")
        file(MAKE_DIRECTORY "${RR_HOST_INC}")
        # 1) patched headers (pointer members -> u32), 2) host ps2types.h, 3) prepped copies of the listed sources
        if(CMAKE_SIZEOF_VOID_P EQUAL 4)
            set(RR_R1 0)
        else()
            execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_host_headers.py"
                            "${CMAKE_CURRENT_SOURCE_DIR}/ps2-decomp/include" "${RR_HOST_INC}" RESULT_VARIABLE RR_R1)
        endif()
        execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_host_shim.py"
                        "${CMAKE_CURRENT_SOURCE_DIR}/ps2-decomp/include/ps2types.h" "${RR_HOST_INC}/ps2types.h" ${RR_LEGACY_MODE_ARG}
                        RESULT_VARIABLE RR_R2)
        execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/legacy_prep.py"
                        "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/${RR_LEGACY_LIST_FILE}" "${RR_LEGACY_SRC_DIR}" ${RR_LEGACY_MODE_ARG}
                        RESULT_VARIABLE RR_R3)
        if(NOT (RR_R1 EQUAL 0 AND RR_R2 EQUAL 0 AND RR_R3 EQUAL 0))
            message(FATAL_ERROR "legacy source generation failed")
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/${RR_LEGACY_LIST_FILE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/legacy_common.py")
        file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/${RR_LEGACY_LIST_FILE}" RR_LEGACY_LIST)
        set(RR_LEGACY_ALL_SOURCES "")
        foreach(f ${RR_LEGACY_LIST})
            if(f)
                list(APPEND RR_LEGACY_ALL_SOURCES "${RR_LEGACY_SRC_DIR}/${f}")
            endif()
        endforeach()
        # Hand-written replacements for legacy functions (listed in src/game/legacy_exclude.txt so they are not duplicated)
        file(GLOB RR_LEGACY_OVERRIDES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/game/overrides/*.c")
        set_source_files_properties(
            "${CMAKE_CURRENT_SOURCE_DIR}/src/game/overrides/vu1_exec.c"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/game/overrides/gs_ot_kick.c"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/game/overrides/gs_load_image.c"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/game/overrides/ipu_decode_image.c"
            PROPERTIES COMPILE_OPTIONS "-O3;-msse2;-mfpmath=sse"
        )
        # VU1 microcode AOT translation (tools/gen_vu1_rec.py). BYOD: generated into the build tree from the user's
        # ELF; without the ELF vu1_exec.c keeps using its interpreter.
        set(RR_GAME_ELF "${CMAKE_CURRENT_SOURCE_DIR}/ps2gamefiles/extracted/SLUS_201.74")
        set(RR_VU1_REC_DIR "${CMAKE_BINARY_DIR}/generated_vu1")
        if(EXISTS "${RR_GAME_ELF}")
            add_custom_command(OUTPUT "${RR_VU1_REC_DIR}/vu1_rec.inc"
                COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_vu1_rec.py" "${RR_GAME_ELF}" "${RR_VU1_REC_DIR}/vu1_rec.inc"
                DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_vu1_rec.py" "${RR_GAME_ELF}"
                COMMENT "Translating VU1 microcode (gen_vu1_rec.py)")
            add_custom_target(rr_vu1_rec_gen DEPENDS "${RR_VU1_REC_DIR}/vu1_rec.inc")
            set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/game/overrides/vu1_exec.c" APPEND PROPERTY
                OBJECT_DEPENDS "${RR_VU1_REC_DIR}/vu1_rec.inc")
            set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/game/overrides/vu1_exec.c" APPEND PROPERTY
                COMPILE_DEFINITIONS RR_VU1_REC=1)
            set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/game/overrides/vu1_exec.c" APPEND PROPERTY
                INCLUDE_DIRECTORIES "${RR_VU1_REC_DIR}")
        endif()
        add_library(rr_game_legacy STATIC ${RR_LEGACY_ALL_SOURCES} ${RR_LEGACY_OVERRIDES})
        if(TARGET rr_vu1_rec_gen)
            add_dependencies(rr_game_legacy rr_vu1_rec_gen)
        endif()
        set_target_properties(rr_game_legacy PROPERTIES LINKER_LANGUAGE C C_STANDARD 11 C_EXTENSIONS ON)
        target_compile_definitions(rr_game_legacy PRIVATE PS2_FULL_BUILD)
        # EE low RAM semantics for strcpy/strcat from/into NULL (src/game/overrides/ps2_low_ram_str.c), every consumer
        target_link_options(rr_game_legacy INTERFACE "-Wl,--wrap=strcpy" "-Wl,--wrap=strcat")
        # int<->pointer conversions are intentional: legacy pointers are 32-bit arena addresses (zero-extend / truncate)
        # -frounding-math: no compile-time folding of inexact float ops (clang folds round-to-nearest; the EE rounds
        # them toward zero at run time, e.g. `x * 93.8666f * 0.0008f` with x a branch constant, memdiff #12)
        target_compile_options(rr_game_legacy PRIVATE -w -fno-strict-aliasing -ffp-contract=off -fwrapv -fno-omit-frame-pointer
            -frounding-math -Wno-error=int-conversion -Wno-error=incompatible-pointer-types)
        if(RR_LEGACY_TRACE)
            target_compile_options(rr_game_legacy PRIVATE -finstrument-functions)
        endif()
        # EE FPU rounding: legacy_src divides / square roots / doubles run round-to-nearest inside the game thread's
        # round-toward-zero mode (tools/ee_fpu_cc.py, src/game/overrides/ee_fpu.c)
        set_target_properties(rr_game_legacy PROPERTIES
            C_COMPILER_LAUNCHER "${Python3_EXECUTABLE};${CMAKE_CURRENT_SOURCE_DIR}/tools/ee_fpu_cc.py")
        # ... and PCSX2's add/sub guard-bit masking for the files / lines in tools/ee_fpu_mask.txt: rebuild on edits
        set_property(SOURCE ${RR_LEGACY_ALL_SOURCES} APPEND PROPERTY OBJECT_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/ee_fpu_mask.txt" "${CMAKE_CURRENT_SOURCE_DIR}/tools/ee_fpu_cc.py")
        if(CMAKE_SIZEOF_VOID_P EQUAL 4)
            target_include_directories(rr_game_legacy BEFORE PRIVATE "${RR_HOST_INC}" "${CMAKE_CURRENT_SOURCE_DIR}/ps2-decomp/include")
        else()
            target_include_directories(rr_game_legacy BEFORE PRIVATE "${RR_HOST_INC}")
        endif()
        target_link_libraries(rr_game_legacy PUBLIC rr_compat)
        # Link support generated from the library's unresolved symbols (tools/gen_link_support.py):
        # absolute D_XXXXXXXX data symbols + stubs for not-yet-ported functions.
        add_library(rr_legacy_support OBJECT
            ${RR_LEGACY_GEN_DIR}/legacy_absyms.s
            ${RR_LEGACY_GEN_DIR}/legacy_stubs.c
            ${RR_LEGACY_GEN_DIR}/legacy_fntable.c
            src/game/support/ps2_missing_functions.c)
        target_compile_options(rr_legacy_support PRIVATE -w)
        # Executables that link the legacy code must sit below 2 GB at a fixed address (0x40000000, clear of the arena and hardware windows) so RIP-relative
        # references to the identity-mapped PS2 addresses (0x00100000..) reach them. HEVA keeps Windows
        # from filling the low address range the arena needs.
        if(CMAKE_SIZEOF_VOID_P EQUAL 4)
            set(RR_LEGACY_LINK_OPTIONS ${RR_ARENA_LINK_OPTIONS})
        elseif(WIN32)
            set(RR_LEGACY_LINK_OPTIONS -Wl,--image-base=0x40000000 -Wl,--disable-dynamicbase -Wl,--high-entropy-va)
        else()
            set(RR_LEGACY_LINK_OPTIONS -no-pie -Wl,-Ttext-segment=0x40000000)
        endif()
        set(RR_LEGACY_ENABLED ON)
    else()
        message(WARNING "Python 3 not found: legacy game code disabled")
    endif()
endif()

# -----------------------------------------------------------------------------
# Native PC Port Executable (src/engine/ and src/game/ will be added here)
# -----------------------------------------------------------------------------
add_executable(rumble_racing_pc
    src/main.cpp
)

target_link_libraries(rumble_racing_pc PRIVATE rr_engine rr_platform)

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

    add_executable(rr_engine_tests tests/test_chunk_file.cpp)
    target_link_libraries(rr_engine_tests PRIVATE rr_engine)
    add_test(NAME rr_engine_chunk_file COMMAND rr_engine_tests)

    add_executable(rr_txf_tests tests/test_txf.cpp)
    target_link_libraries(rr_txf_tests PRIVATE rr_engine)
    add_test(NAME rr_engine_txf COMMAND rr_txf_tests)

    add_executable(rr_flm_tests tests/test_flm.cpp)
    target_include_directories(rr_flm_tests PRIVATE include)
    target_link_libraries(rr_flm_tests PRIVATE rr_platform)
    add_test(NAME rr_flm_demux COMMAND rr_flm_tests WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

    add_executable(rr_obf_tests tests/test_obf.cpp)
    target_link_libraries(rr_obf_tests PRIVATE rr_engine)
    add_test(NAME rr_engine_obf COMMAND rr_obf_tests)

    add_executable(rr_compat_tests ${RR_ARENA_OBJECTS} tests/test_compat.cpp)
    target_link_libraries(rr_compat_tests PRIVATE rr_compat rr_platform)
    target_link_options(rr_compat_tests PRIVATE ${RR_ARENA_LINK_OPTIONS})
    add_test(NAME rr_compat COMMAND rr_compat_tests)

    if(RR_LEGACY_ENABLED)
        add_executable(rr_legacy_tests ${RR_ARENA_OBJECTS} tests/test_legacy_physics.cpp $<TARGET_OBJECTS:rr_legacy_support>)
        target_link_libraries(rr_legacy_tests PRIVATE rr_game_legacy rr_compat rr_platform)
        target_link_options(rr_legacy_tests PRIVATE ${RR_LEGACY_LINK_OPTIONS})
        add_test(NAME rr_legacy_physics COMMAND rr_legacy_tests)

        add_executable(rr_oracle_parity ${RR_ARENA_OBJECTS} tests/test_oracle_parity.cpp $<TARGET_OBJECTS:rr_legacy_support>)
        target_link_libraries(rr_oracle_parity PRIVATE rr_game_legacy rr_compat rr_platform)
        target_link_options(rr_oracle_parity PRIVATE ${RR_LEGACY_LINK_OPTIONS})
        add_test(NAME rr_oracle_parity COMMAND rr_oracle_parity)

        add_executable(rr_legacy_boot_tests ${RR_ARENA_OBJECTS} tests/test_legacy_boot.cpp $<TARGET_OBJECTS:rr_legacy_support>)
        target_link_libraries(rr_legacy_boot_tests PRIVATE rr_game_legacy rr_compat rr_platform)
        target_link_options(rr_legacy_boot_tests PRIVATE ${RR_LEGACY_LINK_OPTIONS})
        add_test(NAME rr_legacy_boot COMMAND rr_legacy_boot_tests)
        add_executable(rr_mc_host_tests ${RR_ARENA_OBJECTS} tests/test_mc_host.cpp $<TARGET_OBJECTS:rr_legacy_support>)
        target_link_libraries(rr_mc_host_tests PRIVATE rr_game_legacy rr_compat rr_platform)
        target_link_options(rr_mc_host_tests PRIVATE ${RR_LEGACY_LINK_OPTIONS})
        add_test(NAME rr_mc_host COMMAND rr_mc_host_tests)
        add_executable(rr_memcard_layer_tests ${RR_ARENA_OBJECTS} tests/test_memcard_layer.cpp $<TARGET_OBJECTS:rr_legacy_support>)
        target_link_libraries(rr_memcard_layer_tests PRIVATE rr_game_legacy rr_compat rr_platform)
        target_link_options(rr_memcard_layer_tests PRIVATE ${RR_LEGACY_LINK_OPTIONS})
        add_test(NAME rr_memcard_layer COMMAND rr_memcard_layer_tests)
        # N1: the real game entry point (not a ctest; see tests/rr_game.cpp)
        # Debug mods ported from the decomp (src/mods/, inert unless RR_MOD=sandbox,ai_driver) are wired with linker
        # --wrap on the native game functions the PS2 mods hook by JAL patch; rr_game only, so the ctests are unaffected.
        set(RR_MOD_SOURCES src/mods/rr_mods.c src/mods/debug_sandbox/debug_mod.c src/mods/ai_driver/ai_driver.c)
        set(RR_MOD_WRAPS
            frontend_run_screen frontend_screen_main_menu race_sim_update_frame race_render_frame
            race_spawn_starting_grid scene_vis_draw_sectors actor_pickup_on_collect   # debug_sandbox (HOOK 0..6)
            actor_create_id scene_update_actor_sounds                          # debug_sandbox HOOK 7-8 (Zone F)
            ai_update_car_throttle_steer car_actor_init car_powerup_reset_all          # ai_driver
            math_rand_sys_init)  # memdiff `#! rand-seeds` (rr_mods.c)
        # The PS2 side runs the mods as EE FPU code: same float flags + EE FPU launcher as the legacy C (memdiff #42,
        # sandbox clipper x/w truncated to 1679 vs 1680); the launcher leaves src/mods/rr_mods.c and C++ unchanged
        set_source_files_properties(${RR_MOD_SOURCES} PROPERTIES COMPILE_OPTIONS "-fno-strict-aliasing;-fwrapv;-ffp-contract=off;-Wno-int-conversion;-Wno-pointer-to-int-cast;-Wno-int-to-pointer-cast"
            OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/ee_fpu_mask.txt;${CMAKE_CURRENT_SOURCE_DIR}/tools/ee_fpu_cc.py")
        add_executable(rr_game ${RR_ARENA_OBJECTS} tests/rr_game.cpp tests/rr_scenario.cpp tests/rr_watch.cpp tests/rr_trace.cpp tests/rr_ctl_server.cpp
            ${RR_MOD_SOURCES} $<TARGET_OBJECTS:rr_legacy_support>)
        # rr_trace.cpp reads the instrumented function's arguments through __builtin_frame_address(1)
        set_source_files_properties(tests/rr_trace.cpp PROPERTIES COMPILE_OPTIONS "-fno-omit-frame-pointer")
        set_target_properties(rr_game PROPERTIES
            C_COMPILER_LAUNCHER "${Python3_EXECUTABLE};${CMAKE_CURRENT_SOURCE_DIR}/tools/ee_fpu_cc.py")
        target_link_libraries(rr_game PRIVATE rr_game_legacy rr_compat rr_platform)
        target_link_options(rr_game PRIVATE ${RR_LEGACY_LINK_OPTIONS})
        foreach(w ${RR_MOD_WRAPS})
            target_link_options(rr_game PRIVATE "-Wl,--wrap=${w}")
        endforeach()
        if(WIN32)
            target_link_libraries(rr_game PRIVATE ws2_32)
        endif()

        # Experiment driver (not a test): real engine_init + game_mode_init.
        add_executable(rr_legacy_exp ${RR_ARENA_OBJECTS} tests/exp_legacy_race.cpp $<TARGET_OBJECTS:rr_legacy_support>)
        add_test(NAME rr_legacy_track COMMAND rr_legacy_exp --test)
        if(EXISTS "${CMAKE_SOURCE_DIR}/ps2gamefiles/extracted/SLUS_201.74")
            add_test(NAME rr_legacy_autosteer COMMAND rr_legacy_exp --race)
            set_tests_properties(rr_legacy_autosteer PROPERTIES ENVIRONMENT
                "RR_DISC_DIR=${CMAKE_SOURCE_DIR}/ps2gamefiles/extracted;RR_AUTO_STEER=1;RR_FRAMES=2500")
        endif()
        target_link_libraries(rr_legacy_exp PRIVATE rr_game_legacy rr_engine rr_compat rr_platform)
        if(RR_LEGACY_TRACE)
            target_compile_definitions(rr_legacy_exp PRIVATE RR_LEGACY_TRACE_HOOKS=1)
        endif()
        target_link_options(rr_legacy_exp PRIVATE ${RR_LEGACY_LINK_OPTIONS})
    endif()
endif()

# Parity pipeline helper (tools/parity): WASAPI process-loopback capture of PCSX2's audio only.
if(WIN32)
    add_executable(rr_loopback tools/parity/rr_loopback.cpp)
    target_link_libraries(rr_loopback PRIVATE ole32 uuid)
endif()
