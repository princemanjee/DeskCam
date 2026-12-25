# DeskCam for Linux and its tests. Started by scripts/build-linux.ts.
cmake_minimum_required(VERSION 3.25)
project(DeskCam LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# The shared code leaves out members that have a default value.
add_compile_options(-Wall -Wextra -Wpedantic -Werror -Wno-missing-field-initializers)

cmake_path(GET CMAKE_SOURCE_DIR PARENT_PATH root)
add_subdirectory(${root}/src/core core)

# Ubuntu's libyuv comes without a file for pkg-config.
find_library(YUV yuv REQUIRED)

add_executable(core_tests ${root}/tests/core_tests.cpp ${root}/tests/camera_format_tests.cpp)
target_link_libraries(core_tests PRIVATE core)
target_compile_definitions(core_tests PRIVATE "DESKCAM_ABOUT=\"${root}/docs/about.md\"")

add_executable(protocol_tests ${root}/tests/protocol_tests.cpp)
target_link_libraries(protocol_tests PRIVATE core)
target_compile_definitions(protocol_tests PRIVATE "DESKCAM_SAMPLES=\"${root}/tests/protocol/samples\"")

# With the sanitizers, so that a read or write outside of a picture ends the test.
add_executable(composer_tests tests/composer_tests.cpp src/composer.cpp)
target_include_directories(composer_tests PRIVATE src)
target_link_libraries(composer_tests PRIVATE core ${YUV})
target_compile_options(composer_tests PRIVATE -fsanitize=address,undefined)
target_link_options(composer_tests PRIVATE -fsanitize=address,undefined)

add_executable(shadow_tests tests/shadow_tests.cpp src/shadow.cpp)
target_include_directories(shadow_tests PRIVATE src)
target_link_libraries(shadow_tests PRIVATE core)
target_compile_options(shadow_tests PRIVATE -fsanitize=address,undefined)
target_link_options(shadow_tests PRIVATE -fsanitize=address,undefined)

add_executable(camera_picture_tests tests/camera_picture_tests.cpp src/camera_picture.cpp)
target_include_directories(camera_picture_tests PRIVATE src)
target_link_libraries(camera_picture_tests PRIVATE core ${YUV} jpeg)
target_compile_options(camera_picture_tests PRIVATE -fsanitize=address,undefined)
target_link_options(camera_picture_tests PRIVATE -fsanitize=address,undefined)

# The windows and monitors of a Wayland desktop, and the pictures of a camera.
find_package(PkgConfig REQUIRED)
pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)
find_package(Qt6 REQUIRED COMPONENTS Core DBus Gui Widgets)
add_library(screen STATIC src/screen.h src/shadow.cpp src/camera_picture.cpp src/pw_stream.cpp src/portal.cpp src/screen_source.cpp)
set_target_properties(screen PROPERTIES AUTOMOC ON)
target_include_directories(screen PUBLIC src)
target_link_libraries(screen PUBLIC core ${YUV} PkgConfig::PIPEWIRE Qt6::Core Qt6::DBus)

# These need a message bus and a running PipeWire, which tests/session.sh starts for them.
add_library(made_up_desktop STATIC tests/made_up_screen.cpp tests/made_up_portal.cpp)
target_link_libraries(made_up_desktop PUBLIC screen)
add_executable(pw_stream_tests tests/pw_stream_tests.cpp)
target_link_libraries(pw_stream_tests PRIVATE made_up_desktop)
add_executable(portal_tests tests/portal_tests.cpp)
target_link_libraries(portal_tests PRIVATE made_up_desktop)

# The windows and monitors of an X11 desktop.
pkg_check_modules(XCB REQUIRED IMPORTED_TARGET xcb xcb-composite xcb-randr xcb-shape xcb-shm xcb-xfixes)
add_library(x11 STATIC src/x11_capture.cpp)
set_target_properties(x11 PROPERTIES AUTOMOC ON)
target_include_directories(x11 PUBLIC src)
target_link_libraries(x11 PUBLIC core PkgConfig::XCB Qt6::Core)

# These need an X server and a window manager, which tests/x11.sh starts for them.
add_executable(x11_tests tests/x11_tests.cpp)
target_link_libraries(x11_tests PRIVATE x11)

add_library(camera STATIC src/composer.cpp src/loopback.cpp)
target_include_directories(camera PUBLIC src)
target_link_libraries(camera PUBLIC core ${YUV})

add_executable(device_tests tests/device_tests.cpp)
target_link_libraries(device_tests PRIVATE camera)

add_library(installed STATIC src/cameras.cpp src/camera_source.cpp)
set_target_properties(installed PROPERTIES AUTOMOC ON)
target_link_libraries(installed PUBLIC camera screen)
add_executable(camera_source_tests tests/camera_source_tests.cpp tests/made_up_webcam.cpp)
target_link_libraries(camera_source_tests PRIVATE installed jpeg)

add_library(engine STATIC src/engine.cpp)
target_link_libraries(engine PUBLIC camera screen)
add_executable(engine_tests tests/engine_tests.cpp)
target_link_libraries(engine_tests PRIVATE engine)

