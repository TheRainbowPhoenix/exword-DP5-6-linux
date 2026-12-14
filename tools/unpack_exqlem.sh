#!/usr/bin/env bash
# Extract the published ExQlem distribution, not just its outer ZIP.
set -euo pipefail
archive=$(realpath "$1")
destination=$(realpath -m "$2")
if [[ -e "$destination" ]]; then
    echo "Refusing to reuse an existing extraction: $destination" >&2
    exit 1
fi
mkdir -p "$(dirname "$destination")"
work=$(mktemp -d "$(dirname "$destination")/.exqlem-unpack.XXXXXX")
trap 'rm -rf "$work"' EXIT
unzip -q "$archive" -d "$work/zip"
if [[ -f "$work/zip/ExQlem-linux-x86_64.tar.gz" ]]; then
    mkdir "$work/dist"
    tar -xzf "$work/zip/ExQlem-linux-x86_64.tar.gz" -C "$work/dist"
    dist="$work/dist"
else
    # Also accept a future release ZIP containing bin/ and share/ directly.
    dist="$work/zip"
fi
for path in bin/qemu-system-sh4eb bin/spu_plugin.so; do
    if [[ ! -s "$dist/$path" ]]; then
        echo "ExQlem archive is missing $path" >&2
        find "$dist" -maxdepth 3 -type f | head -80 >&2 || true
        exit 1
    fi
done
chmod +x "$dist/bin/qemu-system-sh4eb"
if [[ ! -d "$dist/share/qemu" ]]; then
    echo 'ExQlem archive is missing share/qemu' >&2
    exit 1
fi
mv "$dist" "$destination"
ls -lh "$destination/bin/qemu-system-sh4eb" "$destination/bin/spu_plugin.so"
"$destination/bin/qemu-system-sh4eb" --version
