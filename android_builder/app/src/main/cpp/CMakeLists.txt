cmake_minimum_required(VERSION 3.22.1)
project(ccr_texconv LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)

set(ASTCENC_CLI OFF CACHE BOOL "" FORCE)
set(ASTCENC_SHAREDLIB OFF CACHE BOOL "" FORCE)
set(ASTCENC_DYNAMIC_LIBRARY OFF CACHE BOOL "" FORCE)
set(ASTCENC_DECOMPRESSOR OFF CACHE BOOL "" FORCE)
set(ASTCENC_DIAGNOSTICS OFF CACHE BOOL "" FORCE)
set(ASTCENC_ASAN OFF CACHE BOOL "" FORCE)
set(ASTCENC_UBSAN OFF CACHE BOOL "" FORCE)
set(ASTCENC_UNITTEST OFF CACHE BOOL "" FORCE)
set(ASTCENC_ISA_NEON ON CACHE BOOL "" FORCE)
set(ASTCENC_ISA_NONE OFF CACHE BOOL "" FORCE)
set(ASTCENC_ISA_AVX2 OFF CACHE BOOL "" FORCE)
set(ASTCENC_ISA_SSE41 OFF CACHE BOOL "" FORCE)
set(ASTCENC_ISA_SSE2 OFF CACHE BOOL "" FORCE)
set(ASTCENC_ISA_SVE_256 OFF CACHE BOOL "" FORCE)
set(ASTCENC_ISA_SVE_128 OFF CACHE BOOL "" FORCE)
set(ASTCENC_NATIVE_BUILD OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    astcenc
    URL https://github.com/ARM-software/astc-encoder/archive/refs/tags/5.2.0.tar.gz
    URL_HASH SHA256=1680d440b765c3809490b6b49664a2ba0798624629615da4ff834401c0f1fe23
)
FetchContent_MakeAvailable(astcenc)

add_library(ccr_texconv SHARED
    pvrtc_decode.cpp
    texconv.cpp
)

target_compile_options(ccr_texconv PRIVATE -O3 -fvisibility=hidden)
target_include_directories(ccr_texconv PRIVATE ${astcenc_SOURCE_DIR}/Source)
target_link_libraries(ccr_texconv PRIVATE astcenc-neon-static log)
target_link_options(ccr_texconv PRIVATE -Wl,-z,max-page-size=16384)
