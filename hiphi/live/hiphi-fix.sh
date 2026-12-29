# Tries to turn on graphics acceleration and finds out why Wi-Fi fails.
# Runs on the phone, in the live system. Android's partitions are only read.
exec 2>&1 < /dev/null
dst=/lib/firmware/qcom/sm8450/motorola/hiphi
mnt=/run/hiphi-android
s() { echo; echo "===== $*"; }
mkdir -p $dst $mnt

s "GPU file"
for u in /sys/class/block/*/uevent; do
	n=$(sed -n 's/^PARTNAME=//p' $u)
	case "$n" in modem_a|modem_b) devs="$devs /dev/$(sed -n 's/^DEVNAME=//p' $u)" ;; esac
done
for d in $devs /dev/mapper/vendor_a /dev/mapper/vendor_b; do
	[ -b $d ] || continue
	blockdev --setro $d
	mount -t ext4 -o ro,noload $d $mnt 2>/dev/null ||
		mount -t erofs -o ro $d $mnt 2>/dev/null ||
		mount -t vfat -o ro $d $mnt 2>/dev/null || { echo "$d: cannot read"; continue; }
	f=$(find $mnt -iname 'a730_zap*' 2>/dev/null)
	echo "$d: ${f:-no a730_zap}"
	if [ -n "$f" ] && [ ! -e $dst/a730_zap.mbn ]; then
		cp $f $dst/
		[ -e $dst/a730_zap.mbn ] || cp $dst/a730_zap.mdt $dst/a730_zap.mbn
	fi
	umount $mnt
done
ls -l $dst/a730_zap*

s "Wi-Fi, plain retry"
irqs() { grep -iE 'mhi|bhi|ath11k|ce[0-9]|ITS-PCI' /proc/interrupts | awk '{t=0; for(i=2;i<=9;i++) t+=$i; print $1, t, $(NF)}' | head -n 8; }
modprobe -r ath11k_pci
modprobe ath11k_pci &
sleep 8; irqs; sleep 18
ls /sys/class/net

if ! ls /sys/class/net | grep -q wl; then
	s "Wi-Fi, power cycle with Bluetooth off"
	modprobe -r ath11k_pci
	modprobe -r hci_uart
	echo 1 > /sys/bus/pci/devices/0000:01:00.0/remove
	modprobe -r pci_pwrctrl_pwrseq
	sleep 2
	modprobe pci_pwrctrl_pwrseq
	sleep 2
	echo 1 > /sys/bus/pci/rescan
	sleep 1
	modprobe ath11k_pci &
	sleep 8; irqs; sleep 18
	ls /sys/class/net
fi
dmesg | grep -iE 'ath11k|mhi|smmu.*fault|context fault|pwrseq|pcie.*(error|link)' | tail -n 40

if [ -e $dst/a730_zap.mbn ]; then
	s "Restarting the desktop with the GPU"
	rm -f /etc/tinydm.d/env-wayland.d/hiphi-software.sh
	dmesg -c > /dev/null
	rc-service tinydm restart
	sleep 25
	dmesg | grep -iE 'adreno|gmu|msm|zap|gpu' | tail -n 20
	grep -iE 'render device|OpenGL|GL (renderer|version)|MESA|TU:' /home/user/.local/state/tinydm.log | sort -u | head -n 12
	cat /sys/class/devfreq/*gpu*/cur_freq
fi
s "done"
