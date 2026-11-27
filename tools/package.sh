#!/bin/sh
# Packages a Unix build into <out-dir>/<asset-name>.tar.gz.
# The archive holds the binary (as $APP_NAME), LICENSE and README.md at its root.
# Missing LICENSE/README.md produce a warning; a missing binary is fatal.
#
# Usage: tools/package.sh <asset-name> <binary> <out-dir>
#   e.g. tools/package.sh gpulse-linux-x64 build/unix/gpulse dist
set -eu

APP_NAME="${APP_NAME:-gpulse}"

if [ "$#" -ne 3 ]; then
    echo "usage: $0 <asset-name> <binary> <out-dir>" >&2
    exit 2
fi

asset="$1"
binary="$2"
out="$3"

if [ ! -f "$binary" ]; then
    echo "error: binary not found: $binary" >&2
    exit 1
fi

root="$(cd "$(dirname "$0")/.." && pwd)"

mkdir -p "$out"
out_abs="$(cd "$out" && pwd)"

stage="$(mktemp -d)"
trap 'rm -rf "$stage"' EXIT
trap 'exit 1' HUP INT TERM

cp "$binary" "$stage/$APP_NAME"
chmod 755 "$stage/$APP_NAME"

for name in LICENSE README.md; do
    if [ -f "$root/$name" ]; then
        cp "$root/$name" "$stage/$name"
        chmod 644 "$stage/$name"
    else
        echo "warning: $name not found; packaging without it" >&2
    fi
done

archive="$out_abs/$asset.tar.gz"
rm -f "$archive"
# List the staged files explicitly so they sit at the archive root (no "./" prefix).
(
    cd "$stage"
    set --
    for f in "$APP_NAME" LICENSE README.md; do
        if [ -f "$f" ]; then
            set -- "$@" "$f"
        fi
    done
    # COPYFILE_DISABLE keeps macOS bsdtar from adding AppleDouble ._ entries.
    COPYFILE_DISABLE=1 tar -czf "$archive" "$@"
)

echo "wrote $archive"
