#!/bin/bash
# Builds the two programs of luma/bin that are not scripts, static for arm64.
# hexagonrpcd is https://github.com/linux-msm/hexagonrpc (GPL-3.0-or-later) with
# the patches of https://github.com/aaronsb/sm-x800-linux in ../sensors.
set -e
here=$(cd "$(dirname "$0")" && pwd); up=$(dirname "$here")
cc=${CROSS_COMPILE-aarch64-linux-gnu-}gcc
$cc -O2 -Wall -static -s -o "$here/bin/camgrab" "$up/camera/camgrab.c"
d=$(mktemp -d); trap 'rm -rf "$d"' EXIT
git clone -q https://github.com/linux-msm/hexagonrpc "$d/h"
cd "$d/h"; git checkout -q 598b591
git apply "$up"/sensors/000*.patch
sed -i 's/"4" },/"0" },/; s/"SM-X800"/"motorola edge 30 pro"/; s/"gts8pwifi"/"hiphi"/' hexagonrpcd/sns_registry.c
$cc -O2 -w -static -s -D_GNU_SOURCE -Iinclude -Ihexagonrpcd -Ilibhexagonrpc -o "$here/bin/hexagonrpcd" \
	hexagonrpcd/*.c hexagonrpcd/interface/*.c libhexagonrpc/*.c libhexagonrpc/interface/*.c
