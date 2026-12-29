#!/bin/bash
# Starts Plasma Mobile on the Motorola Edge 30 Pro, entirely from RAM.
# Usage: ./start-live.sh [--software | --install]
# Have the phone in fastboot mode and the image files in the same folder.
# --software draws without the GPU: slower, for when graphics misbehave.
# --install puts it on the phone's storage. THIS ERASES ALL ANDROID DATA.
# Without --install nothing is written to the phone's storage, and restarting
# returns to Android.
set -euo pipefail
cd "$(dirname "$0")"
boot=hiphi-live9-boot.img img=hiphi-live9.squashfs phone=172.16.42.1
mode=gpu
case "${1:-}" in
"") ;;
--software) mode=software ;;
--install) mode=install ;;
*) echo "Unknown option: $1" >&2; exit 1 ;;
esac
die() { echo "Error: $*" >&2; exit 1; }

full=6bc267de499be4b2fef6dae663f20cc9c519ab50201c703d5952271f764fd625

command -v fastboot >/dev/null || die "fastboot is missing (pacman -S android-tools)"
[ -f "$boot" ] || die "$boot isn't in this folder"
hash_of() { sha256sum "$1" | cut -d' ' -f1; }
echo "Checking the image..."
if [ ! -f "$img" ] || [ "$(hash_of "$img")" != "$full" ]; then
	[ -f "$img.part1" ] && [ -f "$img.part2" ] ||
		die "$img is missing or from another version, and so are its parts"
	echo "Joining the two image parts..."
	cat "$img.part1" "$img.part2" > "$img.tmp"
	[ "$(hash_of "$img.tmp")" = "$full" ] ||
		{ rm -f "$img.tmp"; die "the parts are damaged or from another version"; }
	mv "$img.tmp" "$img"
fi

if [ $mode = install ]; then
	cat <<-X

		This installs Linux on the phone and ERASES ALL ANDROID DATA on it: apps,
		photos, messages, everything. It cannot be undone. Android's system itself
		stays, so a factory reset from recovery should bring back an empty Android,
		and that erases Linux again.
		Keep the phone above 50% battery and don't unplug it.

	X
	read -r -p "Type ERASE ANDROID to continue: " answer
	[ "$answer" = "ERASE ANDROID" ] || die "cancelled, nothing was changed"
	echo "Hold Volume Up on the phone while it starts if Linux is already installed."
fi

echo "Looking for the phone in fastboot mode (up to 60 seconds)..."
# "|| true": without a phone this fails, and that needs the message below
product=$(sudo timeout 60 fastboot getvar product 2>&1 | sed -n 's/^product: *//p') || true
[ -n "$product" ] || die "no phone found. Hold Volume Down + Power until the fastboot
screen appears, plug it in, check that 'sudo fastboot devices' lists it, and try again."
[ "$product" = hiphi ] || die "this phone is a '$product', not a hiphi"
sudo fastboot boot "$boot"

echo "Waiting for the phone (up to 90 seconds)..."
dev=""
for _ in $(seq 90); do
	for a in /sys/class/net/*/address; do
		if [ "$(cat "$a" 2>/dev/null)" = 02:00:00:00:00:02 ]; then
			dev=$(basename "$(dirname "$a")")
		fi
	done
	[ -n "$dev" ] && break
	sleep 1
done
[ -n "$dev" ] || die "the phone's USB network didn't appear"
sleep 3
if ! ip -4 addr show dev "$dev" | grep -q 172.16.42.; then
	sudo ip link set "$dev" up
	sudo ip addr add 172.16.42.2/24 dev "$dev"
fi

# Opens a connection to port $1 of the phone as descriptor 3, trying for $2 seconds
connect() {
	for _ in $(seq "$2"); do
		if { exec 3<>"/dev/tcp/$phone/$1"; } 2>/dev/null; then return 0; fi
		sleep 1
	done
	return 1
}

connect 5000 20 || die "the phone isn't answering on $phone"
echo "Sending the system..."
printf 'HIPHI %s %s %s\n' "$full" "$(date +%s)" "$mode" >&3
dd if="$img" bs=1M status=progress >&3
exec 3>&-

if [ $mode = install ]; then
	for slot in a b; do
		file=android-boot_$slot.img
		[ -e "$file" ] && file=android-boot_$slot-$(date +%Y%m%d-%H%M%S).img
		echo "Saving a backup of Android's boot partition ($file)..."
		connect 5001 120 || die "the phone sent no backup. Nothing was erased."
		IFS= read -r want <&3
		cat <&3 > "$file"
		exec 3>&-
		[ "$(hash_of "$file")" = "$want" ] || die "the backup is damaged. Nothing was erased."
	done
	connect 5002 30 || die "the phone stopped answering. Nothing was erased."
	echo "ERASE-ANDROID $full" >&3
	exec 3>&-
	echo "Installing. This takes a few minutes, don't unplug the phone..."
	connect 5003 900 || die "the phone didn't report back. Look at its screen."
	result=$(cat <&3)
	exec 3>&-
	echo "$result"
	[ "${result%%$'\n'*}" = OK ] || die "the installation failed. Run this again to retry."
	echo
	echo "Installed. The phone is starting it now, and the PIN is 1234."
	echo "Until its boot partition is changed too, start it like this every time:"
	echo "  sudo fastboot boot $boot"
	echo "A normal restart tries to start Android, which may offer a factory reset."
	echo "DON'T accept it, that would erase Linux. Go back to fastboot instead."
	exit 0
fi

echo "Sent. The phone now checks it and starts Plasma Mobile. This can take a"
echo "minute or two. The PIN is 1234."
echo "For a shell on the phone: sudo picocom /dev/ttyACM0"