# Everything between two machines.
pkg_check_modules(OPENH264 REQUIRED IMPORTED_TARGET openh264)
add_library(feed STATIC src/h264.cpp src/machines.cpp src/receiver.cpp src/sender.cpp src/tailscale.cpp)
target_link_libraries(feed PUBLIC engine PkgConfig::OPENH264 Qt6::Core)

add_library(sender STATIC tests/sender.cpp)
target_link_libraries(sender PUBLIC core PkgConfig::OPENH264)

# Also what `deskcam --test-copy` asks in place of Tailscale.
add_executable(deskcam_test_sender tests/test_sender.cpp)
target_link_libraries(deskcam_test_sender PRIVATE sender)

add_executable(receiver_tests tests/receiver_tests.cpp)
target_link_libraries(receiver_tests PRIVATE feed sender)
target_compile_definitions(receiver_tests PRIVATE "DESKCAM_SAMPLES=\"${root}/tests/protocol/samples\""
  "DESKCAM_RECORDINGS=\"${CMAKE_CURRENT_SOURCE_DIR}/tests/recordings\""
  "DESKCAM_TEST_SENDER=\"$<TARGET_FILE:deskcam_test_sender>\"")
add_dependencies(receiver_tests deskcam_test_sender)

add_executable(sender_tests tests/sender_tests.cpp)
target_link_libraries(sender_tests PRIVATE feed sender)
target_compile_definitions(sender_tests PRIVATE "DESKCAM_SAMPLES=\"${root}/tests/protocol/samples\"")

# This one makes a part of the network slow, which needs root: `bun run linux:check` runs it, in its container.
add_executable(slow_way_tests tests/slow_way_tests.cpp)
target_link_libraries(slow_way_tests PRIVATE feed Qt6::Gui)

# The app itself. Its version is written in package.json only, as for the other two.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${root}/package.json)
file(READ ${root}/package.json package)
string(JSON version GET "${package}" version)
add_library(app STATIC src/menu.cpp src/camera_menu.cpp src/receiving.cpp src/sending.cpp src/sleep.cpp src/x11_screen.cpp)
set_target_properties(app PROPERTIES AUTOMOC ON)
qt_add_resources(app deskcam BASE ${root}/src/app FILES ${root}/src/app/deskcam.ico ${root}/src/app/sending.ico)
target_compile_definitions(app PUBLIC "DESKCAM_VERSION=\"${version}\"")
target_link_libraries(app PUBLIC feed installed x11 Qt6::Widgets)
add_executable(deskcam src/main.cpp)
target_link_libraries(deskcam PRIVATE app)
# What the test copy asks in place of Tailscale.
add_dependencies(deskcam deskcam_test_sender)

add_executable(x11_app_tests tests/x11_app_tests.cpp tests/made_up_webcam.cpp)
target_link_libraries(x11_app_tests PRIVATE app jpeg)

add_executable(app_tests tests/app_tests.cpp tests/made_up_webcam.cpp)
target_link_libraries(app_tests PRIVATE app made_up_desktop sender jpeg)
target_compile_definitions(app_tests PRIVATE "DESKCAM_ABOUT=\"${root}/docs/about.md\""
  "DESKCAM_PACKAGE=\"${root}/package.json\"" "DESKCAM=\"$<TARGET_FILE:deskcam>\"")
add_dependencies(app_tests deskcam)

# These need camera devices, and the first two GNOME, so `bun run linux:e2e` runs them, in a virtual machine.
add_executable(desktop_tests tests/desktop_tests.cpp)
target_link_libraries(desktop_tests PRIVATE camera PkgConfig::XCB Qt6::Core Qt6::DBus)
target_compile_definitions(desktop_tests PRIVATE "DESKCAM_SAMPLES=\"${root}/tests/protocol/samples\"")
add_dependencies(desktop_tests deskcam)

# These need Xfce and the installed package, so `bun run linux:desktop` runs them, in a container that has both.
add_executable(xfce_tests tests/xfce_tests.cpp)
target_link_libraries(xfce_tests PRIVATE camera screen PkgConfig::XCB)
add_executable(deskcam_meter tests/meter.cpp)
target_link_libraries(deskcam_meter PRIVATE PkgConfig::XCB Qt6::Widgets)

add_executable(gnome_tests tests/gnome_tests.cpp)
target_link_libraries(gnome_tests PRIVATE camera screen)

add_executable(webcam_tests tests/webcam_tests.cpp)
target_link_libraries(webcam_tests PRIVATE installed)
add_library(usual_controls MODULE tests/usual_controls.cpp)
target_link_libraries(usual_controls PRIVATE ${CMAKE_DL_LIBS})
add_dependencies(webcam_tests usual_controls)

add_executable(camera_tool tests/camera_tool.cpp)
target_link_libraries(camera_tool PRIVATE camera)

add_executable(loopback_tests tests/loopback_tests.cpp)
target_link_libraries(loopback_tests PRIVATE camera)
target_compile_definitions(loopback_tests PRIVATE "CAMERA_TOOL=\"$<TARGET_FILE:camera_tool>\"")
add_dependencies(loopback_tests camera_tool)

include(package/package.cmake)
