#!/bin/bash
# installed.sh install <deskcam.deb> | use | remove
# The package as a user has it, on a computer that may be changed: only for the virtual machines of
# `bun run linux:e2e` and `bun run linux:package --try`. `use` works right after `install`, and again after a restart.
# The user must be allowed to use sudo and cameras.
set -eu
settings=~/.config/DeskCam/DeskCam.conf
log=$(mktemp)
trap 'rm -f "$log"' EXIT

fail() { echo "FAIL  $1"; [ -z "${2-}" ] || echo "$2"; exit 1; }
ok() { echo "ok    $1"; }
within() { # seconds, command...
  local end=$((SECONDS + $1)); shift
  until "$@"; do [ $SECONDS -lt $end ] || return 1; sleep 0.2; done
}
camera() { # The path of the camera that is named DeskCam, or nothing.
  local name
  for name in /sys/class/video4linux/*/name; do
    if [ -e "$name" ] && [ "$(cat "$name")" = DeskCam ]; then echo "/dev/$(basename "$(dirname "$name")")"; return; fi
  done
}
# What a call app looks for in its list: something that gives pictures, and does not also take them.
listed() {
  local can
  can=$(v4l2-ctl --device "$(camera)" --info 2> /dev/null | sed -n '/Device Caps/,$p')
  grep -q 'Video Capture' <<< "$can" && ! grep -q 'Video Output' <<< "$can"
}
unlisted() { ! listed; }

case $1 in
install)
  [ ! -e /usr/bin/deskcam ] && [ -z "$(camera)" ] && [ ! -e /sys/module/v4l2loopback ] || fail "this computer had DeskCam or its camera before"
  kernels=$(ls /lib/modules)
  # The one command of the user, with only a "yes" to its question.
  sudo DEBIAN_FRONTEND=noninteractive apt-get install -y "$2" > "$log" 2>&1 || fail "apt install" "$(tail -n 30 "$log")"
  ok "apt install $2"
  grep '^DeskCam: ' "$log" || true
  [ "$(dpkg-query --show --showformat='${Status}' deskcam)" = "install ok installed" ] || fail "the package is not all there"
  # A newer one of the same kind may come with the module, but not one that is made for other computers.
  others=$(ls /lib/modules | grep -v -- "-$(uname -r | sed 's/.*-//')\$" || true)
  [ -z "$others" ] || fail "it brought another kind of kernel" "$others"
  echo "      kernel $(uname -r); kernels before: $(xargs <<< "$kernels"); now: $(ls /lib/modules | xargs)"
  ;;
use)
  [ -n "$(camera)" ] || fail "there is no camera" "$(sudo modprobe v4l2loopback 2>&1 || true)"
  [ "$(camera)" = /dev/video60 ] || fail "the camera is $(camera)"
  ok "the camera is there: $(camera), kernel $(uname -r), module $(cat /sys/module/v4l2loopback/version), signed by $(modinfo -F signer v4l2loopback)"
  # The desktop gives it to whoever is logged in.
  udevadm info --query=property --property=CURRENT_TAGS --value "$(camera)" | grep -q :uaccess: || fail "the desktop's user would not get the camera"
  ok "the user of a desktop gets it"
  command -v v4l2-ctl > /dev/null || sudo DEBIAN_FRONTEND=noninteractive apt-get install -y v4l-utils > "$log" 2>&1 || fail "v4l-utils" "$(cat "$log")"
  unlisted || fail "it is a camera without DeskCam"

  # Without a screen: Qt then draws into nothing.
  export QT_QPA_PLATFORM=offscreen
  dbus-run-session -- /usr/bin/deskcam > "$log" 2>&1 &
  within 30 listed || fail "DeskCam is not in the list of cameras" "$(cat "$log")"
  ok "DeskCam runs, and call apps list its camera"
  # Another program reads 90 pictures. At 30 a second that is 3 seconds.
  pictures=$(mktemp)
  start=$(date +%s%N)
  timeout 30 v4l2-ctl --device "$(camera)" --stream-mmap --stream-count=90 --stream-to="$pictures" > /dev/null 2>&1 || fail "no pictures"
  took=$((($(date +%s%N) - start) / 1000000))
  size=$(stat -c %s "$pictures")
  [ "$size" = $((1280 * 720 * 3 / 2 * 90)) ] || fail "90 pictures of 1280x720 are not $size bytes"
  # Black, because nothing was picked: 16 for the brightness of every pixel, 128 for the colours.
  [ "$(tail -c $((1280 * 720 * 3 / 2)) "$pictures" | head -c $((1280 * 720)) | tr -d '\020' | wc -c)" = 0 ] || fail "the last picture is not black"
  [ "$(tail -c $((1280 * 720 / 2)) "$pictures" | tr -d '\200' | wc -c)" = 0 ] || fail "the last picture has a colour"
  rm "$pictures"
  ok "another program reads 90 whole pictures, black as nothing is picked, in $took ms"
  pkill -x deskcam
  within 10 unlisted || fail "DeskCam has ended, and its camera is still listed"
  wait || true
  ok "it ends, and the list has no camera any more"
  ;;
remove)
  mkdir -p "$(dirname "$settings")"
  [ -e "$settings" ] || printf '[General]\nHeight=1080\n' > "$settings"
  before=$(cat "$settings")
  sudo DEBIAN_FRONTEND=noninteractive apt-get remove -y deskcam > "$log" 2>&1 || fail "apt remove" "$(tail -n 30 "$log")"
  left=$(ls -d /usr/bin/deskcam /usr/lib/modprobe.d/deskcam.conf /usr/lib/modules-load.d/deskcam.conf /usr/share/doc/deskcam \
    /usr/share/applications/io.github.princemanjee.deskcam.desktop 2> /dev/null || true)
  left+=$(find /usr/share/icons -name 'io.github.princemanjee.deskcam*')
  [ -z "$left" ] || fail "still there" "$left"
  ok "apt remove, and no file is left"
  [ ! -e /sys/module/v4l2loopback ] || fail "the camera module is still loaded"
  ok "the camera is gone, without a restart"
  [ "$(cat "$settings")" = "$before" ] || fail "the settings are not as they were"
  ok "the settings stay"
  ;;
*) exit 2 ;;
esac
