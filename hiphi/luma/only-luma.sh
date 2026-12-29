#!/bin/sh
# Runs in Luma on the phone. Deletes the other Linux system from the phone's
# storage, keeps Luma as it is and gives it the space.
set -e
data=/run/luma-hiphi/data
fail() { echo "Error: $*"; exit 1; }
[ "$(id -u)" = 0 ] || fail "run this as root"
grep -q '^ID=luma$' /etc/os-release || fail "this isn't Luma. Nothing was changed."
[ "$(awk -v d=$data '$2 == d { t = $3 } END { print t }' /proc/mounts)" = ext4 ] ||
	fail "the phone's storage isn't at $data. Nothing was changed."
[ -f $data/luma/disk.raw ] || fail "Luma isn't on this storage. Nothing was changed."
loop=$(findmnt -no SOURCE /sysroot | sed 's/\[.*//')
[ "$(losetup -nO BACK-INO "$loop" | tr -d ' ')" = "$(stat -c %i $data/luma/disk.raw)" ] ||
	fail "Luma isn't running from $data/luma/disk.raw. Nothing was changed."
if [ "$1" != yes ]; then
	echo "This deletes from the phone:"
	ls -A $data | grep -vx -e luma -e lost+found | tr '\n' ' '
	echo; printf 'Everything in the other Linux system is lost. Type DELETE to go on: '
	read -r answer
	[ "$answer" = DELETE ] || fail "cancelled, nothing was changed"
fi
cd $data
find . -xdev -mindepth 1 -maxdepth 1 ! -name luma ! -name lost+found -exec rm -rf --one-file-system {} +
find luma -mindepth 1 -maxdepth 1 ! -name disk.raw -exec rm -rf {} +
sync
# Leave a little room so that the storage itself never fills up
free=$(($(stat -f -c '%a * %S' .)))
size=$((($(stat -c '%b * %B' luma/disk.raw) + free) / 1073741824 - 8))
now=$(($(stat -c %s luma/disk.raw) / 1073741824))
if [ $size -gt $now ]; then
	truncate -s ${size}G luma/disk.raw
	losetup -c "$loop"
	resize2fs "$loop" > /dev/null 2>&1 || echo "Luma grows at its next start"
fi
sync
echo; ls -A $data; df -h /sysroot | tail -n 1
echo "ONLY LUMA IS LEFT"
