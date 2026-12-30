# Linux on the Motorola Edge 30 Pro (hiphi, SM8450)

Goal: postmarketOS (renamed Nura in 2026) with Plasma Mobile on a mainline kernel.
Everything outside this folder is the Linux kernel; this folder has the rest.

**Status:** runs on a real phone with full GPU acceleration, Wi-Fi, speakers and
three cameras. The system used last is Denial Mobile, see "Denial Mobile" below.
The Luma and postmarketOS parts are older and were not tried again with this
kernel.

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
| GPU | Working. Start with `msm.enable_preemption=0`, see below |
| CPU cache and memory scaling | Working |
| Wi-Fi | Works with firmware 3.6510.41; .45 never finishes loading |
| Bluetooth | Pairs, but the connection to a headset keeps dropping, also with the right firmware (`wcnhpbtfw21.tlv`). Cause unknown |
| Battery status, charging | Working, with the phone's own ADSP firmware |
| Speakers | Work, with their link kept awake; no speaker protection, so volume is capped |
| Microphones | Enabled with a UCM profile, untested |
| Cameras | Main (OV50A), ultrawide (S5KJN1) and selfie (OV60A, colours off) work with libcamera; autofocus on the rear ones is done by the app. Depth camera and stabiliser not used |
| Motion, compass, light and proximity sensors | Work through the sensor DSP |
| Video decoder (H.264) | Works, a bit stuttery. Encoder not tried |
| Clock | Keeps the time over restarts, with an offset saved by the system |
| CPU idle states | Work |
| Waydroid | Starts; storage needs `waydroid/remove-omx.py`, which is unconfirmed on the phone |
| Sleep | Not finished: devices suspend and resume, real s2idle is not confirmed. Off by default |
| Modem, USB-C video output | Not started |

Phones with either Csot panel need another panel driver.

## Building

From the top of the kernel tree:

    hiphi/build.sh <arm64 static busybox> <arm64 static e2fsck>

It needs Rust, because Linux 7.4 only has the Rust version of Android's binder
driver. The result is `hiphi/out/hiphi-boot.img`, and the modules for the
system are in `hiphi/out/modules`.

The two kernel commits marked DEBUG only add logging and knobs that were used
to find the Wi-Fi firmware problem.

## GPU: scrambled images

While the Adreno 730 works, RB, SP and GRAS lose the memory layout the kernel
gave them, probably with every preemption, and images come out scrambled. The
driver sets it again in front of each submit (`msm.nc_fix`), and
`msm.enable_preemption=0` prevents what is left. `tests/gputest.py` checks it.

## Cameras

The main and selfie cameras need register settings that belong to Motorola and
are not here. Make them from your own phone's `vendor/lib64/camera`:

    cd hiphi/camera; mkdir -p ../private
    ./ov-settings.py ov50a com.qti.sensormodule.mot_hiphi_ov50a_sunny.bin ../private/ov50a.bin
    ./ov-settings.py ov60a com.qti.sensormodule.mot_hiphi_ov60a_qtech.bin ../private/ov60a.bin

They go where the kernel looks for firmware. **Without them these two sensors do
not start, and then the ultrawide does not either**, because the receiver waits
for all three. Leave their nodes out of the device tree in that case. Do not
share the files, or boot images that contain them.

## Luma

`luma/` starts [Luma](https://simplyluma.com)'s ARM nightly 20261228.2 with this
kernel. The system on the disk stays as it is, `luma/init` adds the rest at each
start. Updates of Luma are untested.

    hiphi/luma/build-tools.sh
    hiphi/luma/build-boot.sh <kernel tree> <modules, with depmod run> \
        <github.com/SimplyLuma/luma checkout> <arm64 static busybox> \
        <arm64 static e2fsck> <out.img>

`luma/setup.sh` downloads Luma on a phone that runs the installed postmarketOS.

## Denial Mobile

`luma/denial/` starts [Denial Mobile](https://denialwm.org), Arch Linux ARM with
its own phone shell. This is not an official Denial port. The boot image is the
one `luma/build-boot.sh` makes: without Denial it starts Luma, and
`luma/bin/denial-setup`, run in Luma, downloads their published image into a
file next to it. Then the same boot image starts Denial.

- An image to flash needs `EXTRA=hiphi:hiphi.installed` when it is built and an
  AVB footer. `only-denial` in Denial then deletes Luma, if that is wanted
- The sensor, video and audio DSP firmware is read from the phone's own modem
  partitions at each start, the sensor settings from its vendor partition
- `report`, `slots`, `temps` and `sleep-test` are in `/run/hiphi/bin`
- **The USB serial port is a root shell without a password.** Remove
  `luma/denial/units/hiphi-shell-usb.service` for a phone you rely on
- Charging gets hot. How hot was not measured; do not leave it unattended

**The bootloader counts starts.** It gives the slot up after about seven unless
the system marks it as good, which nothing here does by itself. Flashing `boot`
again brings it back. Denial has `slot-success` for it, which writes to the
partition table; that was only tested in an emulator.

## Not in the kernel

- `initramfs/init` keeps the speaker link awake through sysfs. Without that the
  speakers go silent after their first pause
- Wi-Fi needs the firmware in `firmware/`, not the newest from linux-firmware
- `a730_zap` and `adsp` firmware come from the phone's own partitions
- `waydroid/remove-omx.py` drops an entry from the arm64_only image's manifest
  that makes Android's media storage hang

## Credits

Motorola's published device trees and camera kernel (C-PHY settings), Luma's
Fairphone 6 work, [sm-x800-linux](https://github.com/aaronsb/sm-x800-linux) (camera
receiver, sensors, microphones), [linux-perpetua](https://github.com/denialwm/linux-perpetua)
and [phonewave](https://github.com/denialwm/phonewave) with the Realme GT2 Pro work
in their pull requests 346 and 144 (video codec, thermal zones, SoundWire and
amplifier resume, starting Denial), and the Xiaomi 12 (cupid), Xiaomi 13 (fuxi)
and Galaxy Tab S8+ mainline ports.
