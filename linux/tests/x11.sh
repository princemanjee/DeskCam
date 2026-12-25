#!/bin/sh
# x11.sh <on|off> <program> [argument...]
# Runs a test on an X server that shows nothing anywhere, with the window manager of Xfce, and ends both. The first word
# is whether that also puts the windows together itself (its compositor), which changes how the X server keeps them.
# Needs a message bus: in the container, start it by session.sh.
compositor=$1
shift
folder=$(mktemp -d) || exit 1
number="$folder/display"
Xvfb -displayfd 3 -screen 0 1600x1000x24 -nolisten tcp 3> "$number" > "$folder/x-log" 2>&1 & server=$!
manager=
finish() {
  kill $manager $server 2> /dev/null
  wait $manager $server 2> /dev/null
  rm -rf "$folder"
  exit "$1"
}

tries=0
until [ -s "$number" ]; do
  tries=$((tries + 1))
  if [ $tries = 100 ]; then
    echo "The X server does not start:"
    cat "$folder/x-log"
    finish 1
  fi
  sleep 0.1
done
export DISPLAY=":$(cat "$number")" XDG_SESSION_TYPE=x11 XDG_CURRENT_DESKTOP=XFCE DESKCAM_COMPOSITOR="$compositor"
# The tests wait until it is there.
xfwm4 --compositor="$compositor" --vblank=off > "$folder/manager-log" 2>&1 & manager=$!

"$@"
code=$?
[ $code = 0 ] || tail -n 20 "$folder/manager-log"
finish $code
