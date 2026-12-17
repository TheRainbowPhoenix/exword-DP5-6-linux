#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# DP10 用 Linux のビルド(WSL)。取得物・ソース・生成物は $LX に置き、リポジトリには入れない。
# 最上位の `make kernel`、`make kimg` から呼ぶ(make と同じ変数 O、LX を使う)。
# usage: [BOARD=dp10|dp5] bash linux/build.sh [toolchain|kernel|kimg|all]   (既定 BOARD=dp10、all)
#   BOARD=dp5: DATAPLUS 5(XD-A4850)。configs/dp5.fragment を使い、kernel で自己展開の zImage も作る。toolchain は dp10 と共用(sh4aeb + musl)。
#              initramfs は rootfs-dp5/(DP5 用の /init と、rootfs-dp5/busybox.fragment から作る最小の BusyBox)から作る。kimg は dp10 だけ
#              DP5_INITRAMFS=<cpio> を渡すと、その cpio を内蔵する。DP5_CMDLINE="..." を渡すと、そのコマンドラインをカーネルに内蔵する(診断用)
#   toolchain: Buildroot で sh4aeb + musl のツールチェーンと BusyBox の rootfs(cpio)を作る(初回は 1 時間前後)
#   kernel   : Linux を展開し、overlay と patches を当て、tinyconfig + configs/dp10.fragment でビルドして vmlinux.bin を作る
#   kimg     : vmlinux.bin にローダ用ヘッダを付けて $OUT/dp10.kimg を作る
# 版・取得元・チェックサムは third_party/deps.lock(一覧は third_party/DEPENDENCIES.md)から読む。
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
TOP=$(cd "$HERE/.." && pwd)
O=${O:-$TOP/build}
LX=${LX:-$O/linux}
# shellcheck source=/dev/null
. "$TOP/third_party/deps.lock"
KVER=$LINUX_VERSION
BRVER=$BUILDROOT_VERSION
SHA256_KERNEL=$LINUX_SHA256
SHA256_BUILDROOT=$BUILDROOT_SHA256
BR_OUT=$LX/out-br
BOARD=${BOARD:-dp10}
case $BOARD in
    dp10) OUT_DEFAULT=$LX/out ;;
    dp5) OUT_DEFAULT=$LX/out-dp5 ;;
    *) echo "BOARD は dp10 か dp5: $BOARD" >&2; exit 2 ;;
esac
KSRC=$LX/$BOARD/linux
OUT=${OUT:-$OUT_DEFAULT}
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin   # Windows 側の PATH(空白入り)を持ち込まない
what=${1:-all}
DP5_HW=${DP5_HW:-none}
case "$DP5_HW" in
    none) ;;
    d6600|a8500) [ "$BOARD" = dp5 ] && [ "${DP5_EXQLEM:-0}" = 0 ] || { echo "Physical profiles require BOARD=dp5 without ExQlem" >&2; exit 2; } ;;
    *) echo "Invalid DP5_HW" >&2; exit 2 ;;
esac
# Default X11 profiles remain <=8 MiB; only the explicit D6600 candidate permits 16 MiB.
if [ "${DP5_X11:-0}" = 1 ]; then
    [ "${DP5_X11_STORAGE:-1}" = 1 ] || { echo 'X11 requires file-backed applications' >&2; exit 2; }
    DP5_X11_STORAGE=1
    DP5_X11_RAM=${DP5_X11_RAM:-8}
    # Networking is the default for the experimental 4/5 MiB targets.
    case "$DP5_X11_RAM" in 4|5) DP5_USB_NET=${DP5_USB_NET:-1} ;; esac
    # Network overhead also warrants the lean kernel for the 6 MiB net profile.
    DP5_LEAN_KERNEL=0
    if [ "$DP5_X11_RAM" = 4 ] || [ "$DP5_X11_RAM" = 5 ] || { [ "$DP5_X11_RAM" = 6 ] && [ "${DP5_USB_NET:-0}" = 1 ]; }; then
        DP5_LEAN_KERNEL=1
    fi
    case "$DP5_X11_RAM" in
        4) x11_ram=0x00400000 ;;
        5) x11_ram=0x00500000 ;;
        6) x11_ram=0x00600000 ;;
        8) x11_ram=0x00800000 ;;
        16) [ "$DP5_HW" = d6600 ] || { echo "16 MiB requires physical D6600 profile" >&2; exit 2; }; x11_ram=0x01000000 ;;
        *) echo 'DP5_X11_RAM must be 4, 5, 6, 8 or explicit D6600 16' >&2; exit 2 ;;
    esac
