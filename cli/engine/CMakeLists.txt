
cmake_minimum_required(VERSION 3.20)

project(Scalora LANGUAGES CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(scalora_core
    src/helpers/proc.cpp
    src/helpers/window.cpp
    src/helpers/exit.cpp
    src/logger.cpp
    src/utility.cpp
)

target_include_directories(scalora_core PUBLIC src)

target_compile_options(scalora_core PRIVATE -Wall -Wextra)

add_executable(scalora-engine
    src/main.cpp
    src/subcommands/watch.cpp
)

target_link_libraries(scalora-engine
    PRIVATE
    scalora_core
)

target_compile_options(scalora-engine PRIVATE -Wall -Wextra)
