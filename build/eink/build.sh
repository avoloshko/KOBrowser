#!/bin/sh
# Builds libeink-kobo.so and libeink-kindle.so (FBInk MINIMAL + einkshim.c)
# for 32-bit ARM:
#   sh build/eink/build.sh [FBInk checkout] [chromium src] [out dir]
#
# By default it uses Chromium's clang and armhf sysroot (what the releases
# use: the result only needs the glibc bundled with the browser). Set
# EINK_TOOLCHAIN=gnu to use a system arm-linux-gnueabihf-gcc instead (CI: a
# build check without a Chromium checkout).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
FBINK=${1:-$HOME/FBInk}
SRC=${2:-$HOME/chromium-kindle/src}
OUT=${3:-$HERE/out}

if [ "${EINK_TOOLCHAIN:-chromium}" = gnu ]; then
    CC="arm-linux-gnueabihf-gcc -march=armv7-a -mfpu=neon -mfloat-abi=hard -fPIC"
    AR=arm-linux-gnueabihf-ar
    RANLIB=arm-linux-gnueabihf-ranlib
    STRIP=arm-linux-gnueabihf-strip
    LDFLAGS=""
else
    L=$SRC/third_party/llvm-build/Release+Asserts/bin
    CC="$L/clang --target=arm-linux-gnueabihf -march=armv7-a -mfpu=neon -mfloat-abi=hard --sysroot=$SRC/build/linux/debian_bullseye_armhf-sysroot -fPIC"
    AR="$L/llvm-ar"
    RANLIB="$L/llvm-ar s"
    STRIP="$L/llvm-strip"
    LDFLAGS="-fuse-ld=lld"
fi

[ -d "$FBINK" ] || git clone --recursive https://github.com/NiLuJe/FBInk.git "$FBINK"
mkdir -p "$OUT"
for T in KOBO KINDLE; do
    t=$(echo $T | tr A-Z a-z)
    (cd "$FBINK" && make clean >/dev/null 2>&1 &&
     make staticlib MINIMAL=1 $T=1 CC="$CC" AR="$AR" RANLIB="$RANLIB" \
          CFLAGS="-O2 -fPIC" >/dev/null)
    # shellcheck disable=SC2086  # CC and LDFLAGS hold several words
    $CC -O2 -shared -fvisibility=hidden $LDFLAGS -Wl,--exclude-libs,ALL \
        -I"$FBINK" -o "$OUT/libeink-$t.so" "$HERE/einkshim.c" "$FBINK/Release/libfbink.a" -lm
    "$STRIP" "$OUT/libeink-$t.so"
    echo "built $OUT/libeink-$t.so ($(wc -c < "$OUT/libeink-$t.so") bytes)"
done
