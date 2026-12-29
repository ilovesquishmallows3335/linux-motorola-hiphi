#!/bin/sh
# Adds the version 9 kernel's drivers and Waydroid to an installed system.
# Runs on the phone. Drivers of older versions stay, so older boot images
# keep working.
set -e
cd "$(dirname "$0")"
v=7.4.0-hiphi9+
fail() { echo "Error: $*"; exit 1; }
[ "$(id -u)" = 0 ] || fail "run this as root"
[ "$(awk '$2 == "/" { t = $3 } END { print t }' /proc/mounts)" = ext4 ] ||
	fail "Linux is running from RAM, not from storage. Install it first. Nothing was changed."
[ "$(df -m / | awk 'NR == 2 { print $4 }')" -gt 1000 ] || fail "less than 1 GB is free"
echo "Adding the drivers..."
rm -rf "/lib/modules/$v.new"
cp -a "$v" "/lib/modules/$v.new"
rm -rf "/lib/modules/$v"
mv "/lib/modules/$v.new" "/lib/modules/$v"
depmod "$v"
sync
need="waydroid waydroid-openrc waydroid-nftrules swclock-offset swclock-offset-openrc"
if ! apk info -e $need > /dev/null 2>&1 || [ "$(apk info -e $need | wc -l)" -lt 5 ]; then
	echo "Installing Waydroid (needs Wi-Fi)..."
	apk update > /dev/null || fail "no internet. The drivers are in place, run this again for Waydroid."
	apk add $need
fi
rc-update -q add cgroups default
rc-update -q add waydroid-container default
sync
echo "UPDATED. Now start the phone with hiphi-live9-boot.img."
