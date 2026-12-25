#!/bin/sh
# session.sh <program> [argument...]
# Runs a test with a message bus and a PipeWire of its own, so it never meets those of the desktop, and ends both.
if [ -z "$DESKCAM_TEST_SESSION" ]; then
  folder=$(mktemp -d) || exit 1
  env -u WAYLAND_DISPLAY -u DISPLAY -u PIPEWIRE_REMOTE DESKCAM_TEST_SESSION=1 HOME="$folder" \
    XDG_RUNTIME_DIR="$folder" XDG_CONFIG_HOME="$folder/config" XDG_STATE_HOME="$folder/state" \
    dbus-run-session -- "$0" "$@"
  code=$?
  rm -rf "$folder"
  exit $code
fi

pipewire > "$HOME/log" 2>&1 & pipewire=$!
wireplumber >> "$HOME/log" 2>&1 & manager=$!
tries=0
until wpctl status > /dev/null 2>&1; do
  tries=$((tries + 1))
  if [ $tries = 50 ]; then
    echo "PipeWire does not start:"
    cat "$HOME/log"
    kill $manager $pipewire
    exit 1
  fi
  sleep 0.1
done
"$@"
code=$?
[ $code = 0 ] || tail -n 20 "$HOME/log"
kill $manager $pipewire
wait
exit $code
