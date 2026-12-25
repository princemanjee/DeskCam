#!/bin/bash
# session.sh <scale> <program> [argument...]
# Starts KDE Plasma without a screen, with one monitor of 1920x1080 that nobody sees and this scale, its panel with the
# tray and its portal, and runs a program in it. Only for the virtual machine of `bun run linux:e2e`: it takes the place
# of the GNOME that gnome/session.sh started, and leaves this desktop running.
set -e
scale=$1
shift

units=~/.config/systemd/user
mkdir -p "$units"
printf '%s\n' '[Unit]' 'BindsTo=graphical-session.target' 'Before=graphical-session.target' > "$units/deskcam-test.target"
systemctl --user daemon-reload
systemctl --user stop deskcam-test.target deskcam-test-shell deskcam-test-panel deskcam-test-kwin xdg-desktop-portal.service \
  xdg-desktop-portal-gnome.service plasma-xdg-desktop-portal-kde.service 2> /dev/null || true
systemctl --user reset-failed 2> /dev/null || true

export WAYLAND_DISPLAY=wayland-61 XDG_CURRENT_DESKTOP=KDE XDG_SESSION_TYPE=wayland KDE_FULL_SESSION=true KDE_SESSION_VERSION=6 \
  XDG_MENU_PREFIX=plasma- GSK_RENDERER=cairo QT_LINUX_ACCESSIBILITY_ALWAYS_ON=1
systemctl --user import-environment WAYLAND_DISPLAY XDG_CURRENT_DESKTOP XDG_SESSION_TYPE KDE_FULL_SESSION KDE_SESSION_VERSION \
  XDG_MENU_PREFIX GSK_RENDERER QT_LINUX_ACCESSIBILITY_ALWAYS_ON
systemctl --user start pipewire.service wireplumber.service
gsettings set org.gnome.desktop.interface toolkit-accessibility true 2> /dev/null || true

within() { # what, seconds, command...
  local what=$1 end=$((SECONDS + $2))
  shift 2
  until "$@" > /dev/null 2>&1; do
    if [ $SECONDS -ge $end ]; then
      echo "$what does not start:"
      journalctl --user --unit=deskcam-test-kwin --unit=deskcam-test-panel --unit=plasma-xdg-desktop-portal-kde --no-pager | tail -n 30
      exit 1
    fi
    sleep 0.2
  done
}
on_bus() { busctl --user status "$1"; }

# Plasma shares windows only when it draws them with OpenGL, for which it wants a graphics card. This one of the kernel is
# made up, and the processor does its work. As on a desktop, it belongs to the user who is logged in.
sudo modprobe vgem
sudo udevadm settle
sudo chown "$USER" /dev/dri/*
systemd-run --user --quiet --unit=deskcam-test-kwin \
  kwin_wayland --virtual --width 1920 --height 1080 --scale "$scale" --socket "$WAYLAND_DISPLAY" --no-lockscreen --no-global-shortcuts
within "Plasma's window manager" 30 on_bus org.kde.KWin
systemd-run --user --quiet --unit=deskcam-test-panel plasmashell --no-respawn
within "Plasma's tray" 40 on_bus org.kde.StatusNotifierWatcher
systemctl --user start deskcam-test.target
systemctl --user restart plasma-xdg-desktop-portal-kde.service xdg-desktop-portal.service
within "Plasma's portal" 20 on_bus org.freedesktop.impl.portal.desktop.kde
exec "$@"
