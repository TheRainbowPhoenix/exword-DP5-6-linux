#!/usr/bin/env bash
# Build-only candidate. Never package an emulator loader as physical firmware.
set -euo pipefail
cd "$(dirname "$0")/.."
profile=${1:?d6600 or a8500}
case "$profile" in
 d6600) export DP5_X11=1 DP5_X11_STORAGE=1 DP5_X11_RAM=16 DP5_DESKTOP_DEV=1; name=d66kern.bin ;;
 a8500) export DP5_X11=0 DP5_X11_STORAGE=0 DP5_DESKTOP_DEV=0; name=a85kern.bin ;;
 *) exit 2 ;;
esac
export BOARD=dp5 DP5_HW="$profile" DP5_EXQLEM=0 DP5_USB_NET=0 DP5_SWAP=0 DP5_KERNEL_GC=0
export LX="${LX:-$PWD/build/linux}"
export OUT="$PWD/build/physical-$profile"
if [ "$profile" = d6600 ]; then
 export DP5_CMDLINE="console=ttyDP0 rdinit=/init dp5.x11=1 dp5.sd=1 dp5.apps=/dev/dp5sd1 coherent_pool=16K"
else
 export DP5_CMDLINE="console=ttyDP0 rdinit=/init"
fi
bash linux/build.sh kernel
"$LX/out-br/host/bin/sh4aeb-buildroot-linux-musl-nm" -n "$OUT/kbuild/arch/sh/boot/compressed/vmlinux" > "$OUT/compressed.nm"
python3 loader-dp5/scripts/check_layout.py --hardware "$profile" --zimage "$OUT/zImage" --nm "$OUT/compressed.nm" | tee "$OUT/layout.txt"
python3 - "$OUT/kbuild/System.map" "$profile" <<'PY'
import sys
from pathlib import Path
symbols={p[2]:int(p[0],16) for l in Path(sys.argv[1]).read_text().splitlines() if len(p:=l.split())==3}
assert (symbols['_end'] & 0x1fffffff) <= {'a8500':0x0c700000,'d6600':0x0c800000}[sys.argv[2]], 'expanded kernel overlaps staging'
PY
cp "$OUT/zImage" "$OUT/$name"
echo "Build/layout only; no physical boot approval. Do not install."
