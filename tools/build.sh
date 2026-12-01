#!/bin/sh
# Builds the debugging helpers for 32-bit ARM with Chromium's clang and sysroot
# (run on the build host):  sh tools/build.sh [chromium src]  ->  tools/out/
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=${1:-$HOME/chromium-kindle/src}
L=$SRC/third_party/llvm-build/Release+Asserts/bin
CC="$L/clang --target=arm-linux-gnueabihf -march=armv7-a -mfloat-abi=hard -mthumb --sysroot=$SRC/build/linux/debian_bullseye_armhf-sysroot -O2 -fuse-ld=lld"
mkdir -p "$HERE/out"
for t in tap lsinput; do $CC -o "$HERE/out/$t" "$HERE/$t.c"; done
for t in traptrace opentrace; do $CC -fPIC -shared -o "$HERE/out/$t.so" "$HERE/$t.c" -ldl; done
ls -l "$HERE/out"
