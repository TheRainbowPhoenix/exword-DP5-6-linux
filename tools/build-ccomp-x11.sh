#!/usr/bin/env bash
# Build the embedded X server and unmodified-protocol CATWM/Xlib clients.
set -euo pipefail
top=$(cd "$(dirname "$0")/.." && pwd)
cross=$1
out=$(realpath -m "$2")
src="$top/graphics/ccomp/x11"
board="$top/linux/overlay/arch/sh/boards/mach-dp5"
azur="$top/graphics/ccomp"
sources="${CCOMP_X11_SOURCES:-$top/build/x11-src}"
tiny="$sources/tinyx"
wm="$sources/catwm"
st="$sources/st"
mkdir -p "$out"
format_flags=()
if [ "${CCOMP_X11_RGB332:-0}" = 1 ]; then
    format_flags=(-DTINYX_DP5_RGB332)
fi
test "$(git -C "$tiny" rev-parse HEAD)" = 294bc96ea5e377962c0efd2646cb5aa291a49ad8
test "$(git -C "$wm" rev-parse HEAD)" = 3b07872258a275fa013257b2c82206a6f4070e5e
test "$(git -C "$st" rev-parse HEAD)" = 223909e008bae6fce33cc1ad72e8480fc36805ca
# Native low-memory EX-word fork, pinned to an exact tested revision.
# Work from a pristine archive so repeated builds are deterministic.
rm -rf "$out/tinyx-src"
mkdir -p "$out/tinyx-src"
git -C "$tiny" archive HEAD | tar -xf - -C "$out/tinyx-src"
tiny="$out/tinyx-src"
# RGB565, fonts and resource allocation now live directly in the fork.
# CATWM upstream source stays pinned. Small target configuration only:
# smaller borders/gaps, integer master ratio, a local terminal command.
mkdir -p "$out/catwm-src"
cp "$wm/catwm.c" "$wm/config.h" "$wm/LICENCE_DWM" "$out/catwm-src/"
python3 - "$out/catwm-src" <<'PY'
from pathlib import Path
import sys
p=Path(sys.argv[1])
c=p/"config.h"
s=c.read_text().replace("MASTER_SIZE     0.6","MASTER_SIZE     0.58")
s=s.replace("BORDER_SIZE     5","BORDER_SIZE     2").replace("GAP_SIZE        5","GAP_SIZE        2")
s=s.replace('"urxvt"','"st"')
s=s.replace('"rgb:bc/57/66"','"#2bb8a3"').replace('"rgb:88/88/88"','"#557180"')
s=s.replace('static struct key keys[] = {','''static struct key keys[] = {
    { 0, XK_F1, spawn, {.com = urxvtcmd}},
    { 0, XK_F2, next_win, {NULL}},
    { 0, XK_F3, spawn, {.com = dmenucmd}},
    { 0, XK_F4, kill_client, {NULL}},''')
