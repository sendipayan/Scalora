
cmake_minimum_required(VERSION 3.20)

project(ScaloraEngine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(scalora-engine
    src/main.cpp
    src/logger.cpp
    src/utility.cpp
    src/subcommands/watch.cpp
)

target_include_directories(scalora-engine PRIVATE src)
