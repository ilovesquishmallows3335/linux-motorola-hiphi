#!/bin/bash
# Turn an installed postmarketOS root (OpenRC, Plasma Mobile) into the live
# system and pack it.
# Usage: prepare-rootfs.sh <root> <modules_install dir> <output.squashfs>
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); r=$(realpath "$1"); mod=$(realpath "$2"); out=$(realpath -m "$3")

echo hiphi > "$r/etc/hostname"
if ! grep -q '^user:' "$r/etc/passwd"; then
	chroot "$r" adduser -D -u 10000 -g User user
	for g in wheel audio input video netdev render plugdev; do
		chroot "$r" addgroup user "$g"
	done
fi
# adduser may pick bash, which is not installed
sed -i '/^user:/s|:[^:]*$|:/bin/ash|' "$r/etc/passwd"
echo "user:1234" | chroot "$r" chpasswd

# Everything these need (radio, storage, a network, a charger) isn't there yet
for s in swapfile sshd modemmanager nftables routewrangler urfkill \
	 iio-sensor-proxy usb-signaller \
	 postmarketos-zram-swap; do
	rm -f "$r/etc/runlevels/default/$s"
done
rm -f "$r/etc/runlevels/boot/"{hwclock,unudhcpd.usb0,modules}
for s in networkmanager wpa_supplicant bluetooth chronyd cgroups waydroid-container; do
	ln -sf "/etc/init.d/$s" "$r/etc/runlevels/default/$s"
done

rm -f "$r/etc/init.d/hiphi-"* "$r"/etc/runlevels/*/hiphi-*
install -m755 "$here/hiphi-firmware" "$r/etc/init.d/"
ln -sf /etc/init.d/hiphi-firmware "$r/etc/runlevels/boot/"
install -m755 "$here/hiphi-bt-addr" "$r/etc/init.d/"
ln -sf /etc/init.d/hiphi-bt-addr "$r/etc/runlevels/default/"

rm -rf "$r/lib/modules"
cp -a "$mod/lib/modules" "$r/lib/"
rm -f "$r"/lib/modules/*/build
for k in "$r"/lib/modules/*; do chroot "$r" depmod "$(basename "$k")"; done
cp -a "$here/../firmware/." "$r/lib/firmware/"
# These have to wait until hiphi-firmware and hiphi-bt-addr load them
printf 'blacklist %s\n' qcom_q6v5_pas hci_uart > "$r/etc/modprobe.d/hiphi.conf"

install -Dm644 "$here/ucm/Motorola-Edge-30-Pro.conf" \
	"$r/usr/share/alsa/ucm2/conf.d/sm8450/Motorola-Edge-30-Pro.conf"
install -Dm644 "$here/ucm/HiFi.conf" "$r/usr/share/alsa/ucm2/Qualcomm/sm8450/hiphi/HiFi.conf"

# Keep giving the computer an address after the initramfs is gone
echo 'UNUDHCPD_SERVER=172.16.42.1' > "$r/etc/conf.d/unudhcpd.usb0"
ln -sf /etc/init.d/unudhcpd.usb0 "$r/etc/runlevels/default/unudhcpd.usb0"

# The USB cable is only for start-live.sh and the root shell
cat > "$r/etc/NetworkManager/conf.d/90-hiphi.conf" <<'X'
[keyfile]
unmanaged-devices=interface-name:usb0
X
install -Dm755 "$here/hiphi-report" "$r/usr/bin/hiphi-report"

# Root shell over the USB cable, like in the test images
sed -i '/hiphi/d' "$r/etc/inittab"
cat >> "$r/etc/inittab" <<'X'
ttyGS0::respawn:/bin/sh -l # hiphi
X
: > "$r/etc/fstab"

# Suspend is untested on this phone and hangs the related Xiaomi 12 port
mkdir -p "$r/etc/elogind/sleep.conf.d"
cat > "$r/etc/elogind/sleep.conf.d/hiphi.conf" <<'X'
[Sleep]
AllowSuspend=no
AllowHibernation=no
X

# Lets the image be tested in QEMU, where there is no ttyGS0
cat > "$r/etc/local.d/emulator.start" <<'X'
#!/bin/sh
[ -c /dev/ttyAMA0 ] && setsid sh -c 'exec sh -l < /dev/ttyAMA0 > /dev/ttyAMA0 2>&1' &
X
chmod +x "$r/etc/local.d/emulator.start"

rm -f "$out"
mksquashfs "$r" "$out" -comp zstd -Xcompression-level 15 -b 256K -noappend -quiet -no-progress \
	-wildcards -e 'proc/*' 'dev/*' 'var/cache/apk/*' 'usr/share/man/*' 'usr/share/doc/*' \
	'usr/lib/samba' 'usr/lib/libwebkitgtk*' 'usr/lib/libjavascriptcoregtk*' 'boot/*'
ls -l "$out"