s=s.replace('"dmenu_run"','"dp5-launcher"')
c.write_text(s)
c=p/"catwm.c"
s=c.read_text()
# The inline geometry probe uses strcmp; do not rely on transitive headers.
s='#include <string.h>\n#include <X11/Xproto.h>\n'+s
a=s.index("unsigned long getcolor(const char* color) {")
b=s.index("\n}",a)+2
s=s[:a]+'''unsigned long getcolor(const char* color) {
    unsigned long rgb = strtoul(color + 1, NULL, 16);
    Visual *v = DefaultVisual(dis, DefaultScreen(dis));
    if(v->red_mask == 0xf800 && v->green_mask == 0x07e0 && v->blue_mask == 0x001f)
        return ((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x07e0) | ((rgb >> 3) & 0x001f);
    if(v->red_mask == 0xe0 && v->green_mask == 0x1c && v->blue_mask == 0x03)
        return ((rgb >> 16) & 0xe0) | ((rgb >> 11) & 0x1c) | ((rgb >> 6) & 0x03);
    if(v->red_mask == 0xff0000 && v->green_mask == 0xff00 && v->blue_mask == 0xff)
        return rgb;
    fprintf(stderr, "Unsupported root visual\\n"); exit(1);
}'''+s[b:]
# Report the exact startup stage, and never dereference a failed keymap allocation.
needle="KeySym *keysym = XGetKeyboardMapping(dis, ke.keycode, 1, &keysym_return);"
assert needle in s
s=s.replace(needle,needle+'\n    if (!keysym || keysym_return < 1) { if (keysym) XFree(keysym); return; }')
# Use integer master ratio: no float emulation on SH7305.
s=s.replace("master_size = sw*MASTER_SIZE;", "master_size = sw*58/100;")
s=s.replace("    // Open display   ", "    fputs(\"CATWM OPEN\\n\", stderr);\n    // Open display   ")
s=s.replace("    // Setup env", "    fputs(\"CATWM SETUP\\n\", stderr);\n    // Setup env")
s=s.replace("    // Shortcuts", "    fputs(\"CATWM GRAB KEYS\\n\", stderr);\n    // Shortcuts")
s=s.replace("keys[i].function(keys[i].arg);\n        }\n    }\n}", "keys[i].function(keys[i].arg);\n        }\n    }\n    XFree(keysym);\n}",1)
needle="XSelectInput(dis,root,SubstructureNotifyMask|SubstructureRedirectMask);"
assert needle in s
s=s.replace(needle,needle+'\n    XSync(dis,False);\n    puts("CATWM READY"); fflush(stdout);')
# X11 requests are asynchronous: launcher exit can invalidate a Window
# between a queued ConfigureWindow and its execution. Retain the WM
# connection for expected stale-window errors; other errors stay fatal.
needle="int main(int argc, char **argv) {"
assert s.count(needle)==1
s=s.replace(needle,'''static int (*dp5_previous_error)(Display *, XErrorEvent *);
static int dp5_wm_error(Display *d, XErrorEvent *e) {
    if ((e->error_code == BadWindow &&
         (e->request_code == X_ConfigureWindow ||
          e->request_code == X_ChangeWindowAttributes ||
          e->request_code == X_MapWindow ||
          e->request_code == X_SetInputFocus ||
          e->request_code == X_SendEvent)) ||
        (e->error_code == BadMatch && e->request_code == X_SetInputFocus)) {
        fprintf(stderr,"CATWM stale window %lx request %u\\n",
                e->resourceid,e->request_code);
        return 0;
    }
    return dp5_previous_error(d,e);
}
'''+needle)
needle='    // Setup env'
assert s.count(needle)==1
s=s.replace(needle,'    dp5_previous_error = XSetErrorHandler(dp5_wm_error);\n'+needle)
# Touch follows the actual X pointer into the managed window. Do not
# consume client button events; st/JS still receive real press/release.
s=s.replace("static void keypress(XEvent *e);","static void keypress(XEvent *e);\nstatic void dp5_enter(XEvent *e);")
s=s.replace("[KeyPress] = keypress,","[KeyPress] = keypress,\n    [EnterNotify] = dp5_enter,")
s=s.replace("    add_window(ev->window);","    add_window(ev->window);\n    XSelectInput(dis,ev->window,EnterWindowMask);")
needle="void maprequest(XEvent *e) {"
s=s.replace(needle,'''static void dp5_enter(XEvent *e) {
    for(client *c=head;c;c=c->next)
        if(c->win==e->xcrossing.window && c!=current) {
            current=c;
            update_current();
            break;
        }
}
'''+needle)
# Send one polite WM_DELETE_WINDOW; no forced destroy, preserve ESC in vi.
a=s.index("void kill_client() {")
b=s.index("\n}",a)+2
s=s[:a]+'''void kill_client() {
    if(current) send_kill_signal(current->win);
}'''+s[b:]
s=s.replace('XInternAtom(dis, "WM_PROTOCOLS", True)','XInternAtom(dis, "WM_PROTOCOLS", False)')
s=s.replace('XInternAtom(dis, "WM_DELETE_WINDOW", True)','XInternAtom(dis, "WM_DELETE_WINDOW", False)')
# Lowram geometry proof on the existing WM connection, not an extra
# address space/XCB connection. Host and larger guests retain xprobe.
needle="void maprequest(XEvent *e) {"
assert s.count(needle)==1
s=s.replace(needle,'''extern int dp5_probe_display(Display *, FILE *);
static void dp5_inline_probe(void) {
    static int done;
    const char *mode = getenv("DP5_X11_INLINE_PROBE");
    if (done || !mode || strcmp(mode,"1") || !head || !head->next)
        return;
    const char *path = getenv("DP5_X11_PROBE_FILE");
    char temp[256];
    if (!path || !*path) path = "/tmp/ccomp-probe.txt";
    int n = snprintf(temp,sizeof(temp),"%s.tmp",path);
    if (n < 0 || (size_t)n >= sizeof(temp)) return;
    FILE *f = fopen(temp, "w");
    if (!f) return;
    int rc = dp5_probe_display(dis, f);
    if (fclose(f)) rc = 1;
    if (!rc && !rename(temp,path))
        done = 1;
    else
        unlink(temp);
}
'''+needle)
needle="while(!bool_quit && !XNextEvent(dis,&ev)) {\n        if(events[ev.type])\n            events[ev.type](&ev);"
assert s.count(needle)==1
s=s.replace(needle,needle+"\n        dp5_inline_probe();")
c.write_text(s)
PY
# Source archives pinned to Buildroot's verified X.Org tarball hashes.
fetch() {
    local group=$1 name=$2 digest=$3
    mkdir -p "$out/downloads" "$out/deps"
    if [ ! -f "$out/downloads/$name.tar.xz" ]; then
        curl --fail --location --retry 3 "https://xorg.freedesktop.org/archive/individual/$group/$name.tar.xz" -o "$out/downloads/$name.tar.xz"
    fi
    echo "$digest  $out/downloads/$name.tar.xz" | sha256sum -c -
    if [ ! -d "$out/deps/$name" ]; then tar -C "$out/deps" -xf "$out/downloads/$name.tar.xz"; fi
}
if [ "$cross" = --host-only ]; then
    cc=cc
    proto=/usr/include
    cmake_args=()
    client_cflags=()
    client_libs=(-lX11)
    link=()
