# 32-bit Windows (i686) cross toolchain using llvm-mingw (https://github.com/mstorsjo/llvm-mingw).
#
# Why 32-bit: the decompiled PS2 game code assumes 4-byte pointers. A 32-bit process compiles it as-is (no
# pointer-layout rewriting) and the PS2 address space can be identity-mapped natively.
#
# Usage:  cmake -S . -B build-32 -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-i686-llvm-mingw.cmake
# The toolchain is looked up in $RR_LLVM_MINGW, then ../toolchains/llvm-mingw-*-ucrt-x86_64 next to the repo.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR i686)

if(DEFINED ENV{RR_LLVM_MINGW})
    set(_rr_llvm "$ENV{RR_LLVM_MINGW}")
else()
    file(GLOB _rr_candidates "${CMAKE_CURRENT_LIST_DIR}/../../toolchains/llvm-mingw-*-ucrt-x86_64")
    list(GET _rr_candidates 0 _rr_llvm)
endif()
if(NOT EXISTS "${_rr_llvm}/bin/i686-w64-mingw32-clang.exe")
    message(FATAL_ERROR "llvm-mingw not found (set RR_LLVM_MINGW to its folder): '${_rr_llvm}'")
endif()

set(CMAKE_C_COMPILER   "${_rr_llvm}/bin/i686-w64-mingw32-clang.exe")
set(CMAKE_CXX_COMPILER "${_rr_llvm}/bin/i686-w64-mingw32-clang++.exe")
set(CMAKE_ASM_COMPILER "${_rr_llvm}/bin/i686-w64-mingw32-clang.exe")
set(CMAKE_RC_COMPILER  "${_rr_llvm}/bin/i686-w64-mingw32-windres.exe")
set(CMAKE_AR           "${_rr_llvm}/bin/llvm-ar.exe" CACHE FILEPATH "")
set(CMAKE_RANLIB       "${_rr_llvm}/bin/llvm-ranlib.exe" CACHE FILEPATH "")
set(CMAKE_FIND_ROOT_PATH "${_rr_llvm}/i686-w64-mingw32")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
