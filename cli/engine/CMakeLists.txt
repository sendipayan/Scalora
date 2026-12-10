
cmake_minimum_required(VERSION 3.20)

project(ScaloraEngine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(CLI11 REQUIRED)

add_executable(scalora-engine
    src/main.cpp
)

target_include_directories(scalora-engine PRIVATE src)

target_link_libraries(scalora-engine PRIVATE CLI11::CLI11)
