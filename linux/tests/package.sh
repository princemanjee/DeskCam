#!/bin/bash
# package.sh <folder with deskcam_*.deb> <package.json>
# What is in the package, and what it asks for. Installs nothing.
set -eu -o pipefail
package_json=$(realpath "$2")
deb=$(ls "$(realpath "$1")"/deskcam_*.deb)
[ "$(wc -l <<< "$deb")" = 1 ] || { echo "more than one package in $1"; exit 1; }
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir "$work/files" "$work/control"
# With cpio, because the tar of dpkg-deb does not work where a Mac runs programs for x86-64.
dpkg-deb --fsys-tarfile "$deb" | (cd "$work/files" && cpio --quiet -idm -H ustar)
dpkg-deb --ctrl-tarfile "$deb" | (cd "$work/control" && cpio --quiet -idm -H ustar)
cd "$work/files"
failed=0

expect() { # what, got, want
  if [ "$2" = "$3" ]; then echo "ok    $1"; return; fi
  printf 'FAIL  %s\n--- got\n%s\n--- want\n%s\n' "$1" "$2" "$3"
  failed=1
}
has() { # what, text, the part that must be in it
  case $2 in *"$3"*) echo "ok    $1" ;; *) printf 'FAIL  %s: no "%s" in\n%s\n' "$1" "$3" "$2"; failed=1 ;; esac
}
field() { dpkg-deb --field "$deb" "$1"; }

id=io.github.princemanjee.deskcam
expect "the files, and no others" "$(find . -type f | sort)" "./usr/bin/deskcam
./usr/lib/modprobe.d/deskcam.conf
./usr/lib/modules-load.d/deskcam.conf
./usr/share/applications/$id.desktop
./usr/share/doc/deskcam/copyright
./usr/share/icons/hicolor/16x16/apps/$id.png
./usr/share/icons/hicolor/256x256/apps/$id.png
./usr/share/icons/hicolor/32x32/apps/$id.png
./usr/share/icons/hicolor/48x48/apps/$id.png"
expect "only the program can be run" "$(find . -type f -perm /111)" ./usr/bin/deskcam
expect "all can be read by everybody, and written by root only" \
  "$(dpkg-deb --contents "$deb" | awk '{ print $1, $2 }' | sort -u)" "$(printf '%s\n' '-rw-r--r-- root/root' '-rwxr-xr-x root/root' 'drwxr-xr-x root/root' | sort)"

expect "its name" "$(field Package)" deskcam
expect "its processor" "$(field Architecture)" "$(dpkg --print-architecture)"
version=$(sed -n 's/^ *"version": "\(.*\)".*/\1/p' "$package_json")
expect "its version" "$(field Version)" "${version/-/\~}"
# A beta must be older than what comes after it, or nobody gets the update.
dpkg --compare-versions "$(field Version)" le "${version%%-*}" || { echo "FAIL  $(field Version) is newer than ${version%%-*}"; failed=1; }

depends=$(field Depends)
# The camera module, for either kernel line. An up-to-date kernel brings its own, which has the third name too.
has "it asks for the camera module" "$depends" "linux-modules-v4l2loopback-generic | linux-modules-v4l2loopback-generic-hwe-26.04 | v4l2loopback-dkms,"
# The program loads this one by itself, so that no list of its libraries has it. Without it there is no window on Wayland.
has "it asks for Qt's part for Wayland" "$depends" libqt6waylandclient6
for library in libqt6widgets6 libqt6dbus6 libpipewire-0.3-0 libopenh264-8 libyuv0 libxcb-composite0; do
  has "it asks for $library" "$depends" "$library"
done

expect "the camera's options" "$(grep -v '^#' usr/lib/modprobe.d/deskcam.conf)" \
  "options v4l2loopback devices=1 video_nr=60 exclusive_caps=1 card_label=DeskCam"
expect "the module that is loaded at the start" "$(grep -v '^#' usr/lib/modules-load.d/deskcam.conf)" v4l2loopback
expect "the scripts" "$(cd ../control && find . -type f ! -name control ! -name md5sums | sort)" "./postinst
./postrm"
for script in postinst postrm; do
  sh -n "../control/$script"
  expect "$script can be run" "$(stat -c %a "../control/$script")" 755
done

entry=usr/share/applications/$id.desktop
expect "nothing is wrong with the desktop file" "$(desktop-file-validate "$entry" 2>&1)" ""
expect "it starts the program" "$(sed -n 's/^Exec=//p' "$entry")" /usr/bin/deskcam
expect "and has the icon" "$(sed -n 's/^Icon=//p' "$entry")" "$id"
for size in 16 32 48 256; do
  # A PNG has its width and height in bytes 17 to 24.
  expect "the icon of $size" "$(od -An -tu1 -j16 -N8 "usr/share/icons/hicolor/${size}x$size/apps/$id.png" | awk '{ print $3 * 256 + $4, $7 * 256 + $8 }')" "$size $size"
done

notices=$(cat usr/share/doc/deskcam/copyright)
for name in "Qt 6" PipeWire libxcb libyuv OpenH264 v4l2loopback "The DeskCam authors" "Permission is hereby granted"; do
  has "the notices name $name" "$notices" "$name"
done

expect "no symbols for finding faults" "$(readelf --sections --wide usr/bin/deskcam | grep -c '\.debug_info')" 0
# Whose computer it was built on is nobody's business.
expect "no path of the computer that built it" "$(strings -a usr/bin/deskcam | grep -E '^/(home|Users|root|deskcam|build|source|tmp)/' || true)" ""
expect "none of the test programs" "$(find . -name '*test*')" ""
exit $failed
