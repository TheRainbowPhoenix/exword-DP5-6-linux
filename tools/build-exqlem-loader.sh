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
# Ubuntu's SH Linux GCC selects unavailable shelf_linux on -mb links.
# Like Neptune, assemble big-endian objects and drive BFD ld -EB directly.
ld="${cross}ld"
"$cc" "${flags[@]}" -c "$d/stub.S" -o "$out/stub.o"
"$ld" -EB -T "$d/stub.ld" -o "$out/stub.elf" "$out/stub.o"
"$objcopy" -O binary -j .text "$out/stub.elf" "$out/stub.bin"
objects=()
for src in "$d/dp5ld.c" "$d/arch.S" "$d/stub_blob.S" "$s/loader_start.S" "$s/font5x7.c"; do
    obj="$out/$(basename "${src%.*}").o"
    "$cc" "${flags[@]}" -std=gnu17 -O2 -Wall -Wextra -Wno-main \
        -fno-tree-loop-distribute-patterns -Iinclude -I"$d" \
        "-DSTUB_BIN=\"$out/stub.bin\"" -c "$src" -o "$obj"
    objects+=("$obj")
done
"$ld" -EB -T "$s/loader.ld" -Map "$out/dp5ld.map" \
    -o "$out/dp5ld.elf" "${objects[@]}"
"$objcopy" -O binary -j .text "$out/dp5ld.elf" "$out/text.bin"
"$objcopy" -O binary -j .data "$out/dp5ld.elf" "$out/data.bin"
"$nm" -n "$out/dp5ld.elf" > "$out/dp5ld.nm"
"${cross}objdump" -d "$out/dp5ld.elf" > "$out/dp5ld.dis"
python3 tools/exqlem_package.py d01 "$out"
