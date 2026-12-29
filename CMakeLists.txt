cmake_minimum_required(VERSION 3.20)
project(ReUnitedServer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(ccr-universe-server
    src/server_main.cpp
    src/multiplayer.cpp
)
target_include_directories(ccr-universe-server PRIVATE src)
target_compile_definitions(ccr-universe-server PRIVATE CCR_STANDALONE_MP)
if(WIN32)
    target_compile_definitions(ccr-universe-server PRIVATE NOMINMAX)
    target_link_libraries(ccr-universe-server PRIVATE ws2_32 bcrypt)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(ccr-universe-server PRIVATE Threads::Threads)
endif()
