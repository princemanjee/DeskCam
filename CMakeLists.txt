cmake_minimum_required(VERSION 3.25)

# The version is written in package.json only, for all three apps. CMake itself takes only the numbers of it.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS package.json)
file(READ package.json package)
string(JSON version GET "${package}" version)
string(REGEX MATCH "^[0-9]+\\.[0-9]+\\.[0-9]+" version_numbers "${version}")
project(DeskCam VERSION ${version_numbers} LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static runtime: the DLL is loaded by a Windows service, so it must stand alone.
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)
add_compile_options(/W4 /WX /permissive- /utf-8 /EHsc)
add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=0x0A00000C)

add_subdirectory(src/core)

add_library(deskcam_source SHARED
  src/source/dll.cpp src/source/media_source.cpp src/source/media_stream.cpp src/source/exports.def)
target_link_libraries(deskcam_source PRIVATE core mfplat mfuuid mfsensorgroup ole32 windowsapp)

# The same source gives the same DLL, byte for byte, in any folder. DeskCam compares its
# DLL with the installed one, so a rebuild without changes does not ask for setup again.
cmake_path(NATIVE_PATH CMAKE_SOURCE_DIR source_dir)
foreach(target core deskcam_source)
  target_compile_options(${target} PRIVATE /Brepro "/d1trimfile:${source_dir}\\")
endforeach()
target_link_options(deskcam_source PRIVATE /Brepro /INCREMENTAL:NO /DEBUG:NONE)

# Everything between two machines, for the app and its tests.
add_library(feed STATIC src/app/receiver.cpp src/app/feed_sender.cpp src/app/h264_decoder.cpp src/app/h264_encoder.cpp
  src/app/machines.cpp src/app/tailscale.cpp)
target_link_libraries(feed PUBLIC core mfplat mfuuid wmcodecdspuuid strmiids ws2_32 iphlpapi shell32 ole32 windowsapp)

configure_file(src/app/version.h.in version.h @ONLY)
add_executable(DeskCam WIN32
  src/app/main.cpp src/app/picker.cpp src/app/engine.cpp src/app/live_picture.cpp src/app/capture.cpp src/app/sources.cpp
  src/app/camera.cpp src/app/cameras.cpp src/app/camera_capture.cpp
  src/app/title_bar.cpp src/app/virtual_camera.cpp src/app/setup.cpp src/app/question.cpp src/app/about.cpp
  src/app/app.rc src/app/app.manifest)
target_include_directories(DeskCam PRIVATE ${CMAKE_BINARY_DIR})
# Or the program names the folder it was built in.
target_link_options(DeskCam PRIVATE /PDBALTPATH:%_PDB%)
foreach(target feed DeskCam)
  target_compile_options(${target} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/d1trimfile:${source_dir}\\>")
endforeach()
target_link_libraries(DeskCam PRIVATE
  feed comctl32 uxtheme mfplat mf mfreadwrite mfsensorgroup mfuuid d3d11 dxgi dwmapi shell32 user32 gdi32 ole32 windowsapp)
add_dependencies(DeskCam deskcam_source)

add_executable(core_tests tests/core_tests.cpp tests/camera_format_tests.cpp tests/core_windows_tests.cpp)
target_link_libraries(core_tests PRIVATE core)
target_compile_definitions(core_tests PRIVATE "DESKCAM_ABOUT=\"${CMAKE_SOURCE_DIR}/docs/about.md\"")

add_executable(camera_tests tests/camera_tests.cpp src/app/camera.cpp)
target_link_libraries(camera_tests PRIVATE core ole32 windowsapp)

add_executable(protocol_tests tests/protocol_tests.cpp)
target_link_libraries(protocol_tests PRIVATE core)
target_compile_definitions(protocol_tests PRIVATE "DESKCAM_SAMPLES=\"${CMAKE_SOURCE_DIR}/tests/protocol/samples\"")

add_library(sender STATIC tests/sender.cpp)
target_include_directories(sender PUBLIC tests)
target_link_libraries(sender PUBLIC feed)

# Also what `DeskCam.exe --test-copy` asks in place of Tailscale.
add_executable(deskcam_test_sender tests/test_sender.cpp)
target_link_libraries(deskcam_test_sender PRIVATE sender)
add_dependencies(DeskCam deskcam_test_sender)

add_executable(receiver_tests tests/receiver_tests.cpp)
target_link_libraries(receiver_tests PRIVATE sender)
target_compile_definitions(receiver_tests PRIVATE "DESKCAM_SAMPLES=\"${CMAKE_SOURCE_DIR}/tests/protocol/samples\"")
add_dependencies(receiver_tests deskcam_test_sender)

add_executable(sender_tests tests/sender_tests.cpp)
target_link_libraries(sender_tests PRIVATE sender)
target_compile_definitions(sender_tests PRIVATE "DESKCAM_SAMPLES=\"${CMAKE_SOURCE_DIR}/tests/protocol/samples\"")

add_executable(capture_tests tests/capture_tests.cpp
  src/app/capture.cpp src/app/sources.cpp src/app/camera.cpp src/app/cameras.cpp src/app/title_bar.cpp src/app/app.manifest)
target_link_libraries(capture_tests PRIVATE core mfplat mf mfreadwrite mfuuid d3d11 dxgi dwmapi user32 gdi32 ole32 windowsapp)
target_include_directories(capture_tests PRIVATE tests)

add_executable(e2e_tests tests/e2e_tests.cpp src/app/app.manifest)
target_include_directories(e2e_tests PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries(e2e_tests PRIVATE sender mfplat mf mfreadwrite mfsensorgroup mfuuid dwmapi user32 gdi32 ole32 windowsapp)
target_compile_definitions(e2e_tests PRIVATE "DESKCAM_SAMPLES=\"${CMAKE_SOURCE_DIR}/tests/protocol/samples\"")
add_dependencies(e2e_tests DeskCam)

# For `bun run measure`; not a test.
add_executable(deskcam_meter tests/meter.cpp src/app/virtual_camera.cpp src/app/app.manifest)
target_link_libraries(deskcam_meter PRIVATE core mfplat mf mfreadwrite mfuuid mfsensorgroup dwmapi user32 gdi32 ole32 windowsapp)
add_dependencies(deskcam_meter DeskCam)

# The same without a window, for a PC that somebody is using; not a test either.
add_executable(deskcam_unseen tests/unseen.cpp)
target_include_directories(deskcam_unseen PRIVATE tests)
target_link_libraries(deskcam_unseen PRIVATE feed dwmapi user32 gdi32 advapi32)

add_executable(source_tests tests/source_tests.cpp)
target_link_libraries(source_tests PRIVATE core mfplat mf mfreadwrite mfuuid ole32 windowsapp)
add_dependencies(source_tests deskcam_source)
