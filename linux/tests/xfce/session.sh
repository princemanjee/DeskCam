#!/bin/sh
# session.sh <program> [argument...]
# Runs a program on the Xfce desktop of the image fleetcommand/linux-ubuntu, which nobody sees, as its user and as the
# image itself starts it. The desktop stays until the container is removed; the next call uses the same one.
# Only for the throwaway container of `bun run linux:desktop`.
set -eu
if [ "$(id -un)" != fleet ]; then
  mkdir -p -m 1777 /tmp/.X11-unix
  exec su -s /bin/sh fleet -c 'exec "$0" "$@"' -- "$0" "$@"
fi

export HOME=/home/fleet DISPLAY=:0 XDG_RUNTIME_DIR=/tmp/run-fleet XDG_SESSION_TYPE=x11 XDG_CURRENT_DESKTOP=XFCE LC_ALL=C.UTF-8
bus=$XDG_RUNTIME_DIR/bus
export DBUS_SESSION_BUS_ADDRESS="unix:path=$bus"
# So that programs say what is in their windows, as with a screen reader.
export QT_LINUX_ACCESSIBILITY_ALWAYS_ON=1
cd "$HOME"

within() { # seconds, process, command... : waits for the command to be true, but not after the process has ended
  tries=$(($1 * 10)) process=$2
  shift 2
  until "$@"; do
    tries=$((tries - 1))
    [ $tries -gt 0 ] && kill -0 "$process" 2> /dev/null || return 1
    sleep 0.1
  done
}
tray() {
  dbus-send --session --print-reply --dest=org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus.NameHasOwner \
    string:org.kde.StatusNotifierWatcher 2> /dev/null | grep -q 'boolean true'
}

if [ ! -S "$bus" ]; then
  mkdir -p -m 700 "$XDG_RUNTIME_DIR"
  # Large enough for a preview of 1280x720 beside the window that is shown. No port: only a socket that nobody uses.
  Xvnc :0 -geometry 2560x1440 -depth 24 -rfbport -1 -rfbunixpath "$XDG_RUNTIME_DIR/vnc" -SecurityTypes None > "$HOME/x-log" 2>&1 &
  within 20 $! test -S /tmp/.X11-unix/X0 || { echo "The X server does not start:"; cat "$HOME/x-log"; exit 1; }
  dbus-daemon --session --address="$DBUS_SESSION_BUS_ADDRESS" --fork
  pipewire > /dev/null 2>&1 &
  startxfce4 > "$HOME/xfce-log" 2>&1 &
  within 45 $! tray || { echo "Xfce's tray does not start:"; tail -n 30 "$HOME/xfce-log"; exit 1; }
  sleep 2
fi
exec "$@"
