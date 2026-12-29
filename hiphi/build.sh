#!/bin/bash
# Build the kernel, its modules and the boot image for the Motorola Edge 30 Pro.
# Needs an aarch64 GCC, mkbootimg, lz4, cpio, and for binder (Waydroid) rustc
# with rust-src and bindgen.
# Usage: hiphi/build.sh <arm64 static busybox> <arm64 static e2fsck>
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); bb=$(realpath "$1"); fsck=$(realpath "$2")
export ARCH=arm64 CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}
mkdir -p "$here/out"
cd "$here/.."
make hiphi_defconfig
make qcom/sm8450-motorola-hiphi.dtb   # linked into Image, so it goes first
make -j"$(nproc)" Image modules
make modules_install INSTALL_MOD_PATH="$here/out/modules" INSTALL_MOD_STRIP=1
cp arch/arm64/boot/Image "$here/out/"
"$here/build-initramfs.sh" "$bb" "$fsck" "$here/out/initramfs.lz4"
PYTHONPATH="$here/tools" mkbootimg --header_version 4 --kernel "$here/out/Image" \
	--ramdisk "$here/out/initramfs.lz4" --cmdline "" -o "$here/out/hiphi-boot.img"
sha256sum "$here/out/hiphi-boot.img"
