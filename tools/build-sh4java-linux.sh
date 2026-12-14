#!/usr/bin/env bash
# Build the original Neptune compiler + interpreter with Linux POSIX services.
set -euo pipefail
top=$(cd "$(dirname "$0")/.." && pwd)
cross=$1
out=$(realpath -m "$2")
rev=1477c90611f70b4c6e8983b5854feb90c1706472
checkout=$(realpath -m "${SH4JAVA_SOURCE:-$top/build/neptune-source}")
if [ ! -d "$checkout/.git" ]; then
    mkdir -p "$checkout"
    git -C "$checkout" init -q
    git -C "$checkout" remote add origin https://github.com/TheRainbowPhoenix/NTOS_SH4.git
    git -C "$checkout" fetch --depth 1 origin "$rev"
    git -C "$checkout" checkout --detach FETCH_HEAD
fi
test "$(git -C "$checkout" rev-parse HEAD)" = "$rev"
src="$checkout/sh4cc/java"
mkdir -p "$out/src" "$out/host" "$out/target"
cp -a "$src/vm" "$src/jc" "$out/src/"
# The upstream code equates __sh__ with Neptune. On Linux/SH it must use
# POSIX headers, filesystem, process and socket APIs instead of dir.h.
python3 - "$out/src/vm/jfile.c" <<'PY'
from pathlib import Path
import sys
p = Path(sys.argv[1])
s = p.read_text()
old = '#if (defined(__linux__) || defined(_WIN32)) && !defined(__sh__)'
assert s.count(old) == 1
p.write_text(s.replace(old, '#if defined(__linux__) || (defined(_WIN32) && !defined(__sh__))'))
PY
cp "$checkout/sh4cc/LICENSE" "$out/LICENSE"
printf '%s\n' "$rev" > "$out/UPSTREAM"
python3 "$src/mkpak.py" "$out/RT.PAK" "$src/lib/classes"
test -s "$out/RT.PAK"
flags=(-std=gnu11 -Os -w -fno-strict-aliasing -ffunction-sections -fdata-sections)
# Build one binary and invoke it under two names. Use GCC's default
# no-FPU Linux target; do not select a nonexistent multilib sysroot.
compile() {
    local cc=$1 dir=$2 lib=$3
    shift 3
    "$cc" "${flags[@]}" "$@" "-DSH4JVM_DEFLIB=\"$lib\"" \
        -DSH4JVM_SINGLE -Dmain=sh4jvm_main -c "$out/src/vm/sh4jvm.c" -o "$dir/vm.o"
    "$cc" "${flags[@]}" "$@" "-DSH4JVM_DEFLIB=\"$lib\"" \
        -DSH4JC_NOMAIN "$out/src/jc/"*.c "$top/third_party/sh4cc/linux/java-launcher.c" \
        "$dir/vm.o" -Wl,--gc-sections -lm -o "$dir/sh4java"
}
compile cc "$out/host" "$out/RT.PAK"
ln -sf sh4java "$out/host/sh4jc"
ln -sf sh4java "$out/host/sh4jvm"
"$out/host/sh4jc" -d "$out/host" "$top/third_party/sh4cc/linux/Hello.java"
test "$("$out/host/sh4jvm" -Xmx524288 -cp "$out/host" Hello)" = "Hello from SH4JC 42"
echo "SH4JC host compile and JVM run PASS"
"$out/host/sh4jc" -d "$out/host" "$top/third_party/sh4cc/linux/EchoServer.java"
"$out/host/sh4jvm" -Xmx524288 -cp "$out/host" EchoServer 127.0.0.1 > "$out/host/echo.log" 2>&1 &
echo_pid=$!
trap 'kill "$echo_pid" 2>/dev/null || true' EXIT
python3 "$top/tools/exqlem_echo_probe.py" --host 127.0.0.1 --ports 9091 --wait 10
wait "$echo_pid"
trap - EXIT
grep -Fx "SH4JC ECHO PASS" "$out/host/echo.log"
compile "${cross}gcc" "$out/target" /lib/sh4java/RT.PAK -static
"${cross}strip" -s "$out/target/sh4java"
cp "$out/target/sh4java" "$out/sh4java"
"${cross}readelf" -h -l "$out/sh4java" | tee "$out/sh4java.elf.txt"
grep -q 'big endian' "$out/sh4java.elf.txt"
grep -q 'SuperH' "$out/sh4java.elf.txt"
! grep -q INTERP "$out/sh4java.elf.txt"
ls -lh "$out/sh4java" "$out/RT.PAK"
