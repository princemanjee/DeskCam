#!/bin/sh
# session.sh <program> [argument...]
# Runs a test with a message bus and a PipeWire of its own, so it never meets those of the desktop, and ends both.
if [ -z "$DESKCAM_TEST_SESSION" ]; then
  folder=$(mktemp -d) || exit 1
  # PipeWire asks the desktop for a higher priority, unless the user is root. In a test that makes up the desktop, the
  # same thread would have to answer that waits for PipeWire, and each time it takes 25 seconds until PipeWire gives up.
  mkdir -p "$folder/config/pipewire/client.conf.d"
  echo 'context.properties = { module.rt = false }' > "$folder/config/pipewire/client.conf.d/test.conf"
  env -u WAYLAND_DISPLAY -u DISPLAY -u PIPEWIRE_REMOTE DESKCAM_TEST_SESSION=1 HOME="$folder" \
    LC_ALL=C.UTF-8 XDG_RUNTIME_DIR="$folder" XDG_CONFIG_HOME="$folder/config" XDG_STATE_HOME="$folder/state" \
    dbus-run-session -- "$0" "$@"
  code=$?
  rm -rf "$folder"
  exit $code
fi

pipewire=
manager=
finish() {
  kill $manager $pipewire 2> /dev/null
  wait
  exit "$1"
}

# Each must be ready before the next one starts, or it gives up.
wait_for() {
  tries=0
  until pw-dump 2> /dev/null | grep -q "$1"; do
    tries=$((tries + 1))
    if [ $tries = 300 ]; then
      echo "PipeWire does not start:"
      cat "$HOME/log"
      finish 1
    fi
    sleep 0.1
  done
}

pipewire > "$HOME/log" 2>&1 & pipewire=$!
wait_for '"core.name"'
wireplumber >> "$HOME/log" 2>&1 & manager=$!
wait_for '"session.services"' # It says so when it is done with starting.

"$@"
code=$?
[ $code = 0 ] || tail -n 20 "$HOME/log"
finish $code
