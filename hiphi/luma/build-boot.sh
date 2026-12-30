#!/bin/bash
# Build the Luma boot image from an already built kernel tree.
# Usage: build-boot.sh <linux tree> <modules_install dir> <luma source tree>
#                      <arm64 static busybox> <arm64 static e2fsck> <output.img>
# The kernel needs the options in SimplyLuma/linux luma/config/luma.fragment,
# except those that need clang.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); linux=$(realpath "$1"); mod=$(realpath "$2")
luma=$(realpath "$3"); bb=$(realpath "$4"); fsck=$(realpath "$5"); out=$(realpath -m "$6"); up=$here/..
d=$(mktemp -d); trap 'rm -rf "$d"' EXIT
r=$d/root
mkdir -p "$r"/{bin,proc,sys,dev,luma/handheld,luma/ucm2/conf.d/sm8450,luma/ucm2/Qualcomm/sm8450/hiphi}
install -m755 "$bb" "$r/bin/busybox"
ln -s busybox "$r/bin/sh"
install -m755 "$fsck" "$r/bin/e2fsck"
install -m755 "$here/init" "$r/init"
install -m644 "$luma/scripts/mobile/common/initramfs/luma-ostree-boot.sh" "$r/luma/ostree-boot.sh"
install -m644 "$luma"/config/mobile/{logind-handheld.conf,luma-shell-handheld.dconf,luma-greeter-handheld.dconf} "$r/luma/handheld/"
cp -a "$here/units" "$here/bin" "$here/camera" "$here/denial" "$r/luma/"
cp -a "$up/firmware" "$r/luma/firmware"
rm -f "$r/luma/firmware/WHENCE"
for f in "$up"/private/ov*.bin; do [ -f "$f" ] && install -m644 "$f" "$r/luma/firmware/"; done
cp -a "$mod/lib/modules" "$r/luma/modules"
rm -f "$r"/luma/modules/*/build
[ -s "$(echo "$r"/luma/modules/*/modules.dep)" ] || { echo "run depmod on the modules first" >&2; exit 1; }
install -m644 "$up/live/ucm/Motorola-Edge-30-Pro.conf" "$r/luma/ucm2/conf.d/sm8450/"
install -m644 "$up/live/ucm/HiFi.conf" "$r/luma/ucm2/Qualcomm/sm8450/hiphi/"
(cd "$r" && find . | LC_ALL=C sort | cpio -o -H newc -R 0:0 --quiet | lz4 -l -9 -c) > "$d/initramfs.lz4"
cp "$d/initramfs.lz4" "${out%.img}.initramfs"
PYTHONPATH="$up/tools" mkbootimg --header_version 4 --kernel "$linux/arch/arm64/boot/Image" \
	--ramdisk "$d/initramfs.lz4" \
	--cmdline "hiphi:ostree=aboot hiphi:androidboot.slot_suffix=_a hiphi:enforcing=0 hiphi:msm.enable_preemption=0 hiphi:cpuidle.off=0 hiphi:mem_sleep_default=s2idle${EXTRA:+ $EXTRA}" -o "$out"
