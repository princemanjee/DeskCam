#!/bin/bash
# machine.sh <kernel package>...   in the container of the Dockerfile beside it, with the package as /deskcam.deb
# For each kernel package, one fresh Ubuntu 26.04 for x86-64 with Secure Boot on: it gets that kernel, and nothing else.
# Then DeskCam is installed with one command, used, used again after a restart, and removed. `as-downloaded` leaves the
# kernel that Ubuntu's image comes with. As many machines run at the same time
# as there is memory for.
set -u

ssh-keygen -q -t ed25519 -N '' -f /key
printf '%s\n' '#cloud-config' 'ssh_authorized_keys:' "  - $(cat /key.pub)" 'package_update: false' 'package_upgrade: false' > /user-data
cloud-localds /seed.img /user-data

try() { # kernel package, port
  local line=$1 port=$2 folder=/machine-$2
  mkdir "$folder" && cd "$folder" || return 1
  qemu-img create -q -f qcow2 -b /fresh.img -F qcow2 disk.img 16G
  cp /usr/share/OVMF/OVMF_VARS_4M.ms.fd vars.fd # With the keys that Secure Boot has on a PC.
  qemu-system-x86_64 -machine q35,smm=on -accel tcg,thread=multi -cpu max -smp 4 -m 2G -display none -serial file:console \
    -global driver=cfi.pflash01,property=secure,value=on -global ICH9-LPC.disable_s3=1 \
    -drive if=pflash,format=raw,unit=0,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.secboot.fd \
    -drive if=pflash,format=raw,unit=1,file=vars.fd \
    -drive if=virtio,file=disk.img,cache=unsafe -drive if=virtio,format=raw,readonly=on,file=/seed.img \
    -nic user,model=virtio-net-pci,hostfwd=tcp:127.0.0.1:"$port"-:22 & local pc=$!

  inside() {
    ssh -q -i /key -p "$port" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=10 \
      -o ServerAliveInterval=15 ubuntu@127.0.0.1 "$@" < /dev/null
  }
  started() { # the start that is over: that of before a restart does not count
    local now
    for _ in $(seq 150); do
      kill -0 $pc || return 1
      now=$(inside 'cat /proc/sys/kernel/random/boot_id; systemctl is-system-running --wait > /dev/null') || true
      now=$(head -n 1 <<< "$now")
      if [ -n "$now" ] && [ "$now" != "${boot-}" ]; then boot=$now; return 0; fi
      sleep 2
    done
    return 1
  }
  restart() { inside 'sudo systemctl reboot'; started || { echo "it does not start"; tail -n 20 console; return 1; }; }

  (
    set -e
    started || { echo "it does not start"; tail -n 20 console; exit 1; }
    scp -q -i /key -P "$port" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null /deskcam.deb /installed.sh ubuntu@127.0.0.1:
    inside 'sudo usermod --append --groups video ubuntu && sudo apt-get update -qq'
    if [ "$line" != as-downloaded ]; then
      # Only this kernel, as if it had always been the one.
      inside "sudo DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends $line > log 2>&1 || { tail log; exit 1; }"
      inside "sudo DEBIAN_FRONTEND=noninteractive apt-get purge -y linux-virtual linux-image-virtual linux-headers-virtual > log 2>&1 || { tail log; exit 1; }"
      restart
    fi
    [ "$(inside 'mokutil --sb-state')" = "SecureBoot enabled" ] || { echo "Secure Boot is off"; exit 1; }
    echo "      kernel $(inside uname -r), Secure Boot on"
    inside './installed.sh install ./deskcam.deb'
    # Only with an old kernel, whose newer one the package brings: the package says so.
    if ! inside 'ls /sys/module/v4l2loopback > /dev/null 2>&1'; then
      echo "      restart"
      restart
    fi
    inside './installed.sh use'
    restart
    echo "      after a restart:"
    inside './installed.sh use'
    inside './installed.sh remove'
  )
  local code=$?
  kill $pc 2> /dev/null
  wait $pc 2> /dev/null
  return $code
}

free=$(awk '/MemAvailable/ { print int($2 / 1024) }' /proc/meminfo)
at_once=$(((free - 1000) / 2300))
[ $at_once -ge 1 ] || at_once=1
echo "$at_once at a time, with $free MB free"
port=2201
declare -A tries
for line in "$@"; do
  while [ "$(jobs -rp | wc -l)" -ge $at_once ]; do sleep 1; done
  try "$line" $port > "/$line.log" 2>&1 &
  tries[$line]=$!
  port=$((port + 1))
done
failed=0
for line in "$@"; do
  wait "${tries[$line]}"
  code=$?
  printf '\n%s\n' "$line"
  cat "/$line.log"
  [ $code = 0 ] || { echo "FAILED: $line"; failed=1; }
done
exit $failed
