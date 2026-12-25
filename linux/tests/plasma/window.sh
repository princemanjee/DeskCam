#!/bin/sh
# window.sh <title> <what>
# Does something with the window of this title, as Plasma's window manager does it for its user: `what` is a line for
# KWin's own scripts, where w is the window. For example 'w.minimized = true'.
set -eu
script=$(mktemp --suffix=.js)
trap 'rm -f "$script"' EXIT
printf 'const w = workspace.windowList().find(one => one.caption === "%s");\n%s;\n' "$1" "$2" > "$script"
scripting() { gdbus call --session --dest org.kde.KWin --object-path "$1" --method "$2" $3 > /dev/null; }
scripting /Scripting org.kde.kwin.Scripting.loadScript "$script deskcam-test"
scripting /Scripting org.kde.kwin.Scripting.start ""
sleep 0.3
scripting /Scripting org.kde.kwin.Scripting.unloadScript deskcam-test
