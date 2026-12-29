cmake_minimum_required(VERSION 3.20)
project(ReUnitedPortable LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CCR_SOURCES
    src/board.cpp
    src/touch.cpp
    src/portable_lan.cpp
)

if(ANDROID)
    list(APPEND CCR_SOURCES src/android_jni.cpp)
endif()

add_library(ccrboard SHARED ${CCR_SOURCES})
target_include_directories(ccrboard PUBLIC src)

if(WIN32)
    target_compile_definitions(ccrboard PRIVATE NOMINMAX)
    target_link_libraries(ccrboard PRIVATE ws2_32)
elseif(ANDROID)
    target_link_libraries(ccrboard PRIVATE android log)
    target_link_options(ccrboard PRIVATE "-Wl,-z,max-page-size=16384")
    set_target_properties(ccrboard PROPERTIES CXX_VISIBILITY_PRESET hidden)
endif()
