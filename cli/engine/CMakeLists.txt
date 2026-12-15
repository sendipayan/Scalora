
cmake_minimum_required(VERSION 3.20)

project(Scalora LANGUAGES CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/../binaries")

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
    src/logger.cpp
    src/utility.cpp
)

target_include_directories(scalora_core PUBLIC src)

if(MSVC)
    target_compile_options(scalora_core PRIVATE /W4)
else()
    target_compile_options(scalora_core PRIVATE -Wall -Wextra)
endif()

add_executable(scalora-engine
    src/main.cpp
    src/subcommands/watch.cpp
    src/subcommands/hit.cpp
)

target_link_libraries(scalora-engine
    PRIVATE
    scalora_core
)

if(WIN32)
    target_link_libraries(scalora_core PRIVATE iphlpapi psapi ws2_32)
endif()

if(MSVC)
    target_compile_options(scalora-engine PRIVATE /W4)
else()
    target_compile_options(scalora-engine PRIVATE -Wall -Wextra)
endif()
