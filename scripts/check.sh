#!/bin/bash
#
# Everything that must be green before a commit: the version header; the
# splash's art against its generator, when the two font tables it is made
# from are at hand (SPLASH_FONTS: the directory holding font_homevideo.h and
# font_publicpixel.h); the host harness's check that the autoplay ROM's run
# still wins its level, twice over; and test builds of the ROM and of the
# autoplay ROM, which leave release/ alone.
#
# Usage: scripts/check.sh
#
set -e
SRC="$(cd "$(dirname "$0")/.." && pwd)"
cd "$SRC"
MAKE="$(command -v gmake || command -v make)"   # GNU make; gmake on macOS

echo "== generated headers"
"$MAKE" -s gen
if [ -n "$SPLASH_FONTS" ]; then
    python3 tools/lp_splash_gen.py "$SPLASH_FONTS/font_homevideo.h" \
        "$SPLASH_FONTS/font_publicpixel.h" --check
else
    echo "lp_splash_art.h: not checked (SPLASH_FONTS unset)"
fi

echo "== host: the autoplay run"
"$MAKE" -s -f Makefile.host check

echo "== ROM builds"
bash scripts/build.sh rom >/dev/null
bash scripts/build.sh AUTOPLAY=1 >/dev/null
ls -l LoopySopwith.bin LoopySopwith-autoplay.bin

echo "== check.sh: all green"
