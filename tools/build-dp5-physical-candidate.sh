#!/usr/bin/env bash
# Build-only candidate. Never package an emulator loader as physical firmware.
set -euo pipefail
cd "$(dirname "$0")/.."
profile=${1:?d6600 or a8500}
case "$profile" in
 d6600) export DP5_X11=1 DP5_X11_STORAGE=1 DP5_X11_RAM=16 DP5_DESKTOP_DEV=1; name=d66kern.bin ;;
 a8500)
   export DP5_X11=${DP5_A8500_DESKTOP:-0} DP5_X11_RAM=8 DP5_DESKTOP_DEV=0
   export DP5_X11_STORAGE="$DP5_X11"
   case "$DP5_X11" in 0|1) ;; *) exit 2 ;; esac
   name=a85kern.bin ;;

 *) exit 2 ;;
esac
export BOARD=dp5 DP5_HW="$profile" DP5_EXQLEM=0 DP5_USB_NET=0 DP5_SWAP=0 DP5_KERNEL_GC=0
export LX="${LX:-$PWD/build/linux}"
export OUT="$PWD/build/physical-$profile"
# Never retain a previously approved named image if a later build fails.
rm -f "$OUT/$name"
if [ "$DP5_X11" = 1 ]; then
 export DP5_CMDLINE="console=ttyDP0 rdinit=/init dp5.x11=1 dp5.sd=1 dp5.apps=/dev/dp5sd1 coherent_pool=16K"
else
 export DP5_CMDLINE="console=ttyDP0 rdinit=/init"
fi
bash linux/build.sh kernel
"$LX/out-br/host/bin/sh4aeb-buildroot-linux-musl-nm" -n "$OUT/kbuild/arch/sh/boot/compressed/vmlinux" > "$OUT/compressed.nm"
python3 loader-dp5/scripts/check_layout.py --hardware "$profile" --zimage "$OUT/zImage" --nm "$OUT/compressed.nm" | tee "$OUT/layout.txt"
python3 - "$OUT/kbuild/System.map" "$profile" "$DP5_X11" <<'PY'
import sys
from pathlib import Path
symbols={p[2]:int(p[0],16) for l in Path(sys.argv[1]).read_text().splitlines() if len(p:=l.split())==3}
limit = {'a8500':0x0c700000,'d6600':0x0c800000}[sys.argv[2]]
if sys.argv[3] == '0': limit = min(limit, 0x0c200000) # legacy framebuffer
assert (symbols['_end'] & 0x1fffffff) <= limit, 'expanded kernel overlaps staging or framebuffer'
PY
cp "$OUT/zImage" "$OUT/$name"
echo "Full physical RAM configured; staging is transient, not a Linux reservation."
echo "Build/layout only; no physical boot approval. Do not install."
