#!/usr/bin/env bash
# Build the emulator-only D01 with the distro SuperH compiler.
set -euo pipefail
cd "$(dirname "$0")/.."
out=$(realpath -m "${1:-build/exqlem-loader}")
mkdir -p "$out"
cross=${CROSS_COMPILE:-sh4-linux-gnu-}
cc="${cross}gcc"
objcopy="${cross}objcopy"
nm="${cross}nm"
d=loader-dp5/src
s=loader/stage1
flags=(-mb -m4a-nofpu -ffreestanding -fno-builtin -fno-pic -fno-pie
       -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables
       -fleading-underscore -DDP5_EXQLEM=1)
link=(-nostdlib -static -no-pie -Wl,--build-id=none)
"$cc" "${flags[@]}" "${link[@]}" -Wl,-T,"$d/stub.ld" -o "$out/stub.elf" "$d/stub.S"
"$objcopy" -O binary -j .text "$out/stub.elf" "$out/stub.bin"
"$cc" "${flags[@]}" -std=gnu17 -O2 -Wall -Wextra -Wno-main \
    -fno-tree-loop-distribute-patterns -Iinclude -I"$d" \
    "-DSTUB_BIN=\"$out/stub.bin\"" \
    "$d/dp5ld.c" "$d/arch.S" "$d/stub_blob.S" "$s/loader_start.S" "$s/font5x7.c" \
    "${link[@]}" -Wl,-T,"$s/loader.ld" -Wl,-Map,"$out/dp5ld.map" -o "$out/dp5ld.elf"
"$objcopy" -O binary -j .text "$out/dp5ld.elf" "$out/text.bin"
"$objcopy" -O binary -j .data "$out/dp5ld.elf" "$out/data.bin"
"$nm" -n "$out/dp5ld.elf" > "$out/dp5ld.nm"
"${cross}objdump" -d "$out/dp5ld.elf" > "$out/dp5ld.dis"
python3 tools/exqlem_package.py d01 "$out"
