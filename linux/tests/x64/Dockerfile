# A PC made of software, for `bun run linux:package --try`: Ubuntu 26.04 for x86-64 as it is downloaded, on a Mac with
# another processor. machine.sh starts it.
FROM ubuntu:26.04
RUN apt-get update \
  && apt-get install -y --no-install-recommends cloud-image-utils openssh-client ovmf qemu-system-x86 qemu-utils \
  && rm -rf /var/lib/apt/lists/*
ADD https://cloud-images.ubuntu.com/releases/resolute/release/ubuntu-26.04-server-cloudimg-amd64.img /fresh.img
COPY machine.sh installed.sh /
ENTRYPOINT ["/machine.sh"]
