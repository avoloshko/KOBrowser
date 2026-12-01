#!/usr/bin/env bash
# Stages the cross-compiled browser with its private runtime: the bundled glibc
# loader and every NEEDED library, taken from pinned Debian packages (the
# devices' own glibc is too old). package/build.sh zips the stage.
#
# Usage: build/package_bundle.sh [OUT_DIR]
#
# Environment:
#   OUT_DIR        GN output dir with content_shell (default: ~/chromium-kindle/src/out/kindle-fbdev)
#   SYSROOT        armhf sysroot (default: src/build/linux/debian_*_armhf-sysroot)
#   STAGE_DIR      staging dir (default: build/stage)
#   RUNTIME_ROOT   where the Debian runtime packages are downloaded and unpacked
#   FONT_DIRS      colon-separated dirs of .ttf/.otf to embed under share/fonts (optional;
#                  run.sh also uses KOReader's fonts at runtime)
#   NO_STRIP=1     keep symbols
#   BINARY         content_shell (default)
#   SKIP_QEMU=1    skip the emulated loader check (qemu-arm)
#
# Layout of the stage:
#   bin/content_shell         the browser
#   bin/content_shell.sh      subprocess wrapper (/proc/self/exe is the loader)
#   bin/*.pak, icudtl.dat, *.bin
#   lib/ld-linux-armhf.so.3   bundled glibc loader + every NEEDED .so (recursively)
#   lib/<data files>          symlinks to ../bin/* (Chromium resolves data relative to /proc/self/exe)
set -euo pipefail
[ "${BASH_VERSINFO[0]}" -ge 4 ] || { echo "package_bundle.sh needs bash >= 4 (run it on the Linux build host)" >&2; exit 1; }

SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO_DIR=$(cd "$SCRIPT_DIR/.." && pwd)
OUT_DIR=${1:-${OUT_DIR:-$HOME/chromium-kindle/src/out/kindle-fbdev}}
OUT_DIR=$(cd "$OUT_DIR" && pwd)
SRC_DIR=$(cd "$OUT_DIR/../.." && pwd)
STAGE=${STAGE_DIR:-$SCRIPT_DIR/stage}
BINARY=${BINARY:-content_shell}

log() { printf '\033[1;34m[package]\033[0m %s\n' "$*"; }
die() { printf '\033[1;31m[package] %s\033[0m\n' "$*" >&2; exit 1; }

if [ -z "${SYSROOT:-}" ]; then
    SYSROOT=$(ls -d "$SRC_DIR"/build/linux/debian_*_arm*-sysroot 2>/dev/null | head -n1 || true)
fi
[ -n "${SYSROOT:-}" ] && [ -d "$SYSROOT" ] || die "armhf sysroot not found; set SYSROOT"
[ -f "$OUT_DIR/$BINARY" ] || die "$OUT_DIR/$BINARY not found"

LLVM_BIN=$SRC_DIR/third_party/llvm-build/Release+Asserts/bin
pick_tool() {
    for t in "$@"; do
        if command -v "$t" >/dev/null 2>&1; then command -v "$t"; return 0; fi
        if [ -x "$LLVM_BIN/$t" ]; then echo "$LLVM_BIN/$t"; return 0; fi
    done
    return 1
}
READELF=$(pick_tool arm-linux-gnueabihf-readelf llvm-readelf readelf) || die "no readelf"
STRIP=$(pick_tool arm-linux-gnueabihf-strip llvm-strip) || die "no ARM-capable strip (arm-linux-gnueabihf-strip or llvm-strip)"

# Chromium's sysroot is link-only: sysroot_creator.py (strip_sections) removes
# all code from its .so files, so they crash if executed. The runtime libraries
# therefore come from the real Debian packages of the same pinned snapshot,
# verified against the Release signature (Chromium's keyring.gpg) and the
# Packages SHA256 sums.
SYSROOT_SCRIPTS=$SRC_DIR/build/linux/sysroot_scripts
SYSROOT_RELEASE=$(basename "$SYSROOT" | sed -n 's/^debian_\([a-z]*\)_.*/\1/p')
PKG_LIST=$SYSROOT_SCRIPTS/generated_package_lists/$SYSROOT_RELEASE.armhf
# glibc, NSS and everything content_shell links (X11 client libraries, D-Bus,
# gbm, ...). The devices have some of these, but the bundle never uses theirs.
RUNTIME_PACKAGES=${RUNTIME_PACKAGES:-libc6 libgcc-s1 libexpat1 libnspr4 libnss3 libsqlite3-0
    libx11-6 libxcb1 libxau6 libxdmcp6 libbsd0 libmd0 libxext6 libxfixes3
    libxrandr2 libxrender1 libxdamage1 libxcomposite1 libdbus-1-3 libsystemd0 liblzma5
    libzstd1 liblz4-1 libgcrypt20 libgpg-error0 libgbm1 libdrm2 libwayland-server0 libffi7}
