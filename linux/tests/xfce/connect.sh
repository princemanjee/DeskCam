#!/bin/sh
# connect.sh <address> <port>
# In the container of `bun run linux:desktop`, as root: makes the two addresses of the made-up `tailscale` beside this
# file, and puts the computer at this address behind the second one, in both directions. DeskCam itself is unchanged: it
# listens on 100.64.0.1 and sends to 100.64.0.2, port 47653.
set -eu
pkill -x socat || true
for own in 100.64.0.1 100.64.0.2; do ip address replace "$own/32" dev lo; done
install -m 755 "$(dirname "$0")/tailscale" /usr/bin/tailscale
outside=$(hostname -i | cut -d ' ' -f 1)
# What DeskCam sends to the other computer.
socat "TCP4-LISTEN:47653,bind=100.64.0.2,reuseaddr,fork,nodelay" "TCP4:$1:$2,nodelay" > /socat-out 2>&1 &
# What the other computer sends: the container's port is one of the Mac.
socat "TCP4-LISTEN:47653,bind=$outside,reuseaddr,fork,nodelay" "TCP4:100.64.0.1:47653,bind=100.64.0.2,nodelay" > /socat-in 2>&1 &
sleep 0.3
pgrep -xc socat | grep -qx 2 || { cat /socat-out /socat-in; exit 1; }