else
    # Preserve the GCC wrapper basename; do not resolve its final symlink.
    cc="$(cd "$(dirname "$cross")" && pwd)/$(basename "$cross")gcc"
    trip=$("$cc" -dumpmachine)
    prefix="$out/xlib"
    mkdir -p "$prefix"
    export CC="$cc" AR="${cc%gcc}ar" RANLIB="${cc%gcc}ranlib" STRIP="${cc%gcc}strip"
    export CFLAGS="-Os -ffunction-sections -fdata-sections"
    export CPPFLAGS="-I$prefix/include"
    export LDFLAGS="-L$prefix/lib"
    export PKG_CONFIG_LIBDIR="$prefix/lib/pkgconfig:$prefix/share/pkgconfig"
    export PKG_CONFIG_PATH=
    # Configure the protocol/header packages first (no target executables).
    fetch proto xorgproto-2025.1 56898c716c0578df8a2d828c9c3e5c528277705c0484381a81960fe1a67668e8
    fetch lib xtrans-1.6.0 faafea166bf2451a173d9d593352940ec6404145c5d1da5c213423ce4d359e92
    fetch proto xcb-proto-1.17.0 2c1bacd2110f4799f74de6ebb714b94cf6f80fb112316b1219480fd22562148c
    fetch lib libXau-1.0.12 74d0e4dfa3d39ad8939e99bda37f5967aba528211076828464d2777d477fc0fb
    fetch lib libXdmcp-1.1.5 d8a5222828c3adab70adf69a5583f1d32eb5ece04304f7f8392b6a353aa2228c
    fetch lib libxcb-1.17.0 599ebf9996710fea71622e6e184f3a8ad5b43d0e5fa8c4e407123c88a59a6d55
    fetch lib libX11-1.8.12 fa026f9bb0124f4d6c808f9aef4057aad65e7b35d8ff43951cef0abe06bb9a9a
    pkg() {
        local n=$1; shift
        (
            cd "$out/deps/$n"
            ./configure --host="$trip" --prefix="$prefix" --disable-shared --enable-static "$@"
            make -j"$(nproc)"
            make install
        ) > "$out/$n.log" 2>&1 || { tail -100 "$out/$n.log"; exit 1; }
    }
    pkg xorgproto-2025.1 --enable-legacy
    pkg xtrans-1.6.0
    (
        cd "$out/deps/xcb-proto-1.17.0"
        env -u CC -u CFLAGS -u CPPFLAGS -u LDFLAGS ./configure --prefix="$prefix" PYTHON=python3
        make install
    ) > "$out/xcb-proto.log" 2>&1 || { tail -100 "$out/xcb-proto.log"; exit 1; }
    py=$(find "$prefix" -type d -name xcbgen -print -quit)
    if [ -z "$py" ]; then py="$out/deps/xcb-proto-1.17.0/xcbgen"; fi
    test -f "$py/__init__.py"
    test -n "$py"
    export PYTHONPATH="$(dirname "$py")"
    python3 -c 'import xcbgen; print(xcbgen.__file__)'
    pkg-config --modversion xcb-proto
    pkg libXau-1.0.12
    pkg libXdmcp-1.1.5
    # libxcb's default 16 KiB queue is disproportionate for core X11.
    xcbargs=()
    xcb_help=$("$out/deps/libxcb-1.17.0/configure" --help)
    if grep -Fq -- '--with-queue-size' <<< "$xcb_help"; then
        xcbargs=(--with-queue-size=4096)
    fi
    pkg libxcb-1.17.0 --with-doxygen=no PYTHON=python3 "${xcbargs[@]}"
    # The server listens only on our owner-only local Unix socket.
    # Avoid Xau/peer-address credential discovery ONLY for the explicitly
    # configured :0 session with XAUTHORITY=/dev/null. Normal X11 clients
    # connecting elsewhere retain the original authentication behavior.
    python3 "$src/patch-xlib-local.py" "$out/deps/libX11-1.8.12"
    pkg libX11-1.8.12 --disable-loadable-i18n --disable-loadable-xcursor --disable-xkb --enable-xlocale --disable-xcms --disable-specs --disable-xf86bigfont
    proto="$prefix/include"
    cmake_args=(-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=sh4 -DCMAKE_C_COMPILER="$cc" -DCMAKE_AR="$AR" -DCMAKE_RANLIB="$RANLIB")
    client_cflags=(-I"$prefix/include")
    read -r -a client_libs <<< "$(pkg-config --static --libs x11)"
    link=(-static -Wl,--gc-sections)