fi
# External X11 is opt-in; its default memory budget is eight MiB.
if [ "${DP5_X11_STORAGE:-0}" = 1 ]; then
    [ "$BOARD" = dp5 ] && [ "${DP5_X11:-0}" = 1 ] || { echo "DP5_X11_STORAGE requires BOARD=dp5 DP5_X11=1" >&2; exit 2; }
    [ -z "${DP5_INITRAMFS:-}" ] || { echo "Storage profile requires generated initramfs" >&2; exit 2; }
fi

# Independent opt-in low-memory experiments.
DP5_KERNEL_GC=${DP5_KERNEL_GC:-0}
DP5_SWAP=${DP5_SWAP:-0}
for option in "$DP5_KERNEL_GC" "$DP5_SWAP"; do
    case "$option" in 0|1) ;; *) echo "Invalid experimental build flag" >&2; exit 2 ;; esac
done
if [ "$DP5_KERNEL_GC" = 1 ] || [ "$DP5_SWAP" = 1 ]; then
    [ "$BOARD" = dp5 ] && [ "${DP5_X11_STORAGE:-0}" = 1 ] || {
        echo "GC and swap experiments require DP5 storage X11" >&2; exit 2;
    }
    case "${DP5_X11_RAM:-0}" in
        4|5) ;;
        8) [ "${DP5_DESKTOP_DEV:-0}" = 1 ] && [ "$DP5_SWAP" = 0 ] || {
            echo "8 MiB GC is restricted to the desktop development profile" >&2; exit 2;
        } ;;
        *) echo "GC/swap require 4 or 5 MiB, or 8 MiB development GC" >&2; exit 2 ;;
    esac
fi
if [ "$DP5_SWAP" = 1 ] && [ "$DP5_X11_RAM" != 4 ]; then
    echo "SD swap experiment remains restricted to 4 MiB" >&2; exit 2
fi

fetch() {
    local url=$1 file=$2 sha256=$3
    [ -f "$LX/$file" ] || (mkdir -p "$LX" && curl -sSfL -o "$LX/$file" "$url")
    echo "$sha256  $LX/$file" | sha256sum -c - || { echo "sha256 mismatch: $LX/$file (delete it and retry)" >&2; exit 1; }
}

do_toolchain() {
    fetch "$BUILDROOT_URL" "buildroot-$BRVER.tar.xz" "$SHA256_BUILDROOT"
    [ -d "$LX/buildroot-$BRVER" ] || tar -C "$LX" -xf "$LX/buildroot-$BRVER.tar.xz"
    cp "$HERE/configs/buildroot_dp10_defconfig" "$LX/buildroot-$BRVER/configs/"
    mkdir -p "$BR_OUT"
    make -C "$LX/buildroot-$BRVER" O="$BR_OUT" buildroot_dp10_defconfig
    # rootfs のオーバーレイ(inittab など)は作業コピーの絶対パスが要るので、ここで足す
    echo "BR2_ROOTFS_OVERLAY=\"$HERE/rootfs-overlay\"" >> "$BR_OUT/.config"
    make -C "$BR_OUT" olddefconfig
    make -C "$BR_OUT" -j"$(nproc)"
}

# DP5 用の最小 BusyBox(rootfs-dp5/busybox.fragment)。Buildroot が取得済みの tarball から、静的リンクで作る
do_busybox_dp5() {
    BB_DIR=$LX/busybox-dp5
    BB_BIN=$BB_DIR/busybox.strip
    if [ -f "$BB_BIN" ] && [ "$BB_BIN" -nt "$HERE/rootfs-dp5/busybox.fragment" ]; then return; fi
    rm -rf "$BB_DIR"
    mkdir -p "$BB_DIR"
    local tb
    tb=$(ls "$LX/buildroot-$BRVER"/dl/busybox/busybox-*.tar.bz2 "$(readlink -f "$BR_OUT")/../buildroot-$BRVER"/dl/busybox/busybox-*.tar.bz2 2>/dev/null | head -1 || true)
    [ -n "$tb" ] || { echo "BusyBox の tarball が無い(先に bash linux/build.sh toolchain)" >&2; exit 1; }
    tar -C "$BB_DIR" -xf "$tb"
    local src cc
    src=$(ls -d "$BB_DIR"/busybox-*/)
    cc="$BR_OUT/host/bin/sh4aeb-buildroot-linux-musl-"
    (
        cd "$src"
        make ARCH=sh CROSS_COMPILE="$cc" allnoconfig > /dev/null
        # 断片の記号を一度消してから足す(allnoconfig の行と重ねない)
        grep -E '^CONFIG_' "$HERE/rootfs-dp5/busybox.fragment" | sed -e 's/=.*//' | while read -r k; do
            sed -i -e "/^# $k is not set/d" -e "/^$k=/d" .config
        done
        cat "$HERE/rootfs-dp5/busybox.fragment" >> .config
        # Enabling networking applets introduces new conditional Kconfig
        # questions (e.g. TELNETD_PORT_DEFAULT). Accept defaults, retain
        # diagnostics, and then assert the required options.
        ( set +o pipefail; yes "" | make ARCH=sh CROSS_COMPILE="$cc" oldconfig ) > "$BB_DIR/config.log" 2>&1 || {
            cat "$BB_DIR/config.log" >&2
            exit 1
        }
        for option in CONFIG_ASH_TEST CONFIG_TEST CONFIG_TEST1 CONFIG_KILL CONFIG_UMOUNT CONFIG_SYNC CONFIG_DD CONFIG_FEATURE_MOUNT_FLAGS; do
            grep -Fx "$option=y" .config
        done
        cp .config "$BB_DIR/busybox.config"
        make ARCH=sh CROSS_COMPILE="$cc" -j"$(nproc)" > "$BB_DIR/build.log" 2>&1
        "${cc}strip" -s -o "$BB_BIN" busybox
    )
    ls -l "$BB_BIN"
}

