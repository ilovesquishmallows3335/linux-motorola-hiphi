# Facts from the first boot (2026-12-28)

- `fastboot boot` of a header v4 image works; stock vendor_boot/dtbo untouched
- 8 CPUs, 8 GB RAM, UFS (Micron 512 GB), USB 2.0 gadget, power/volume keys: working
- Panel: `tianma_nt37701A_667_1080x2400_dsc_cmd_v1`; touch is therefore the
  Goodix GT9916 (i2c 0x5d on qupv3_se4), per Motorola's device tree
- Firmware enters the kernel at EL1 (hypervisor present)
- ABL's splash_region has no `no-map`
- sde30 is the 9 GB super partition, sde31 (465 GB) is by size userdata: confirm by name

## Second boot (2026-12-28)

- msm DPU 8.1, DSI and the Tianma panel driver probe with no errors; the panel
  init commands were accepted. DSI link runs at 400 Mbps per lane, as intended.
  (Later confirmed.)
- Goodix GT9916 probes over i2c and registers an input device; touch input is
  NOT confirmed yet
- The splash_region reservation error is gone

## Second boot, by eye

- Touch works
- Screen is black although no driver reports an error. Test 3 (`paneltest`)
  compares the bootloader's panel setup with several variants of our own

## Third boot: the black screen explained

- Panel works with the bootloader's setup and with our full init (LP mode, PPS,
  10 bpc). HS init gives white; leaving out the PPS or using 8 bpc is garbled
- Test 2 was black most likely because init sets brightness 0 and the write
  from the backlight enable hook was lost (inferred, not proven)

## Live system version 2 (2026-12-29)

- Works: Plasma Mobile (software rendering), CPU/L3/DDR scaling, ADSP, battery
  level and charging, Bluetooth controller setup
- GPU: a730_zap not in vendor_a/firmware; expected in modem_a/b under image/
- Sound: macros failed for lack of the VA macro's fsgen clock (now enabled)
- Wi-Fi: PCIe link up, WCN6855 hw2.1, then MHI power-up times out (-110)
- adsp firmware is in modem_b here, not modem_a

## GPU (2026-12-29)

- a730_zap is in the modem partition (sdd19/sdf19) under image/. With it the
  GPU works
- UBWC output is scrambled, tiled textures partly so. NC_MODE registers read
  back as expected (hbb 16, 8 channel macrotiling), so the cause is elsewhere.
  Workaround: KWIN_DRM_USE_MODIFIERS=0 FD_MESA_DEBUG=noubwc,notile
- Wi-Fi: SBL is accepted over BHI and MHI reaches READY, then no event arrives.
  MSIs through the ITS are the main suspect
- Correction: MSIs do arrive (3 bhi, 2 mhi). Next suspects: ASPM, RF_CLK3

## Installing

- Install to userdata, cold start and partition locking pass in QEMU, untested on the phone
- The boot partition is not flashed yet: whether ABL takes our image without an AVB footer is unknown
- hiphi-live4-boot-flash.img: the boot image with an AVB hash footer for the
  96 MiB boot partition, signed with a throwaway key. Made with avbtool
  add_hash_footer. Untested whether ABL accepts it when flashed

## Wi-Fi, version 3

- pcie_aspm performance policy and RF_CLK3 made no difference
- Vendor cnss2 keeps BT_EN and WLAN_EN 100 ms apart on QCA6490, mainline 5 ms; changed in version 5
- Version 5: the timing made no difference. SBL runs (EE SBL, M0), then the BHIe download of AMSS never completes
- linux-firmware switched the WCN6855 firmware from 3.6510.41 to .45 after April 2026, SBL included; older ones are to be tried with wifi-test
- CONFIRMED on the phone: 3.6510.41 (linux-firmware 20250109 to 20260410) brings up wlan0, .45 fails. Default segment size and DMA mask
- Bluetooth sees and connects to a headset; pairing gave AuthenticationRejected with a piped bluetoothctl, agent suspected
- CONFIRMED on the phone: Headset pairs with agent NoInputNoOutput and plays over A2DP. The link dropped once during playback; not yet known if Wi-Fi coexistence is why
- Headset link: RSSI -15, TX 19 dBm, generic hpnv21g.bin, Wi-Fi on 2417 MHz at the time. br-connection-busy came with the link up

## Speakers

- Audio reaches the WSA macro, but both WSA883x are UNATTACHED with SWR bus clash after a runtime resume
- wsa883x_init() did run for both (COMP Offset 3 and 2), so they attach at boot. Suspected: controller state lost in runtime suspend
- CONFIRMED on the phone with version 7: speakers play once the SoundWire controller, WSA and VA macros and LPI pins never runtime suspend

- No /dev/rtc: RTC_DRV_PM8XXX was off, enabled for the next build. Also needs swclock-offset, as the RTC cannot be set. The image ships without a time zone
- Version 8: 7.4 only has the Rust binder driver, so RUST needs rustc, rust-src and bindgen at build time. binderfs, bridge and NAT tested in QEMU, Waydroid itself not run yet
- Version 8: Waydroid runs on the phone, but has no internet: IP_MULTIPLE_TABLES and most xt matches were off. Enabled in version 9
- Waydroid needs mesa.fd.mesa.debug=noubwc,notile and mesa.tu.debug=noubwc in waydroid.cfg [properties]; effect not confirmed
- Version 9 tested in QEMU: a netns behind waydroid0 with policy routing reaches the outside. The xt matches are untested
- Waydroid arm64_only: the vendor manifest declares android.hardware.media.omx, but the image has no such service, so mediaserver and then MediaProvider hang and /sdcard dies. Fix: overlay vendor/etc/vintf/manifest.xml without it. Not yet confirmed on the phone
