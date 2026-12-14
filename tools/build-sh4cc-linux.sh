#!/usr/bin/env bash
# Build the actual Neptune compiler/linker as static Linux SH4A programs.
set -euo pipefail
top=$(cd "$(dirname "$0")/.." && pwd)
src="$top/third_party/sh4cc"
cross=$1
out=$(realpath -m "$2")
mkdir -p "$out/host"
flags=(-std=gnu11 -Os -fsigned-char -fno-strict-aliasing -DSH4CC_LINUX_TARGET=1)
for tool in sh4cc shlink; do
    cc "${flags[@]}" -w "$src/$tool.c" -o "$out/host/$tool"
    "${cross}gcc" "${flags[@]}" -m4a-nofpu -mb -static -ffunction-sections \
        -fdata-sections -Wl,--gc-sections -w "$src/$tool.c" -o "$out/$tool"
    "${cross}strip" -s "$out/$tool"
    "${cross}readelf" -h "$out/$tool" | tee "$out/$tool.elf.txt"
    grep -q 'big endian' "$out/$tool.elf.txt"
    grep -q 'SuperH' "$out/$tool.elf.txt"
done
"$out/host/sh4cc" "$src/linux/linuxrt.c" -o "$out/linuxrt.obj"
"$out/host/sh4cc" -I "$src/linux/include" "$src/linux/hello.c" -o "$out/host/hello.obj"
"$out/host/shlink" -f linux -o "$out/host/hello" "$out/linuxrt.obj" "$out/host/hello.obj"
"${cross}readelf" -h -l "$out/host/hello" | tee "$out/host/hello.elf.txt"
python3 "$top/tools/check_sh4cc_elf.py" "$out/host/hello"