RUNTIME_ROOT=${RUNTIME_ROOT:-$(dirname "$SRC_DIR")/runtime}

fetch_runtime() {
    [ -f "$PKG_LIST" ] || die "package list $PKG_LIST not found"
    command -v curl >/dev/null && command -v gpgv >/dev/null && command -v dpkg-deb >/dev/null \
        || die "need curl, gpgv and dpkg-deb to fetch runtime packages"
    local urls="" p u
    for p in $RUNTIME_PACKAGES; do
        u=$(grep -E "/${p}_[^/]*_armhf\.deb$" "$PKG_LIST" | head -n1)
        [ -n "$u" ] || die "runtime package $p not listed in $PKG_LIST"
        urls+="$u"$'\n'
    done
    if [ -f "$RUNTIME_ROOT/.packages" ] && [ "$(cat "$RUNTIME_ROOT/.packages")" = "$urls" ]; then
        log "runtime packages already extracted in $RUNTIME_ROOT"
        return 0
    fi
    rm -rf "$RUNTIME_ROOT"
    mkdir -p "$RUNTIME_ROOT/dl" "$RUNTIME_ROOT/root"
    local dl=$RUNTIME_ROOT/dl base
    base=$(printf '%s' "$urls" | head -n1 | sed 's#/pool/.*##')
    : > "$dl/Packages"
    local dist rel_sha
    # The sysroot takes a few packages from backports (e.g. libsystemd0 ~bpo11).
    for dist in "$SYSROOT_RELEASE" "$SYSROOT_RELEASE-updates" "$SYSROOT_RELEASE-backports"; do
        log "verifying $dist Release signature"
        curl -fsSL --retry 3 -o "$dl/Release" "$base/dists/$dist/Release" || continue
        curl -fsSL --retry 3 -o "$dl/Release.gpg" "$base/dists/$dist/Release.gpg"
        gpgv --keyring "$SYSROOT_SCRIPTS/keyring.gpg" "$dl/Release.gpg" "$dl/Release" >/dev/null 2>&1 \
            || die "bad signature on $dist Release"
        rel_sha=$(awk '/^SHA256:/{s=1;next} /^[^ ]/{s=0} s && $3=="main/binary-armhf/Packages.xz"{print $1}' "$dl/Release")
        [ -n "$rel_sha" ] || die "no Packages.xz checksum in $dist Release"
        curl -fsSL --retry 3 -o "$dl/Packages.xz" "$base/dists/$dist/main/binary-armhf/Packages.xz"
        echo "$rel_sha  $dl/Packages.xz" | sha256sum -c --quiet - || die "Packages.xz checksum mismatch ($dist)"
        xz -dc "$dl/Packages.xz" >> "$dl/Packages"
        echo >> "$dl/Packages"
    done
    local fname want deb
    while read -r u; do
        [ -n "$u" ] || continue
        fname=${u#"$base/"}
        want=$(awk -v f="$fname" 'BEGIN{RS=""; FS="\n"} {
                   fn=""; sh="";
                   for (i=1;i<=NF;i++) { if ($i ~ /^Filename: /) fn=substr($i,11); if ($i ~ /^SHA256: /) sh=substr($i,9) }
                   if (fn==f) { print sh; exit } }' "$dl/Packages")
        [ -n "$want" ] || die "$fname not found in signed Packages index"
        deb=$dl/$(basename "$u")
        log "fetching $(basename "$u")"
        curl -fsSL --retry 3 -o "$deb" "$u"
        echo "$want  $deb" | sha256sum -c --quiet - || die "checksum mismatch for $(basename "$u")"
        dpkg-deb -x "$deb" "$RUNTIME_ROOT/root"
    done <<< "$urls"
    printf '%s' "$urls" > "$RUNTIME_ROOT/.packages"
}
fetch_runtime
RT=$RUNTIME_ROOT/root

LIB_DIRS=(
    "$RT/lib/arm-linux-gnueabihf"
    "$RT/usr/lib/arm-linux-gnueabihf"
    "$RT/usr/lib/arm-linux-gnueabihf/nss"
    "$RT/lib"
    "$RT/usr/lib"
    "$OUT_DIR"
)

# A shared object with no code: a sysroot link stub.
is_stub() {
    ! "$READELF" -SW "$1" 2>/dev/null | awk '$2==".text" || $3==".text" {found=1} END{exit !found}'
}

find_lib() {
    local d
    for d in "${LIB_DIRS[@]}"; do
        if [ -e "$d/$1" ]; then echo "$d/$1"; return 0; fi
    done
    return 1
}

is_elf() { [ "$(head -c 4 "$1" | od -An -c | tr -d ' ')" = '177ELF' ]; }

needed() { "$READELF" -d "$1" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\].*/\1/p'; }

rm -rf "$STAGE"
mkdir -p "$STAGE/bin" "$STAGE/lib" "$STAGE/share/fonts"

log "staging $BINARY + data files from $OUT_DIR"
cp -L "$OUT_DIR/$BINARY" "$STAGE/bin/"
DATA_FILES=()
for f in icudtl.dat v8_context_snapshot.bin snapshot_blob.bin "$OUT_DIR"/*.pak; do
    f=$(basename "$f")
    if [ -f "$OUT_DIR/$f" ]; then
        cp -L "$OUT_DIR/$f" "$STAGE/bin/"
        DATA_FILES+=("$f")
    fi
done
[ -f "$STAGE/bin/icudtl.dat" ] || die "icudtl.dat missing from $OUT_DIR"
if [ -f "$OUT_DIR/locales/en-US.pak" ]; then
    mkdir -p "$STAGE/bin/locales"
    cp -L "$OUT_DIR/locales/en-US.pak" "$STAGE/bin/locales/"
fi
log "data files: ${DATA_FILES[*]}"

# Recursively resolve NEEDED libraries (BFS).
declare -A SEEN=()
QUEUE=("$STAGE/bin/$BINARY")
# dlopen()ed at runtime, never listed in NEEDED:
#   NSS crypto/cert modules + glibc name-service modules used by getaddrinfo().
EXTRA_LIBS=(libsoftokn3.so libfreebl3.so libfreeblpriv3.so libnssckbi.so libnssdbm3.so
            libnss_files.so.2 libnss_dns.so.2 libresolv.so.2)
for extra in "${EXTRA_LIBS[@]}"; do
    if p=$(find_lib "$extra"); then
        cp -L "$p" "$STAGE/lib/$extra"
        SEEN[$extra]=1
        QUEUE+=("$STAGE/lib/$extra")
    else
        log "note: optional runtime library $extra not in sysroot"
    fi
done

while [ ${#QUEUE[@]} -gt 0 ]; do
    elf=${QUEUE[0]}
    QUEUE=("${QUEUE[@]:1}")
    for lib in $(needed "$elf"); do
        [ -n "${SEEN[$lib]:-}" ] && continue
        SEEN[$lib]=1
        case "$lib" in ld-linux*) continue ;; esac
        p=$(find_lib "$lib") || die "cannot resolve NEEDED $lib (from $(basename "$elf")) in sysroot"
        is_elf "$p" || die "$p is not an ELF file"
        cp -L "$p" "$STAGE/lib/$lib"
        QUEUE+=("$STAGE/lib/$lib")
    done
done

LDSO=$(find_lib ld-linux-armhf.so.3) || die "ld-linux-armhf.so.3 not found in sysroot"
cp -L "$LDSO" "$STAGE/lib/ld-linux-armhf.so.3"
chmod 755 "$STAGE/lib/ld-linux-armhf.so.3" "$STAGE/bin/$BINARY"

# Kindle firmware lists /usr/lib/libenvload.so in /etc/ld.so.preload. glibc's
# loader always honours that file, and libenvload pulls in the rootfs
# libstdc++ (needs GLIBC_2.35), which breaks the bundled runtime. ld.so has no option
# to skip it, so the bundled loader gets the path renamed to one of the same
# length that never exists.
PRELOAD_FROM=/etc/ld.so.preload
PRELOAD_TO=/etc/ko_no_preload
n=$(grep -c -a -o "$PRELOAD_FROM" "$STAGE/lib/ld-linux-armhf.so.3" || true)
[ "$n" = 1 ] || die "expected exactly one $PRELOAD_FROM string in ld.so, found ${n:-0}"
sed -i "s|$PRELOAD_FROM|$PRELOAD_TO|" "$STAGE/lib/ld-linux-armhf.so.3"
grep -q -a "$PRELOAD_TO" "$STAGE/lib/ld-linux-armhf.so.3" || die "ld.so preload patch failed"
log "bundled loader ignores $PRELOAD_FROM (now looks for $PRELOAD_TO)"
log "bundled $(ls "$STAGE/lib" | wc -l | tr -d ' ') libraries"

# /proc/self/exe resolves to the loader under lib/, so expose the data files there too.
for f in "${DATA_FILES[@]}"; do ln -sf "../bin/$f" "$STAGE/lib/$f"; done
[ -d "$STAGE/bin/locales" ] && ln -sf ../bin/locales "$STAGE/lib/locales"

cat > "$STAGE/bin/$BINARY.sh" <<'EOF'
#!/bin/sh
# Chromium child-process entry point (--browser-subprocess-path).
D=$(cd "$(dirname "$0")/.." && pwd)
unset LD_PRELOAD LD_LIBRARY_PATH
exec "$D/lib/ld-linux-armhf.so.3" --library-path "$D/lib" "$D/bin/@BINARY@" "$@"
EOF
sed -i "s|@BINARY@|$BINARY|" "$STAGE/bin/$BINARY.sh"
chmod 755 "$STAGE/bin/$BINARY.sh"

if [ -n "${FONT_DIRS:-}" ]; then
    IFS=: read -r -a fdirs <<< "$FONT_DIRS"
    for d in "${fdirs[@]}"; do
        find "$d" -type f \( -iname '*.ttf' -o -iname '*.otf' -o -iname '*.ttc' \) -exec cp {} "$STAGE/share/fonts/" \;
    done
    log "embedded $(ls "$STAGE/share/fonts" | wc -l | tr -d ' ') font files"
fi

if [ "${NO_STRIP:-0}" != 1 ]; then
    log "stripping with $(basename "$STRIP")"
    for f in "$STAGE/bin/$BINARY" "$STAGE"/lib/*.so*; do
        [ -L "$f" ] && continue
        case "$(basename "$f")" in ld-linux*) continue ;; esac # keep the loader pristine
        is_elf "$f" && "$STRIP" --strip-unneeded "$f"
    done
fi

log "verifying ELF architecture"
file -b "$STAGE/bin/$BINARY" | grep -q 'ARM, EABI5' || die "$BINARY is not ARM EABI5: $(file -b "$STAGE/bin/$BINARY")"
"$READELF" -A "$STAGE/bin/$BINARY" | grep -q 'Tag_ABI_VFP_args: VFP registers' || die "$BINARY is not hard-float"
for f in "$STAGE"/lib/*.so*; do
    [ -L "$f" ] && continue
    is_elf "$f" || continue
    file -b "$f" | grep -q 'ARM' || die "$(basename "$f") is not an ARM ELF"
    is_stub "$f" && die "$(basename "$f") has no .text section (a code-less sysroot stub)"
done

log "checking closure: every NEEDED entry resolves inside the bundle"
missing=0
for f in "$STAGE/bin/$BINARY" "$STAGE"/lib/*.so*; do
    [ -L "$f" ] && continue
    is_elf "$f" || continue
    for lib in $(needed "$f"); do
        [ -e "$STAGE/lib/$lib" ] || { log "MISSING: $lib (needed by $(basename "$f"))"; missing=1; }
    done
done
[ $missing = 0 ] || die "bundle is not self-contained"

if [ "${SKIP_QEMU:-0}" = 1 ]; then
    log "SKIP_QEMU=1: skipping emulated loader check"
elif command -v qemu-arm >/dev/null 2>&1; then
    # qemu-arm can hang forever inside an x86-64 VM that itself runs under
    # Rosetta (OrbStack on Apple Silicon), so the check is time-limited.
    log "qemu-arm: loader resolution check (limit ${QEMU_TIMEOUT:-60}s)"
    LDSO_LIST="$STAGE/../ldso_list.txt"
    qemu_rc=0
    # -s KILL: a crashing qemu-arm under Rosetta hangs while dumping core and ignores SIGTERM.
    timeout -s KILL "${QEMU_TIMEOUT:-60}" qemu-arm "$STAGE/lib/ld-linux-armhf.so.3" --library-path "$STAGE/lib" \
        --list "$STAGE/bin/$BINARY" > "$LDSO_LIST" 2>&1 || qemu_rc=$?
    if [ "$qemu_rc" = 124 ] || [ "$qemu_rc" = 137 ]; then
        log "qemu-arm timed out (known hang under Rosetta): skipping emulated check; the NEEDED closure check above passed"
    elif grep -q 'not found' "$LDSO_LIST"; then
        die "bundled loader could not resolve all libraries (see build/ldso_list.txt)"
    elif [ "$qemu_rc" != 0 ]; then
        log "qemu-arm exited $qemu_rc: emulated check inconclusive (see build/ldso_list.txt)"
    else
        log "qemu-arm: loader resolves all libraries from the bundle"
    fi
else
    log "qemu-arm not installed: skipping emulated loader check"
fi

log "done: staged in $STAGE"
