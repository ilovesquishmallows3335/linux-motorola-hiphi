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

## Luma

- luma/: boots the unmodified Luma ARM nightly from /luma/disk.raw on the installed system. Reaches the home screen in QEMU (20261228.2), not tried on the phone
- SELinux is permissive; updates and the device layer are untested
- CONFIRMED on the phone: Luma boots, the shell draws correctly. GTK apps are garbled, probably Vulkan with tiled images; trying GSK_RENDERER=ngl, then cairo
- Luma status bar: 44 logical px at scale 3 is too low. The camera centre is at about 48 px, so luma/status-bar.sh makes it 32 through G_RESOURCE_OVERLAYS (tied to nightly 20261228.2)
- luma/only-luma.sh deletes the other system and grows Luma, tested in QEMU. hiphi-luma-flash.img is not yet tried from the boot partition

## GPU scrambling, solved (2026-12-29)

- RB_NC_MODE_CNTL, SP_NC_MODE_CNTL and GRAS_NC_MODE_CNTL read 0x2, 0x2, 0x20
  while the GPU is in use, TPL1 and UCHE keep 0x6 and 0x600000. The earlier
  check through debugfs restarted the GPU first and so saw them right
- Setting them again in front of each submit fixes tests/gputest.py on the
  phone without any Mesa workaround. The cause of the reset is unknown
- Writing them from the CPU, or reading them back through the CP, restarts
  the phone
- CONFIRMED on the phone: with msm.enable_preemption=0 on top (boot image 5) the last small scrambles in Viola are gone too. Preemption is the likely cause of the reset; nc_fix=0 with preemption off is not checked yet

## Cameras (from Motorola's device tree)

- Ultrawide S5KJN1: CCI1 master 0, CSIPHY3, MCLK3 gpio103 24 MHz, reset gpio120,
  vio slg51000 ldo7 1.8 V, vana L7J 2.8 V, vdig L1J 1.056 V, lens L6J 2.8 V
- Main OV50A: CCI0 master 0, CSIPHY2, MCLK2 gpio102, reset gpio117
- Selfie OV60A: CCI1 master 1, CSIPHY4, MCLK4 gpio104, reset gpio108, standby gpio206
- Depth OV02B1B: CCI0 master 1, CSIPHY1, MCLK1 gpio101, reset gpio24
- slg51000 at i2c18 0x75, chip select gpio7; pm8010 is RPMh pmic "j"
- Drivers are blacklisted at boot, luma/bin/camera-test loads them in order
- Sensor address confirmed from the phone's own vendor partition: 0x56 (0xac in 8 bit), 16 bit registers, id 0x38e1. Rails l1j and l7j register at 1.056 V and 2.8 V
- CONFIRMED 2026-12-29 (image 6): S5KJN1 answers at 0x56 on i2c-2, all five drivers load without a freeze, 40 frames of 8160x6144 pgAA arrive with no kernel errors, and brightness follows exposure and gain. Picture content not yet looked at; gain ended at its maximum of 64
- CONFIRMED: the first ultrawide picture shows a real scene. It was grey, the
  50 MP mode delivers quad Bayer blocks. libcamera had chosen that mode, so it
  sees the camera. Upright needs 270 degrees clockwise, V4L2 rotation 90
- Luma's Camera app finds cameras by running "cam", which nightly 20261228.2
  does not have. luma/bin/cam stands in, luma/camera/ holds the additions
- CONFIRMED (image 7): 4080x3072 with 5120 byte lines arrives without errors, colour channels differ (picture not seen yet). slg51000 did not autoload for want of an of: alias, fixed after image 7; /etc/modules-load.d works around it
- CONFIRMED (image 7, after loading slg51000 by hand): libcamera streams 60 pictures at 4032x2268 through the GPU software ISP on FD730, raw stride 5120 accepted, 29.6 ms a frame. The tuning file is used. Camera app itself not reported yet
- CONFIRMED: the native Camera app shows the ultrawide, very slowly: 4032x2268 RGBA is scaled, turned and converted on the CPU. libcamera 0.7.2 has no autofocus in its simple IPA and the lens actuator is not in the device tree. Plan: 2x2 more binned sensor mode and actuator type from the stock sensormodule file, then drive the lens
- CONFIRMED (image 8): the Camera app is smooth and focuses
- Bluetooth LE was off in every kernel up to hiphi14, on since hiphi15 (boot image 9). Bluetooth in Luma not checked on the phone yet
- CONFIRMED (image 9): in Luma the controller is up with LE, a headset is paired, connected, reports its battery and is the default sink. Two "a2dp-sink: Device or resource busy" at connect time, as in postmarketOS. Sound itself not reported yet
- A Bluetooth headset pairs and connects but the link keeps dropping, in postmarketOS and Luma alike. The four round test (as is, no discovery, Wi-Fi off, LE off) was reported as not working. Cause unknown

