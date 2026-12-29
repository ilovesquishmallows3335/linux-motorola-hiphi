#!/bin/bash
# Sends the version 9 update to the phone, which has to be waiting for it.
set -euo pipefail
cd "$(dirname "$0")"
kit=hiphi-update9.tar.gz phone=172.16.42.1
die() { echo "Error: $*" >&2; exit 1; }
[ -f $kit ] || die "$kit isn't in this folder"
dev=""
for a in /sys/class/net/*/address; do
	[ "$(cat "$a" 2>/dev/null)" = 02:00:00:00:00:02 ] && dev=$(basename "$(dirname "$a")")
done
[ -n "$dev" ] || die "the phone isn't connected over USB"
if ! ip -4 addr show dev "$dev" | grep -q 172.16.42.; then
	sudo ip link set "$dev" up
	sudo ip addr add 172.16.42.2/24 dev "$dev"
fi
if ! { exec 3<>"/dev/tcp/$phone/5000"; } 2>/dev/null; then
	die "the phone isn't waiting. Run the command for the phone first."
fi
cat $kit >&3
exec 3>&-
echo "Sent. Now watch the phone's window."