fi
cmake -S "$tiny" -B "$out/tinyx-build" -G Ninja \
    -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_C_FLAGS="-Os -ffunction-sections -fdata-sections ${format_flags[*]}" \
    -DTINYX_BUILD_TESTS=OFF -DTINYX_BUILD_HEADLESS_EMBEDDER=OFF \
    -DTINYX_BUILD_WASM=OFF -DTINYX_XORGPROTO_INCLUDE_DIR="$proto" "${cmake_args[@]}" > "$out/tinyx-config.log" 2>&1 || { cat "$out/tinyx-config.log"; exit 1; }
cmake --build "$out/tinyx-build" -j"$(nproc)" > "$out/tinyx-build.log" 2>&1 || { tail -120 "$out/tinyx-build.log"; exit 1; }
lib=$(find "$out/tinyx-build" -name libtinyx.a -print -quit)
test -s "$lib"
"$cc" -std=gnu11 -Os -ffunction-sections -fdata-sections "${format_flags[@]}" -I"$tiny/include" -I"$board" -I"$azur" -I"$src" \
    "$src/server.c" "$azur/azrp.c" "$lib" -o "$out/ccomp-x11" "${link[@]}" -lm
# One statically linked Xlib shared by all three processes via the same ELF.
for client in xprobe dp5-launcher; do
    entry=${client//-/_}
    "$cc" -std=gnu11 -Os -ffunction-sections -fdata-sections "${client_cflags[@]}" \
        -Dmain="${entry}_main" -c "$src/$client.c" -o "$out/$client.o"
done
"$cc" -std=gnu11 -Os -ffunction-sections -fdata-sections -Werror=implicit-function-declaration "${client_cflags[@]}" \
    -Dmain=catwm_main -c "$out/catwm-src/catwm.c" -o "$out/catwm.o"
# Compile real historical suckless st, not the in-house cterm demo.
mkdir -p "$out/st-src"
cp "$st/st.c" "$st/config.def.h" "$st/LICENSE" "$out/st-src/"
python3 "$src/patch-st.py" "$out/st-src"
"$cc" -std=gnu99 -D_DEFAULT_SOURCE -DVERSION='"0.0-dp5"' -Os -ffunction-sections -fdata-sections "${client_cflags[@]}" \
    -Dmain=st_main -c "$out/st-src/st.c" -o "$out/st.o"
"$cc" -std=gnu11 -Os "$src/ccapps.c" "$out"/{catwm,st,xprobe,dp5-launcher}.o \
    -o "$out/ccapps" "${link[@]}" "${client_libs[@]}" -lutil
for n in catwm st xprobe dp5-launcher; do ln -sf ccapps "$out/$n"; done
if [ "$1" != --host-only ]; then
    for n in ccomp-x11 ccapps; do
        "${cc%gcc}nm" -n "$out/$n" > "$out/$n.sym.txt"
        "$STRIP" -s "$out/$n"
        "${cc%gcc}readelf" -h -l "$out/$n" > "$out/$n.elf.txt"
        grep -q 'big endian' "$out/$n.elf.txt"
        grep -q SuperH "$out/$n.elf.txt"
        ! grep -q INTERP "$out/$n.elf.txt"
    done
fi
# Retain licenses and upstream revisions for redistribution.
mkdir -p "$out/licenses"
cp "$tiny/COPYING" "$out/licenses/TinyX-COPYING"
cp "$tiny/LICENSE.md" "$out/licenses/TinyX-LICENSE.md"
cp "$wm/LICENCE_DWM" "$out/licenses/CATWM-LICENCE_DWM"
cp "$st/LICENSE" "$out/licenses/st-LICENSE"
cp "$azur/LICENSE-Azur" "$out/licenses/Azur-MIT"
if [ "$1" != --host-only ]; then
    for dep in "$out"/deps/*; do
        [ -d "$dep" ] || continue
        mkdir -p "$out/licenses/$(basename "$dep")"
        find "$dep" -maxdepth 1 -name 'COPYING*' -exec cp {} "$out/licenses/$(basename "$dep")/" \;
    done
fi
wc -c "$out"/{ccomp-x11,ccapps}