## Main camera OV50A (from the stock files)

- 0x10 on CCI0 master 0, id 0x5041 at 0x300b, RGGB, three C-PHY trios at
  2.793 Gsymbol/s (pixel clock 1915.2 MHz), CSIPHY2, settle count 25
- Lens AK7377 at 0x0c, codes 622 to 3725. Stabiliser DW9781C not driven
- Stock modes: 8192x6144, 4096x3072 (30 and more), 4096x2304, 8192x4608, 1920x1080
- Settings: private/ov50a.bin made by camera/ov-settings.py. Do not publish
- S5KJN1 stock file has only the two modes mainline has
- CONFIRMED (image 10, reported as "it works", output not seen): the main camera over C-PHY

## Selfie camera OV60A (from the stock files)

- 0x36 on CCI1 master 1, id 0x6041 at 0x300b, BGGR, three C-PHY trios at
  0.9975 Gsymbol/s in the 4576x3296 mode (pixel clock 684 MHz), CSIPHY4,
  settle count 34, MCLK4, reset gpio108, standby gpio206, no focus motor
- vio L3J 1.8 V, vdig L2J 1.104 V, vana L5J 2.856 V
- CONFIRMED (image 11): the selfie camera works, upright question not answered, colours "weird". If red and blue are swapped the order is RGGB, not BGGR

## State on 2026-12-29

- Boot image 12 starts and runs on the phone. NOT tested: microphones
  (luma/bin/mic-test) and auto-rotate (luma/bin/sensors-setup was never run,
  so the sensor DSP has not been started)
- Bluetooth pairs but drops, cause unknown. Sleep and CPU idle states are off

## Denial Mobile (denialwm.org), 2026-12-30

- Runs beside Luma: bin/denial-setup puts their published image (Arch Linux ARM,
  2026.12.20) in /denial/root.img on userdata, luma/denial/start boots it.
  Tested in QEMU up to "Started Denial phone session", nothing on the phone yet
- Sensors, modem, camera (braun) and sleep are not set up. The Realme GT2 Pro
  (ferrari, SM8450) in denialwm/phonewave PR 144 and linux-perpetua PR 346 has them
- Their slot-success and phonewave-boot are masked: only userdata is written
- Luma's kernel base 7.2.15: screen reported fixed with one DSC encoder, Wi-Fi
  does not work there, log outstanding
- CONFIRMED on the phone (denial1): Denial starts, setup done, Android container
  up, screen, GPU node, Wi-Fi interface, sound card and battery there
- The RTC was never enabled in the device tree, so no clock survived a restart
- denial2: RTC, SLPI sensors through hexagonrpcd@sdsp and steinerd, CPU
  capacities. denial2-idle: the same with cpuidle.off=0. Both untested
- CONFIRMED (denial2, denial2-idle): icm4x6xx, mmc56x3x and stk3a5x report
  through the SLPI, the RTC offset is kept, CPU idle states run (short test)
- Bluetooth: every image so far ran hpbtfw21.tlv, meant for QCA2066. btqca wants
  wcnhpbtfw21.tlv and wcnhpnv21*, added after denial2. May explain the drops
- denial4: soundwire and wsa883x from linux-perpetua, s2idle, bin/sleep-test goes through the pm_test steps. Tested in QEMU only
- Sleep test on the phone (denial4): freezer, devices and platform steps wake up
  and Wi-Fi returns; the real s2idle step has no result yet. Sleep stays off
- Cameras reported working in Denial, which ones is not recorded
- denial5: flash image marked hiphi.installed, bin/only-denial copies the files out of Luma, deletes it and grows Denial. Tested in QEMU including the start afterwards. bin/slots reads the A/B counters
- The boot slot counter: boot_a had 6 tries left and was never marked successful (read on the phone), so about 7 starts after a flash it is given up. Phonewaves slot-success mark works in QEMU and changes one bit in both GPT copies
- Bluetooth drops on denial5 too, with wcnhpbtfw21. Next lead: in-band sleep (linux-perpetua hci_qca has qcom,no-inband-sleep and no-deep-sleep). Testable at runtime with ibs/tx_idle_delay in debugfs
- denial7: iris for SM8450, firmware vpu20_4v.mbn read once from vendor in super by bin/hardware. Includes the CPU cooling of denial6. QEMU only
- CONFIRMED on the phone (denial7): iris decodes H.264 with vpu20_4v.mbn, which is in modem_b/image only (May 2022), a bit stuttery. denial8 loads it by itself
- CONFIRMED on the phone: denial8 works, the video wallpaper plays
- The iris encoder fails with an I/O error in screen-record, so users cannot open it since denial9
- denial9: always-on display, the panel stays lit out of its own memory while the output is off (parameter ambient). Untested on the phone
