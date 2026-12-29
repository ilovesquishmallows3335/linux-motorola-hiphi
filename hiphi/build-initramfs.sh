#!/bin/bash
# Usage: build-initramfs.sh <arm64 static busybox> <arm64 static e2fsck> <output>
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=$(realpath -m "$3")
d=$(mktemp -d); trap 'rm -rf "$d"' EXIT
mkdir -p "$d"/{bin,proc,sys,dev,etc,run,tmp,var/lib/misc}
install -m755 "$1" "$d/bin/busybox"
install -m755 "$2" "$d/bin/e2fsck"
ln -s busybox "$d/bin/sh"
install -m755 "$here/initramfs/init" "$d/init"
install -m755 "$here/initramfs/hiphi-shell" "$here/initramfs/report" "$d/bin/"
${CROSS_COMPILE:-aarch64-linux-gnu-}gcc -static -s -O2 -Wall -o "$d/bin/screentest" "$here/initramfs/screentest.c"
${CROSS_COMPILE:-aarch64-linux-gnu-}gcc -static -s -O2 -Wall -o "$d/bin/volup" "$here/initramfs/volup.c"
install -m644 "$here/initramfs/udhcpd.conf" "$d/etc/"
touch "$d/var/lib/misc/udhcpd.leases"
(cd "$d" && find . | cpio -o -H newc -R 0:0 --quiet | lz4 -l -9 -c) > "$out"
