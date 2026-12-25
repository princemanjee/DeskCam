#!/bin/bash
# session.sh [--tray] <program> [argument...]
# Starts GNOME without a screen, with one monitor of 1920x1080 that nobody sees, and runs a program in it. GNOME has no
# tray of its own; with --tray it has the one of Ubuntu's desktop. Only for the virtual machine of `bun run linux:e2e`:
# it changes settings of the user, and leaves the desktop running.
set -e
extensions='[]'
if [ "$1" = --tray ]; then
  extensions="['ubuntu-appindicators@ubuntu.com']"
  shift
fi

# The portal starts only in a graphical session, which nobody logged in to here.
units=~/.config/systemd/user
mkdir -p "$units" ~/.local/share/applications
printf '%s\n' '[Unit]' 'BindsTo=graphical-session.target' 'Before=graphical-session.target' > "$units/deskcam-test.target"
# What the package installs, so that the dialog can say who asks.
[ -e /usr/share/applications/io.github.princemanjee.deskcam.desktop ] || printf '%s\n' '[Desktop Entry]' 'Type=Application' 'Name=DeskCam' 'Exec=/usr/bin/true' \
  > ~/.local/share/applications/io.github.princemanjee.deskcam.desktop

# Now and then the portal locks itself up for 75 seconds after Share, and with it every GTK program that starts: it ends
# a connection to PipeWire, which waits for PipeWire's module-rt, which waits for an answer of this very portal. A fault
# of xdg-desktop-portal 1.21.1 with PipeWire 1.6.2, and not what is tested here, so the portal goes without that module.
pipewire=~/.config/pipewire
mkdir -p "$pipewire/deskcam-portal.conf.d" "$units/xdg-desktop-portal.service.d"
cp /usr/share/pipewire/client.conf "$pipewire/deskcam-portal.conf"
echo 'context.properties = { module.rt = false }' > "$pipewire/deskcam-portal.conf.d/no-rt.conf"
printf '%s\n' '[Service]' 'Environment=PIPEWIRE_CONFIG_NAME=deskcam-portal.conf' \
  > "$units/xdg-desktop-portal.service.d/deskcam-test.conf"

# A name as real desktops have it: the sandbox of a browser lets it use no other.
export WAYLAND_DISPLAY=wayland-60 XDG_CURRENT_DESKTOP=GNOME XDG_SESSION_TYPE=wayland GSK_RENDERER=cairo
systemctl --user daemon-reload
systemctl --user set-environment WAYLAND_DISPLAY=$WAYLAND_DISPLAY XDG_CURRENT_DESKTOP=GNOME XDG_SESSION_TYPE=wayland \
  GSK_RENDERER=cairo
systemctl --user start pipewire.service wireplumber.service
gsettings set org.gnome.desktop.interface toolkit-accessibility true # For dialog.js.
gsettings set org.gnome.desktop.session idle-delay 0
gsettings set org.gnome.shell enabled-extensions "$extensions"

overview() { # get, or set '<false>'
  method=$1
  shift
  gdbus call --session --dest org.gnome.Shell --object-path /org/gnome/Shell \
    --method "org.freedesktop.DBus.Properties.$method" org.gnome.Shell OverviewActive "$@" 2> /dev/null
}

systemctl --user stop deskcam-test-shell 2> /dev/null || true
systemctl --user reset-failed deskcam-test-shell 2> /dev/null || true
systemd-run --user --quiet --unit=deskcam-test-shell --setenv=XDG_CURRENT_DESKTOP=GNOME \
  gnome-shell --headless --wayland --no-x11 --wayland-display=$WAYLAND_DISPLAY --virtual-monitor 1920x1080

# The last thing that it does when it starts is to open the overview of all windows, which takes the keyboard. Who hides
# that before it is all there stops the start for good, and GNOME then takes no shortcut such as Alt+F4. So this waits
# until GNOME says that it has started.
shell=$(systemctl --user show --property=InvocationID --value deskcam-test-shell)
started() {
  journalctl --user --no-pager --output=cat "_SYSTEMD_INVOCATION_ID=$shell" 2> /dev/null | grep -q '^GNOME Shell started at '
}
tries=0
until started && overview Get | grep -q true; do
  tries=$((tries + 1))
  if [ $tries = 150 ]; then
    echo "GNOME does not start:"
    journalctl --user --unit=deskcam-test-shell --no-pager | tail -n 20
    exit 1
  fi
  sleep 0.2
done
overview Set '<false>' > /dev/null
while overview Get | grep -q true; do sleep 0.1; done

systemctl --user start deskcam-test.target
systemctl --user restart xdg-desktop-portal.service xdg-desktop-portal-gnome.service
exec "$@"
