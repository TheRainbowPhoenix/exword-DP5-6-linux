#!/usr/bin/env bash
set -euo pipefail
cross=$1
out=$2
xlib=$3
top=$(cd "$(dirname "$0")/.." && pwd)
fork="$top/build/mqjs-src/edelweiss"
engine="$top/build/mqjs-src/engine"
test "$(git -C "$fork" rev-parse HEAD)" = e90728ea6aa797c94d24daadad01dd18a9dd77fc
test "$(git -C "$engine" rev-parse HEAD)" = 7dbcb772e3370951dda120de9ce38a749b5ca6eb
mkdir -p "$out"
python3 "$top/tools/prepare-mqjs-linux.py" "$fork" "$engine" "$out"
cc -O2 -D_GNU_SOURCE -I"$engine" "$out/port_stdlib.c" "$engine/mquickjs_build.c" -lm -o "$out/rom-builder"
python3 "$fork/tools/make_stdlib.py" generate "$out/rom-builder" "$out/mqjs_stdlib.h" "$out/mquickjs_atom.h"
export PKG_CONFIG_LIBDIR="$xlib/lib/pkgconfig:$xlib/share/pkgconfig"
export PKG_CONFIG_PATH=
read -ra xlibs <<< "$(pkg-config --static --libs x11)"
"$cross"gcc -std=gnu11 -D_GNU_SOURCE -Os -static -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I"$out" -I"$engine" -I"$xlib/include" \
    "$top/graphics/ccomp/x11/mqjs-linux.c" "$out/mquickjs.c" \
    "$engine/dtoa.c" "$engine/libm.c" "$engine/cutils.c" \
    -L"$xlib/lib" "${xlibs[@]}" -lm -o "$out/mqjs"
"$cross"strip -s "$out/mqjs"
"$cross"readelf -h "$out/mqjs" | grep -q 'big endian'
"$cross"readelf -h "$out/mqjs" | grep -q 'sh4a-nofpu'
