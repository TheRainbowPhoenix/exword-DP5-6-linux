#!/usr/bin/env bash
# Build the emulator D01 or guarded physical candidate with CP-dockercross's bare-metal SH4A compiler.
set -euo pipefail
cd "$(dirname "$0")/.."
out=$(realpath -m "${1:-build/exqlem-loader}")
mkdir -p "$out"
cross=${CROSS_COMPILE:-sh4a_nofpueb-elf-}
cc="${cross}gcc"
objcopy="${cross}objcopy"
nm="${cross}nm"
target=$("$cc" -dumpmachine)
case "$target" in
    sh4a_nofpueb*elf|sh4aeb*elf) ;;
    *) echo "Expected big-endian bare-metal SH4A ELF compiler, got $target" >&2; exit 1 ;;
esac
"$cc" --version | tee "$out/compiler.txt"
printf '%s\n' "$target" | tee -a "$out/compiler.txt"
version=$("$cc" -dumpfullversion)
test "${version%%.*}" -ge 14
d=loader-dp5/src
s=loader/stage1
profile=${DP5_HW:-none}
case "$profile" in
    none) profileflag=-DDP5_EXQLEM=1 ;;
    d6600) profileflag=-DDP5_HW_D6600=1 ;;
    a8500) profileflag=-DDP5_HW_A8500=1 ;;
    *) echo "unknown hardware profile" >&2; exit 2 ;;
esac
flags=(-mb -m4a-nofpu -ffreestanding -fno-builtin -fno-pic -fno-pie
       -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables
       -fleading-underscore "$profileflag")
# Deliberately do not enable DP5_HW_STAGE_VERIFIED in this build script.
# Freestanding link, no Hollyhock/newlib startup or SDK runtime.
# Use the project's own linker scripts and explicit big-endian BFD link.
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
"${cross}readelf" -h "$out/dp5ld.elf" | tee "$out/elf-header.txt"
grep -q 'big endian' "$out/elf-header.txt"
if [ "${EXQLEM_COMPILE_ONLY:-0}" != 1 ]; then
    python3 tools/exqlem_package.py d01 "$out"
fi
