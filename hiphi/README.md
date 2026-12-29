# Linux on the Motorola Edge 30 Pro (hiphi, SM8450)

Goal: postmarketOS (renamed Nura in 2026) with Plasma Mobile on a mainline kernel.
Everything outside this folder is the Linux kernel; this folder has the rest.

**Status:** Plasma Mobile runs on a real phone with GPU acceleration.

## Running it

Needs an unlocked bootloader and over 50% battery. Put `hiphi-live9-boot.img`,
`hiphi-live9.squashfs` and `start-live.sh` in one folder, put the phone in
fastboot mode and run `./start-live.sh`. The PIN is 1234.

- `./start-live.sh --software` draws without the GPU
- `./start-live.sh --install` installs it on userdata, ERASING ALL ANDROID
  DATA. Afterwards `sudo fastboot boot hiphi-live9-boot.img` starts it. Hold
  Volume Up during startup to get the RAM environment instead
- Root shell: `sudo picocom /dev/ttyACM0`; `hiphi-report` collects logs
- All partitions, except userdata once installed, are set read-only first
- Hold Power for 10-20 seconds to go back to Android

`build.sh` builds the kernel and initramfs. `live/prepare-rootfs.sh` turns an
installed postmarketOS v26.12 root (postmarketos-base, openrc,
postmarketos-ui-plasma-mobile, -openrc, make-dynpart-mappings) into the image.

## How it works

Motorola's bootloader only accepts its own device tree, so `vendor_boot` and
`dtbo` stay stock. The kernel then swaps in the mainline tree linked into it
(`arch/arm64/kernel/hiphi_boot.c`), keeping the RAM map and protected memory
regions the bootloader reported.

## Expected hardware support in this image

| Part | State |
|---|---|
| CPU, RAM, UFS storage, buttons, USB 2.0 | Working |
| Screen | Working |
| Touch | Working |
| GPU | Working, with linear images only |
| CPU cache and memory scaling | Working |
| Wi-Fi | Works with firmware 3.6510.41; .45 never finishes loading |
| Bluetooth | Pairs and plays audio; one connection drop is unexplained |
| Battery status, charging | Working, with the phone's own ADSP firmware |
| Speakers | Work, with their link kept awake; no speaker protection, so volume is capped |
| Microphones | Enabled, untested |
| Waydroid | Starts; storage needs `waydroid/remove-omx.py`, which is unconfirmed on the phone |
| Modem, cameras, sensors, suspend | Not started |

Phones with either Csot panel need another panel driver.

## Building

From the top of the kernel tree:

    hiphi/build.sh <arm64 static busybox> <arm64 static e2fsck>

It needs Rust, because Linux 7.4 only has the Rust version of Android's binder
driver. The result is `hiphi/out/hiphi-boot.img`, and the modules for the
system are in `hiphi/out/modules`.

The two kernel commits marked DEBUG only add logging and knobs that were used
to find the Wi-Fi firmware problem.

## Not in the kernel

- `initramfs/init` keeps the speaker link awake through sysfs. Without that the
  speakers go silent after their first pause
- Wi-Fi needs the firmware in `firmware/`, not the newest from linux-firmware
- `a730_zap` and `adsp` firmware come from the phone's own partitions
- `waydroid/remove-omx.py` drops an entry from the arm64_only image's manifest
  that makes Android's media storage hang

## Credits

Motorola's published device trees, and the Xiaomi 12 (cupid), Xiaomi 13 (fuxi)
and Galaxy Tab S8+ mainline ports.
