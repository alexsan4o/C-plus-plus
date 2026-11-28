cmake_minimum_required(VERSION 4.3)
project(brootForce LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_SYSTEM_NAME Windows)

add_executable(bf main.cpp
        brootWithBase.cpp
        brootWithBase.h
        brootWithRandPass.cpp
        brootWithRandPass.h
        brootForceWithMask.cpp
        brootForceWithMask.h
        brootMDBFile.cpp
        brootMDBFile.h
)

target_compile_definitions(bf PRIVATE
        _WIN32_WINNT=0x0502
        WINVER=0x0502
        UNICODE
        _UNICODE
)

target_link_libraries(bf PRIVATE -static)