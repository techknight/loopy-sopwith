#!/bin/bash
#
# Build the Loopy Sopwith ROMs.
#
# Locates the Wonderful Toolchain in either of the two places it normally
# lives (or where WONDERFUL_TOOLCHAIN says), then builds. When the source
# tree is on a Windows drive (/mnt/...), the build runs against a WSL-native
# copy instead: drvfs is slow enough that copying the tree is still faster
# than compiling on it, by a wide margin.
#
# Usage: scripts/build.sh [make args...]
#   With no arguments it is a release build, and also fills release/.
#   scripts/build.sh AUTOPLAY=1 builds LoopySopwith-autoplay.bin instead.
#
set -e

if [ -z "$WONDERFUL_TOOLCHAIN" ]; then
    for d in /opt/wonderful "$HOME/wonderful"; do
        if [ -x "$d/toolchain/gcc-sh-elf/bin/sh-elf-gcc" ]; then
            WONDERFUL_TOOLCHAIN="$d"
            break
        fi
    done
fi

if [ -z "$WONDERFUL_TOOLCHAIN" ]; then
    echo "ERROR: could not find a SuperH toolchain." >&2
    echo "Run ./scripts/setup-toolchain.sh first, or set" >&2
    echo "WONDERFUL_TOOLCHAIN to your install location." >&2
    exit 1
fi

SRC="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

# GNU make; on macOS that is Homebrew's gmake.
MAKE="$(command -v gmake || command -v make)"

# The version header comes from git, which only the source tree has, so it is
# written here; it then travels with the copy.
"$MAKE" -s -C "$SRC" gen

# The ROM's name: an AUTOPLAY=1 build is LoopySopwith-autoplay*, never the
# release ROM's (see the Makefile).
SUF=
for a in "$@"; do
    [ "$a" = AUTOPLAY=1 ] && SUF=-autoplay
done

case "$SRC" in
    /mnt/*)
        WORK="$HOME/.cache/loopy-sopwith-build"
        mkdir -p "$WORK"
        # --delete, so a source file renamed or removed here does not go on
        # being compiled there (the Makefile takes its sources by wildcard).
        # obj/ is excluded, which also protects it from the delete: it is
        # what makes an incremental build incremental.
        rsync -a --delete --exclude obj/ --exclude '.git/' --exclude release/ \
              --exclude '*.bin' --exclude '*.elf' --exclude '*.sav' \
              --exclude '*.png' --exclude sopwithhost --exclude '__pycache__/' \
              "$SRC/" "$WORK/"
        "$MAKE" -C "$WORK" WONDERFUL_TOOLCHAIN="$WONDERFUL_TOOLCHAIN" "$@"
        mkdir -p "$SRC/obj"
        for f in "LoopySopwith$SUF.bin" "LoopySopwith$SUF-little-endian.bin" \
                 "obj/LoopySopwith$SUF.elf"; do
            [ -f "$WORK/$f" ] && cp "$WORK/$f" "$SRC/$f"
        done
        ;;
    *)
        "$MAKE" -C "$SRC" WONDERFUL_TOOLCHAIN="$WONDERFUL_TOOLCHAIN" "$@"
        ;;
esac

# A plain release build (no arguments) also files its ROM under release/ by
# the No-Intro convention, the version from the newest v* tag: the native
# image, and the little-endian one of the same name in
# release/LittleEndian-for-MAME/. Builds with any argument are test builds
# and leave release/ alone.
[ "$#" -eq 0 ] || exit 0
TITLE="Sopwith (Canada)"
VER="$(sed -n 's/^#define LP_VERSION "\(.*\)"$/\1/p' "$SRC/platform/lp_version.h")"
[ -n "$VER" ] || VER=v0.0
NAME="$TITLE ($VER) (Aftermarket) (Unl).bin"
LE="$SRC/release/LittleEndian-for-MAME"
mkdir -p "$LE"
# An older version's copies go, each by its name, so the folder holds one.
for f in "$SRC/release/$TITLE (v"*") (Aftermarket) (Unl).bin" \
         "$LE/$TITLE (v"*") (Aftermarket) (Unl).bin"; do
    if [ -f "$f" ] && [ "$(basename "$f")" != "$NAME" ]; then
        rm -f -- "$f"
        echo "removed the older $f"
    fi
done
cp "$SRC/LoopySopwith.bin" "$SRC/release/$NAME"
cp "$SRC/LoopySopwith-little-endian.bin" "$LE/$NAME"
echo "release/$NAME (and release/LittleEndian-for-MAME/)"
