cmake_minimum_required(VERSION 3.25)
project(DeskCam LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static runtime: the DLL is loaded by a Windows service, so it must stand alone.
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)
add_compile_options(/W4 /WX /permissive- /utf-8 /EHsc)
add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=0x0A00000C)

add_library(core STATIC src/core/geometry.cpp src/core/frame_channel.cpp)
target_include_directories(core PUBLIC src)
target_link_libraries(core PUBLIC advapi32)

add_library(deskcam_source SHARED
  src/source/dll.cpp src/source/media_source.cpp src/source/media_stream.cpp src/source/exports.def)
target_link_libraries(deskcam_source PRIVATE core mfplat mfuuid mfsensorgroup ole32 windowsapp)

add_executable(core_tests tests/core_tests.cpp)
target_link_libraries(core_tests PRIVATE core)

add_executable(source_tests tests/source_tests.cpp)
target_link_libraries(source_tests PRIVATE core mfplat mf mfreadwrite mfuuid ole32 windowsapp)
add_dependencies(source_tests deskcam_source)
