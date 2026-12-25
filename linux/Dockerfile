# Where `bun run linux:check` (scripts/linux-check.ts) runs `bun run check` for Linux.
FROM oven/bun:1.5.0 AS bun

FROM ubuntu:26.04
RUN apt-get update \
  && apt-get install -y --no-install-recommends cmake cpio desktop-file-utils dpkg-dev file g++ git libjpeg-dev libopenh264-dev libyuv-dev ninja-build \
    dbus-daemon iproute2 libpipewire-0.3-dev pipewire pipewire-bin pkg-config qt6-base-dev wireplumber \
    libxcb-composite0-dev libxcb-randr0-dev libxcb-shape0-dev libxcb-shm0-dev libxcb-xfixes0-dev xfwm4 xvfb \
  && rm -rf /var/lib/apt/lists/*
COPY --from=bun /usr/local/bin/bun /usr/local/bin/bun

WORKDIR /deskcam
COPY . .
CMD ["bun", "run", "check"]
