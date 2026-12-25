#!/bin/sh
# One half of a measurement, inside of session.sh, with DeskCam used by its mouse.js. It starts DeskCam anew.
#   pair.sh send <width> <seconds>       shows the busy window of this width and sends it to the other computer
#   pair.sh receive <height> <seconds>   switches Receive on, allows the other computer, and prints what the preview shows
# It says "ready" when the other half can begin, and ends DeskCam at the end. $PICTURES: a folder for pictures of the screen.
set -eu
here=$(dirname "$0")
way=$1 size=$2 seconds=$3
meter=/made/deskcam_meter
settings=$HOME/.config/DeskCam/DeskCam.conf
mouse() { gjs "$here/mouse.js" "$@"; }
finish() { pkill -x deskcam || true; [ -z "${busy-}" ] || kill "$busy" 2> /dev/null || true; }
trap finish EXIT
picture() { [ -z "${PICTURES-}" ] || import -window root "$PICTURES/linux-$way-$size.png"; }

pkill -x deskcam && sleep 1 || true
mkdir -p "$(dirname "$settings")"
rm -f "$settings"
[ "$way $size" != "receive 1080" ] || printf '[General]\nHeight=1080\n' > "$settings"
if [ "$way" = send ]; then # Before DeskCam, which is then in front of it.
  "$meter" window --width "$size" --seconds $((seconds + 40)) > /dev/null & busy=$!
  sleep 1.5
fi
gio launch /usr/share/applications/io.github.princemanjee.deskcam.desktop
mouse shown DeskCam 'No source.'

if [ "$way" = send ]; then
  mouse click DeskCam button 'Choose window or monitor...'
  mouse click DeskCam 'list item' 'DeskCam test, busy'
  mouse click DeskCam button 'Use this source'
  mouse tray 'Send to' other-computer
  echo ready
  sleep $((seconds / 2))
  gjs "$here/../gnome/tray.js" lines >&2
  picture
  sleep $((seconds - seconds / 2))
  exit
fi

mouse tray 'Receive from my machines'
# So that the preview is 1280 wide, and each square of the clock 16.
window=$(xdotool search --onlyvisible --name '^DeskCam$' | tail -n 1)
xdotool windowsize --sync "$window" 1302 900 windowmove "$window" 20 60
echo listening
tries=0
until mouse click DeskCam button Allow 2> /dev/null; do # Each looks for 5 seconds.
  tries=$((tries + 1))
  [ $tries -lt 8 ] || { echo "nobody asked to send" >&2; exit 1; }
done
sleep 0.5
place=$(mouse box DeskCam filler Preview)
# The picture is in the middle of the preview, with black above and below.
set -- $place
high=$(($3 * 9 / 16))
"$meter" watch "$1" $(($2 + ($4 - high) / 2)) "$3" "$high" "$(pgrep -x deskcam)" --seconds "$seconds" & watch=$!
sleep $((seconds / 2))
gjs "$here/../gnome/tray.js" lines >&2
picture
wait $watch
