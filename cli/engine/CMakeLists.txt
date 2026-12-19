
cmake_minimum_required(VERSION 3.20)

project(Scalora LANGUAGES CXX)

find_package(Threads REQUIRED)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/../binaries")
# Multi-config generators (such as Visual Studio) otherwise append Debug/Release.
foreach(config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${config} "${CMAKE_SOURCE_DIR}/../binaries")
endforeach()

if(WIN32)
    set(WINDOW_SOURCE src/helpers/window_windows.cpp)
    set(PROC_SOURCE src/helpers/proc_windows.cpp)
else()
    set(WINDOW_SOURCE src/helpers/window.cpp)
    set(PROC_SOURCE src/helpers/proc.cpp)
endif()

add_library(scalora_core
    ${PROC_SOURCE}
    ${WINDOW_SOURCE}
    src/helpers/exit.cpp
    src/helpers/http_client.cpp
    src/helpers/request_spec.cpp
    src/logger.cpp
    src/utility.cpp
)

target_include_directories(scalora_core PUBLIC src)

if(MSVC)
    target_compile_options(scalora_core PRIVATE /W4 /utf-8)
else()
    target_compile_options(scalora_core PRIVATE -Wall -Wextra)
endif()

target_link_libraries(scalora_core PUBLIC Threads::Threads)

add_executable(scalora-engine
    src/main.cpp
    src/helpers/config_loader.cpp
    src/subcommands/watch.cpp
    src/subcommands/hit.cpp
    src/subcommands/hit_engine.cpp
    src/subcommands/analyze.cpp
)

target_link_libraries(scalora-engine
    PRIVATE
    scalora_core
)

target_include_directories(scalora-engine PRIVATE
    "${CMAKE_SOURCE_DIR}/../../third_party"
)

if(WIN32)
    target_compile_definitions(scalora_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(scalora_core PRIVATE iphlpapi psapi ws2_32)
endif()

if(MSVC)
    target_compile_options(scalora-engine PRIVATE /W4 /utf-8)
else()
    target_compile_options(scalora-engine PRIVATE -Wall -Wextra)
endif()
