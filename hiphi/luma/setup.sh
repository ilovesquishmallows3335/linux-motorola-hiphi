#!/bin/sh
# Downloads Luma onto the phone, next to the Linux system that is installed
# there. Runs on the phone. Nothing on that system is changed or erased:
# everything goes into /luma, and deleting that folder removes it again.
set -e
base=https://media.simplyluma.com/media/aarch64/nightly
name=luma-nightly-20261228.2-aarch64-disk.sparse
sum=fb9dc96482a004b648d5307b4d1fe7aef17d75038a70556273d65e854e0f5f0f
size=64
fail() { echo "Error: $*"; exit 1; }
here=$(cd "$(dirname "$0")" && pwd)

[ "$(id -u)" = 0 ] || fail "run this as root"
[ "$(awk '$2 == "/" { t = $3 } END { print t }' /proc/mounts)" = ext4 ] ||
	fail "Linux is running from RAM, not from storage. Nothing was changed."
command -v python3 > /dev/null || apk add python3 || fail "python3 is missing"
[ ! -e /luma/disk.raw ] || fail "/luma/disk.raw exists already. To start over, delete it first."
[ "$(df -m / | awk 'NR == 2 { print $4 }')" -gt 20000 ] || fail "Luma needs 20 GB of free space"
mkdir -p /luma
rm -f /luma/disk.part
echo "Downloading and unpacking Luma, 7.6 GB. Keep the phone on Wi-Fi and charging."
wget -q -O - "$base/$name" | python3 "$here/unsparse.py" /luma/disk.part "$sum" "$size" ||
	{ rm -f /luma/disk.part; fail "that didn't work, run this again"; }
sync
mv /luma/disk.part /luma/disk.raw
sync
echo "LUMA IS READY. Now start the phone with hiphi-luma-boot.img."
