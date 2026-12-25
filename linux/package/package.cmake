# The package: `cmake --build build --target package` makes build/deskcam_<version>_<processor>.deb.
set(id io.github.princemanjee.deskcam)
set(here ${CMAKE_CURRENT_SOURCE_DIR}/package)

add_executable(icons ${here}/icons.cpp)
target_link_libraries(icons PRIVATE Qt6::Gui)
set(pictures ${CMAKE_CURRENT_BINARY_DIR}/icon_pictures)
add_custom_command(OUTPUT ${pictures}/256.png
  COMMAND ${CMAKE_COMMAND} -E make_directory ${pictures}
  COMMAND icons ${root}/src/app/deskcam.ico ${pictures}
  DEPENDS icons ${root}/src/app/deskcam.ico)
add_custom_target(icon_files ALL DEPENDS ${pictures}/256.png)

install(TARGETS deskcam RUNTIME DESTINATION bin)
install(FILES ${here}/deskcam.conf DESTINATION lib/modprobe.d)
install(FILES ${here}/load.conf DESTINATION lib/modules-load.d RENAME deskcam.conf)
install(FILES ${here}/${id}.desktop DESTINATION share/applications)
install(FILES ${here}/copyright DESTINATION share/doc/deskcam)
foreach(size 16 32 48 256)
  install(FILES ${pictures}/${size}.png DESTINATION share/icons/hicolor/${size}x${size}/apps RENAME ${id}.png)
endforeach()

set(CPACK_GENERATOR DEB)
set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
set(CPACK_INSTALL_DEFAULT_DIRECTORY_PERMISSIONS
  OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
set(CPACK_STRIP_FILES ON)
set(CPACK_PACKAGE_NAME deskcam)
# 0.9.0-beta.1 is written 0.9.0~beta.1, which is older than 0.9.0. With the other sign it would be newer.
string(REPLACE "-" "~" CPACK_PACKAGE_VERSION ${version})
set(CPACK_PACKAGE_CONTACT "The DeskCam authors <princemanjee@users.noreply.github.com>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Shows a window, a monitor or a camera as a webcam")
set(CPACK_DEBIAN_PACKAGE_DESCRIPTION
  "Call apps see one more camera, named DeskCam. It shows what you pick: a window,\na monitor or an installed camera. Computers of the same owner can also send\ntheir picture to each other, over Tailscale.")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE https://github.com/princemanjee/DeskCam)
set(CPACK_DEBIAN_PACKAGE_SECTION video)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA ${here}/postinst ${here}/postrm)
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
# The camera module, signed by Ubuntu, for the kernel line that the computer has. The first two names bring the newest
# kernel of their line with them. Every signed module also calls itself v4l2loopback-dkms, so on an up-to-date kernel,
# which has its module, nothing more is installed. The package of that name compiles it, where there is no signed one: on
# ARM. Not v4l2loopback-modules, which only modules call themselves: on ARM, apt then installs the kernel of another
# computer to get one.
string(JOIN " | " module linux-modules-v4l2loopback-generic linux-modules-v4l2loopback-generic-hwe-26.04 v4l2loopback-dkms)
# Qt's part for Wayland is loaded by Qt itself, so the list of libraries does not have it.
set(CPACK_DEBIAN_PACKAGE_DEPENDS "libqt6waylandclient6, ${module}")
include(CPack)
