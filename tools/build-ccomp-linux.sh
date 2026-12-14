#!/usr/bin/env bash
set -euo pipefail
top=$(cd "$(dirname "$0")/.." && pwd)
cross=$1
out=$2
src="$top/graphics/ccomp"
board="$top/linux/overlay/arch/sh/boards/mach-dp5"
mkdir -p "$out/host"
args=(-std=gnu11 -O2 -Wall -Wextra -I"$board" -I"$src" "$src/ccomp.c" "$src/azrp.c" "$src/keyboard.c")
cc "${args[@]}" -o "$out/host/ccomp"
"$out/host/ccomp" --selftest "$out/host" | tee "$out/host/selftest.txt"
if [ "$cross" = --host-only ]; then exit 0; fi
"${cross}gcc" "${args[@]}" -static -ffunction-sections -fdata-sections -Wl,--gc-sections -o "$out/ccomp"
"${cross}strip" -s "$out/ccomp"
"${cross}readelf" -h -l "$out/ccomp" | tee "$out/ccomp.elf.txt"
grep -q 'big endian' "$out/ccomp.elf.txt"
grep -q SuperH "$out/ccomp.elf.txt"
! grep -q INTERP "$out/ccomp.elf.txt"
