# DeskCam for Linux: so far the shared code and its tests. Started by scripts/build-linux.ts.
cmake_minimum_required(VERSION 3.25)
project(DeskCam VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# The shared code leaves out members that have a default value.
add_compile_options(-Wall -Wextra -Wpedantic -Werror -Wno-missing-field-initializers)

cmake_path(GET CMAKE_SOURCE_DIR PARENT_PATH root)
add_subdirectory(${root}/src/core core)

add_executable(core_tests ${root}/tests/core_tests.cpp ${root}/tests/camera_format_tests.cpp)
target_link_libraries(core_tests PRIVATE core)
target_compile_definitions(core_tests PRIVATE "DESKCAM_ABOUT=\"${root}/docs/about.md\"")

add_executable(protocol_tests ${root}/tests/protocol_tests.cpp)
target_link_libraries(protocol_tests PRIVATE core)
target_compile_definitions(protocol_tests PRIVATE "DESKCAM_SAMPLES=\"${root}/tests/protocol/samples\"")