prep_kernel() {
    fetch "$LINUX_URL" "linux-$KVER.tar.xz" "$SHA256_KERNEL"
    rm -rf "$KSRC"
    mkdir -p "$(dirname "$KSRC")"
    tar -C "$(dirname "$KSRC")" -xf "$LX/linux-$KVER.tar.xz"
    mv "$(dirname "$KSRC")/linux-$KVER" "$KSRC"
    cd "$KSRC"
    for p in "$HERE"/patches/*.patch; do patch -p1 -s < "$p"; done
    cp -a "$HERE/overlay/." "$KSRC/"
    sha256sum "$HERE"/patches/*.patch > "$KSRC/.exword-patches"
}

do_kernel() {
    [ -x "$BR_OUT/host/bin/sh4aeb-buildroot-linux-musl-gcc" ] || { echo "toolchain が無い: $BR_OUT(先に bash linux/build.sh toolchain。または LX に作成済みの場所を指定)" >&2; exit 1; }
    if [ ! -d "$KSRC/arch/sh/boards/mach-$BOARD" ] ||
       [ ! -f "$KSRC/.exword-patches" ] ||
       ! sha256sum --status -c "$KSRC/.exword-patches" ||
       ! sha256sum "$HERE"/patches/*.patch | cmp -s "$KSRC/.exword-patches" -; then
        prep_kernel
    fi
    cd "$KSRC"
    # overlay だけは、展開済みのソースへも毎回同期する(開発中の再ビルド)
    cp -a "$HERE/overlay/." "$KSRC/"
    export ARCH=sh CROSS_COMPILE="$BR_OUT/host/bin/sh4aeb-buildroot-linux-musl-"
    mkdir -p "$OUT"
    # initramfs の中身。dp10 は Buildroot の rootfs(cpio)。dp5 は rootfs-dp5/ から作るファイル一覧(DP5_INITRAMFS で cpio を渡してもよい)
    INITRAMFS_SRC=$OUT/rootfs.cpio
    if [ "$BOARD" = dp5 ]; then
        if [ -n "${DP5_INITRAMFS:-}" ]; then
            cp "$DP5_INITRAMFS" "$OUT/rootfs.cpio"
        else
            INITRAMFS_SRC=$OUT/dp5-initramfs.list
            if [ -z "${DP5_BUSYBOX:-}" ]; then
                do_busybox_dp5
                DP5_BUSYBOX=$BB_BIN
            fi
            sed -e "s|@BUSYBOX@|$DP5_BUSYBOX|" -e "s|@INIT@|$HERE/rootfs-dp5/init|" "$HERE/rootfs-dp5/initramfs.list.in" > "$INITRAMFS_SRC"
            if [ "${DP5_X11:-0}" = 1 ]; then
                # X11 has a separate memory/size profile. Preserve the proven
                # C/Java and networking image on prototype/dp5-ccomp.
                X11_OUT="${DP5_X11_PREBUILT:-$LX/x11-dp5}"
                if [ -z "${DP5_X11_PREBUILT:-}" ]; then
                    # Both 4 and 5 MiB trade root colour precision for 165 KiB.
                    rgb332=0
                    case "$DP5_X11_RAM" in 4|5) rgb332=1 ;; esac
                    CCOMP_X11_RGB332="$rgb332" bash "$TOP/tools/build-ccomp-x11.sh" "$CROSS_COMPILE" "$X11_OUT"
                fi
                for app in ccomp-x11 ccapps; do
                    test -s "$X11_OUT/$app"
                    "${CROSS_COMPILE}readelf" -h "$X11_OUT/$app" | grep -q 'big endian'
                    "${CROSS_COMPILE}readelf" -h "$X11_OUT/$app" | grep -q 'sh4a-nofpu'
                done
                # BusyBox, TinyX and Xlib all live on the mounted filesystem.
                mkdir -p "$OUT/storage/DP5X11"
                install -m 0755 "$X11_OUT/ccomp-x11" "$OUT/storage/DP5X11/CCSERVER.BIN"
                install -m 0755 "$X11_OUT/ccapps" "$OUT/storage/DP5X11/CCAPPS.BIN"
                install -m 0755 "$DP5_BUSYBOX" "$OUT/storage/DP5X11/BUSYBOX.BIN"
                if [ "${DP5_USB_NET:-0}" = 1 ]; then
                    "${CROSS_COMPILE}gcc" -Os -static -ffunction-sections -fdata-sections -Wl,--gc-sections \
                        "$HERE/rootfs-dp5/usb-probe.c" -o "$OUT/storage/DP5X11/USBPROBE.BIN"
                    "${CROSS_COMPILE}strip" -s "$OUT/storage/DP5X11/USBPROBE.BIN"
                fi
                if [ "${DP5_DESKTOP_DEV:-0}" = 1 ]; then
                    SH4CC_OUT="$OUT/sh4cc"
                    SH4CC_SRC="$TOP/third_party/sh4cc/linux"
                    bash "$TOP/tools/build-sh4cc-linux.sh" "$CROSS_COMPILE" "$SH4CC_OUT"
                    install -m 0755 "$SH4CC_OUT/sh4cc" "$OUT/storage/DP5X11/SH4CC.BIN"
                    install -m 0755 "$SH4CC_OUT/shlink" "$OUT/storage/DP5X11/SHLINK.BIN"
                    install -m 0644 "$SH4CC_OUT/linuxrt.obj" "$OUT/storage/DP5X11/LINUXRT.OBJ"
                    install -m 0755 "$SH4CC_SRC/cc" "$OUT/storage/DP5X11/CC.SH"
                    cp -a "$SH4CC_SRC/include" "$OUT/storage/DP5X11/INCLUDE"
                    bash "$TOP/tools/build-mqjs-linux.sh" "$CROSS_COMPILE" "$OUT/mqjs" "$X11_OUT/xlib"
                    install -m 0755 "$OUT/mqjs/mqjs" "$OUT/storage/DP5X11/MQJS.BIN"
                    install -m 0644 "$OUT/mqjs/DINO.JS" "$OUT/storage/DP5X11/DINO.JS"
                    install -m 0644 "$TOP/graphics/ccomp/x11/line.js" "$OUT/storage/DP5X11/LINE.JS"
                    install -m 0644 "$TOP/graphics/ccomp/x11/web.js" "$OUT/storage/DP5X11/WEB.JS"
                    install -m 0644 "$TOP/graphics/ccomp/x11/clock.js" "$OUT/storage/DP5X11/CLOCK.JS"
                    install -m 0644 "$TOP/graphics/ccomp/x11/netloop.sh" "$OUT/storage/DP5X11/NETLOOP.SH"
                fi
                (cd "$OUT/storage/DP5X11" && sha256sum *.BIN > SHA256.TXT)
                if [ -d "$X11_OUT/licenses" ]; then
                    cp -a "$X11_OUT/licenses" "$OUT/storage/"
                fi
                "${CROSS_COMPILE}gcc" -Os -static -ffunction-sections -fdata-sections -Wl,--gc-sections \
                    "$HERE/rootfs-dp5/storage-init.c" -o "$OUT/storage-init"
                "${CROSS_COMPILE}strip" -s "$OUT/storage-init"
                # Preserve the symlinks, but replace both ramfs executable files.
                sed -i '/^file \/bin\/busybox /d; /^file \/init /d' "$INITRAMFS_SRC"
                cat >> "$INITRAMFS_SRC" <<EOF
dir /apps 0755 0 0
dir /data 0755 0 0
file /bin/sddata $HERE/rootfs-dp5/sddata 0755 0 0
file /bin/sdtest $HERE/rootfs-dp5/sdtest 0755 0 0
file /bin/sdprobe $HERE/rootfs-dp5/sdprobe 0755 0 0
file /init $OUT/storage-init 0755 0 0
file /init-stage2 $HERE/rootfs-dp5/init 0755 0 0
slink /bin/busybox /apps/dp5x11/busybox.bin 0777 0 0
slink /bin/ccomp-x11 /apps/dp5x11/ccserver.bin 0777 0 0
slink /bin/ccapps /apps/dp5x11/ccapps.bin 0777 0 0
file /bin/x11-mount $HERE/rootfs-dp5/x11-mount 0755 0 0
EOF
                if [ "${DP5_USB_NET:-0}" = 1 ]; then
                    cat >> "$INITRAMFS_SRC" <<EOF
dir /www 0755 0 0
dir /www/cgi-bin 0755 0 0
slink /www/cgi-bin/probe /apps/dp5x11/usbprobe.bin 0777 0 0
file /bin/usbnet $HERE/rootfs-dp5/usbnet 0755 0 0
file /bin/usbnet-test $HERE/rootfs-dp5/usbnet-test 0755 0 0
EOF
                fi
                cat >> "$INITRAMFS_SRC" <<EOF
dir /tmp 01777 0 0
slink /bin/catwm ccapps 0777 0 0
slink /bin/st ccapps 0777 0 0
file /bin/x11-vi-test $HERE/rootfs-dp5/x11-vi-test 0755 0 0
file /bin/x11-memory $HERE/rootfs-dp5/x11-memory 0755 0 0
slink /bin/xprobe ccapps 0777 0 0
slink /bin/dp5-launcher ccapps 0777 0 0
file /bin/startx $HERE/rootfs-dp5/startx 0755 0 0
slink /bin/ccomp startx 0777 0 0
EOF
                if [ "${DP5_DESKTOP_DEV:-0}" = 1 ]; then
                    cat >> "$INITRAMFS_SRC" <<EOF
slink /bin/sh4cc /apps/dp5x11/sh4cc.bin 0777 0 0
slink /bin/shlink /apps/dp5x11/shlink.bin 0777 0 0
slink /bin/cc /apps/dp5x11/cc.sh 0777 0 0
slink /bin/mqjs /apps/dp5x11/mqjs.bin 0777 0 0
slink /bin/js mqjs 0777 0 0
slink /include /apps/dp5x11/include 0777 0 0
dir /lib 0755 0 0
dir /lib/sh4cc 0755 0 0
slink /lib/sh4cc/linuxrt.obj /apps/dp5x11/linuxrt.obj 0777 0 0
EOF
                fi
            elif [ "${DP5_EXQLEM:-0}" = 1 ]; then
                SH4CC_OUT="$LX/sh4cc-dp5"
                SH4CC_SRC="$TOP/third_party/sh4cc/linux"
                bash "$TOP/tools/build-sh4cc-linux.sh" "$CROSS_COMPILE" "$SH4CC_OUT"
                SH4JAVA_OUT="$LX/sh4java-dp5"
                bash "$TOP/tools/build-sh4java-linux.sh" "$CROSS_COMPILE" "$SH4JAVA_OUT"
                if [ "${DP5_USB_NET:-0}" = 1 ]; then
                    CCOMP_OUT="$LX/ccomp-dp5"
                    bash "$TOP/tools/build-ccomp-linux.sh" "$CROSS_COMPILE" "$CCOMP_OUT"
                    cat >> "$INITRAMFS_SRC" <<EOF
file /bin/ccomp-real $CCOMP_OUT/ccomp 0755 0 0
file /bin/ccomp $HERE/rootfs-dp5/ccomp 0755 0 0
slink /bin/ccompdemo ccomp-real 0777 0 0
EOF
                fi
                cat >> "$INITRAMFS_SRC" <<EOF
dir /www 0755 0 0
dir /www/cgi-bin 0755 0 0
file /www/cgi-bin/probe $HERE/rootfs-dp5/usb-probe 0755 0 0
file /bin/usbnet $HERE/rootfs-dp5/usbnet 0755 0 0
file /bin/usbnet-test $HERE/rootfs-dp5/usbnet-test 0755 0 0
file /bin/usb-echo-test $HERE/rootfs-dp5/usb-echo-test 0755 0 0
dir /tmp 01777 0 0
dir /include 0755 0 0
dir /lib 0755 0 0
dir /lib/sh4cc 0755 0 0
dir /examples 0755 0 0
file /bin/sh4cc $SH4CC_OUT/sh4cc 0755 0 0
file /bin/shlink $SH4CC_OUT/shlink 0755 0 0
file /bin/cc $SH4CC_SRC/cc 0755 0 0
file /lib/sh4cc/linuxrt.obj $SH4CC_OUT/linuxrt.obj 0644 0 0
file /include/stdio.h $SH4CC_SRC/include/stdio.h 0644 0 0
file /include/string.h $SH4CC_SRC/include/string.h 0644 0 0
file /include/unistd.h $SH4CC_SRC/include/unistd.h 0644 0 0
file /include/fcntl.h $SH4CC_SRC/include/fcntl.h 0644 0 0
file /include/stdlib.h $SH4CC_SRC/include/stdlib.h 0644 0 0
dir /include/sys 0755 0 0
dir /include/netinet 0755 0 0
file /include/sys/socket.h $SH4CC_SRC/include/sys/socket.h 0644 0 0
file /include/netinet/in.h $SH4CC_SRC/include/netinet/in.h 0644 0 0
file /examples/hello.c $SH4CC_SRC/hello.c 0644 0 0
file /examples/arrays.c $SH4CC_SRC/arrays.c 0644 0 0
file /examples/fileio.c $SH4CC_SRC/fileio.c 0644 0 0
file /examples/args.c $SH4CC_SRC/args.c 0644 0 0
file /examples/echo-server.c $SH4CC_SRC/echo-server.c 0644 0 0
file /examples/EchoServer.java $SH4CC_SRC/EchoServer.java 0644 0 0
file /examples/sh4cc-test $SH4CC_SRC/selftest.sh 0755 0 0
dir /lib/sh4java 0755 0 0
file /bin/sh4java $SH4JAVA_OUT/sh4java 0755 0 0
slink /bin/sh4jc sh4java 0777 0 0
slink /bin/sh4jvm sh4java 0777 0 0
slink /bin/javac sh4java 0777 0 0
slink /bin/java sh4java 0777 0 0
file /lib/sh4java/RT.PAK $SH4JAVA_OUT/RT.PAK 0644 0 0
file /lib/sh4java/LICENSE $SH4JAVA_OUT/LICENSE 0644 0 0
file /examples/Hello.java $SH4CC_SRC/Hello.java 0644 0 0
file /examples/sh4java-test $SH4CC_SRC/java-selftest.sh 0755 0 0
EOF
            fi
        fi
    else
        cp "$BR_OUT/images/rootfs.cpio" "$OUT/rootfs.cpio"
    fi
    make O="$OUT/kbuild" tinyconfig
    "$KSRC/scripts/kconfig/merge_config.sh" -m -O "$OUT/kbuild" "$OUT/kbuild/.config" "$HERE/configs/$BOARD.fragment" > /dev/null
    if [ "$BOARD" = dp5 ] && [ "${DP5_USB_NET:-0}" = 1 ]; then
        "$KSRC/scripts/kconfig/merge_config.sh" -m -O "$OUT/kbuild" "$OUT/kbuild/.config" "$HERE/configs/dp5-usbnet.fragment" > /dev/null
    fi
    if [ "$BOARD" = dp5 ] && [ "${DP5_X11:-0}" = 1 ]; then
        "$KSRC/scripts/kconfig/merge_config.sh" -m -O "$OUT/kbuild" "$OUT/kbuild/.config" "$HERE/configs/dp5-x11.fragment" > /dev/null
        "$KSRC/scripts/kconfig/merge_config.sh" -m -O "$OUT/kbuild" "$OUT/kbuild/.config" "$HERE/configs/dp5-x11-storage.fragment" > /dev/null
        if [ "$DP5_LEAN_KERNEL" = 1 ]; then
            "$KSRC/scripts/kconfig/merge_config.sh" -m -O "$OUT/kbuild" "$OUT/kbuild/.config" "$HERE/configs/dp5-x11-4m.fragment" > /dev/null
        fi
        "$KSRC/scripts/config" --file "$OUT/kbuild/.config" --set-val MEMORY_SIZE "$x11_ram"
        if [ "$DP5_KERNEL_GC" = 1 ]; then
            "$KSRC/scripts/config" --file "$OUT/kbuild/.config" -e EXPERT -e LD_DEAD_CODE_DATA_ELIMINATION
        fi
        if [ "$DP5_SWAP" = 1 ]; then
            "$KSRC/scripts/config" --file "$OUT/kbuild/.config" -e SWAP -d ZSWAP -d ZRAM -d HIBERNATION
        fi
    fi
    if [ "$DP5_HW" = d6600 ]; then
        "$KSRC/scripts/config" --file "$OUT/kbuild/.config" -e SH_DP5_HW_D6600 --set-val MEMORY_SIZE 0x01000000
        if [ "${DP5_X11:-0}" = 1 ]; then [ "$x11_ram" = 0x01000000 ] || { echo "D6600 X11 requires 16 MiB" >&2; exit 2; }; fi
    elif [ "$DP5_HW" = a8500 ]; then
        if [ "${DP5_X11:-0}" = 1 ]; then [ "$x11_ram" = 0x00800000 ] || { echo "A8500 physical profile requires 8 MiB" >&2; exit 2; }; fi
        "$KSRC/scripts/config" --file "$OUT/kbuild/.config" -e SH_DP5_HW_A8500 --set-val MEMORY_SIZE 0x00800000
    fi
    echo "CONFIG_INITRAMFS_SOURCE=\"$INITRAMFS_SRC\"" >> "$OUT/kbuild/.config"
    if [ "$BOARD" = dp5 ] && [ "${DP5_EXQLEM:-0}" = 1 ]; then
        # BOOT_LINK_OFFSET is a hidden Kconfig default; select a visible option.
        grep -q '^config SH_DP5_EXQLEM$' "$KSRC/arch/sh/boards/Kconfig" || {
            echo "Re-extract the kernel source to apply the updated DP5 patch" >&2
            exit 1
        }
        echo 'CONFIG_SH_DP5_EXQLEM=y' >> "$OUT/kbuild/.config"
    fi
    # Lowram must unpack the tiny uncompressed root before device initcalls.
    if [ "$BOARD" = dp5 ] && [ "${DP5_X11:-0}" = 1 ] && [ "$DP5_LEAN_KERNEL" = 1 ]; then
        DP5_CMDLINE="${DP5_CMDLINE:-console=ttyDP0 rdinit=/init dp5.x11=1 dp5.sd=1 dp5.apps=/dev/dp5sd1} initramfs_async=0 dp5.lowram=1"
        case "$DP5_X11_RAM" in 4|5) DP5_CMDLINE="$DP5_CMDLINE dp5.inlineprobe=1" ;; esac
    fi
    # DP5: ローダはコマンドラインを渡さない。DP5_CMDLINE="dp5keys.init=1" のように渡すと、カーネルに内蔵する(CMDLINE_EXTEND)。DP10 には影響しない
    if [ "$BOARD" = dp5 ] && [ -n "${DP5_CMDLINE:-}" ]; then
        sed -i -e '/^CONFIG_CMDLINE_FROM_BOOTLOADER=/d' "$OUT/kbuild/.config"
        printf 'CONFIG_CMDLINE_EXTEND=y\nCONFIG_CMDLINE="%s"\n' "$DP5_CMDLINE" >> "$OUT/kbuild/.config"
    fi
    make O="$OUT/kbuild" olddefconfig
    if [ "$DP5_HW" != none ]; then
        case "$DP5_HW" in
            d6600) opt=D6600; link=0x00800000; ram=0x01000000 ;;
            a8500) opt=A8500; link=0x00700000; ram=0x00800000 ;;
        esac
        grep -Fx "CONFIG_SH_DP5_HW_$opt=y" "$OUT/kbuild/.config"
        grep -Fx "CONFIG_BOOT_LINK_OFFSET=$link" "$OUT/kbuild/.config"
        grep -Fx "CONFIG_MEMORY_START=0x0c000000" "$OUT/kbuild/.config"
        grep -Fx "CONFIG_MEMORY_SIZE=$ram" "$OUT/kbuild/.config"
        ! grep -Fx CONFIG_SH_DP5_EXQLEM=y "$OUT/kbuild/.config" || exit 1
    fi
    if [ "$BOARD" = dp5 ] && [ "${DP5_X11_STORAGE:-0}" = 1 ]; then
        for option in SH_DP5_STORAGE SH_DP5_CCOMP BLOCK VFAT_FS UNIX UNIX98_PTYS; do
            grep -Fx "CONFIG_$option=y" "$OUT/kbuild/.config"
        done
        grep -Fx "CONFIG_MEMORY_SIZE=$x11_ram" "$OUT/kbuild/.config"
        if [ "$DP5_KERNEL_GC" = 1 ]; then
            grep -Fx CONFIG_LD_DEAD_CODE_DATA_ELIMINATION=y "$OUT/kbuild/.config"
        else
            ! grep -Fx CONFIG_LD_DEAD_CODE_DATA_ELIMINATION=y "$OUT/kbuild/.config" || exit 1
        fi
        if [ "$DP5_SWAP" = 1 ]; then
            grep -Fx CONFIG_SWAP=y "$OUT/kbuild/.config"
            ! grep -Fx CONFIG_ZSWAP=y "$OUT/kbuild/.config" || exit 1
            grep -Fx CONFIG_PAGE_SIZE_4KB=y "$OUT/kbuild/.config"
        else
            ! grep -Fx CONFIG_SWAP=y "$OUT/kbuild/.config" || exit 1
        fi
        if [ "$DP5_LEAN_KERNEL" = 1 ]; then
            grep -Fx CONFIG_SH_DP5_LOWRAM=y "$OUT/kbuild/.config"
            grep -Fx CONFIG_INITRAMFS_COMPRESSION_NONE=y "$OUT/kbuild/.config"
            ! grep -Fx CONFIG_RD_XZ=y "$OUT/kbuild/.config" || exit 1
            ! grep -Fx CONFIG_PERF_EVENTS=y "$OUT/kbuild/.config" || exit 1
            ! grep -Fx CONFIG_HAVE_HW_BREAKPOINT=y "$OUT/kbuild/.config" || exit 1
            grep -Fx CONFIG_4KSTACKS=y "$OUT/kbuild/.config"
            grep -Fx CONFIG_SCHED_STACK_END_CHECK=y "$OUT/kbuild/.config"
            ! grep -Fx CONFIG_EFI_PARTITION=y "$OUT/kbuild/.config"
            ! grep -Fx CONFIG_ETHTOOL_NETLINK=y "$OUT/kbuild/.config"
        fi
        if [ "${DP5_USB_NET:-0}" = 1 ]; then
            grep -Fx CONFIG_INET=y "$OUT/kbuild/.config"
            grep -Fx CONFIG_POSIX_TIMERS=y "$OUT/kbuild/.config"
            if [ "$DP5_LEAN_KERNEL" = 1 ]; then grep -Fx CONFIG_INET_TABLE_PERTURB_ORDER=10 "$OUT/kbuild/.config"; fi
        fi
        grep -Fx "slink /bin/kill busybox 0777 0 0" "$INITRAMFS_SRC"
        ! grep -Eq "^file /bin/(busybox|ccapps|ccomp-x11) " "$INITRAMFS_SRC" || exit 1
    fi
    make O="$OUT/kbuild" -j"$(nproc)" vmlinux
    if [ "$BOARD" = dp5 ] && [ "${DP5_X11_STORAGE:-0}" = 1 ]; then
        python3 "$TOP/tools/check_dp5_kernel_sections.py" "$OUT/kbuild/System.map" --gc "$DP5_KERNEL_GC" --swap "$DP5_SWAP" | tee "$OUT/kernel-size.json"
    fi
    "${CROSS_COMPILE}objcopy" -O binary -R .note -R .comment -S "$OUT/kbuild/vmlinux" "$OUT/vmlinux.bin"
    ls -l "$OUT/vmlinux.bin"
    if [ "$BOARD" = dp5 ]; then
        make O="$OUT/kbuild" -j"$(nproc)" zImage
        cp "$OUT/kbuild/arch/sh/boot/zImage" "$OUT/zImage"
        ls -l "$OUT/zImage"
    fi
}

do_kimg() {
    [ "$BOARD" = dp10 ] || { echo "kimg は BOARD=dp10 だけ(DP5 のローダはカーネルを zImage のまま読む)" >&2; exit 2; }
    # vmlinux.bin(objcopy -O binary)は最初の節 .empty_zero_page(= _text)から始まる。ゼロページはその先頭の 4 KiB。エントリは _stext
    local nm=${BR_OUT}/host/bin/sh4aeb-buildroot-linux-musl-nm
    local text entry text_phys
    text=$($nm "$OUT/kbuild/vmlinux" | awk '$3=="_text"{print "0x"$1}')
    entry=$($nm "$OUT/kbuild/vmlinux" | awk '$3=="_stext"{print "0x"$1}')
    text_phys=$(printf '0x%08x' $(( text & 0x1fffffff )))
    python3 "$TOP/tools/mkkimg.py" "$OUT/vmlinux.bin" "$text_phys" "$entry" "$text_phys" "${KCMDLINE:-console=tty0 rdinit=/init}" "$OUT/dp10.kimg"
}

case $what in
    toolchain) do_toolchain ;;
    kernel) do_kernel ;;
    kimg) do_kimg ;;
    all) do_toolchain; do_kernel; do_kimg ;;
    *) echo "usage: [BOARD=dp10|dp5] $0 [toolchain|kernel|kimg|all]"; exit 2 ;;
esac
