#!/usr/bin/env bash
# Builds KOBrowser (Chromium content_shell with the framebuffer Ozone
# platform) for 32-bit armhf Kindles and Kobos, and packages it.
#
# Host: Linux x86-64, ~120 GB free disk, 16+ GB RAM (32 GB recommended for the
# ThinLTO link), git, python3, curl. A full build takes several hours; after
# that, rebuilding the browser's own files takes 1-2 minutes.
#
# Usage:
#   build/build.sh [all|fetch|sync|patch|gen|build|package]...
#
#   fetch    depot_tools + Chromium checkout (no history) in $WORK_DIR
#   sync     check out $CHROMIUM_REF, sync dependencies, install the armhf sysroot
#   patch    apply this project's changes to the checkout (safe to re-run)
#   gen      write src/out/$OUT_NAME/args.gn from build/args.gn, run gn
#   build    compile content_shell
#   package  release zips in dist/ (runtime bundle, libeink, launchers)
#   all      all of the above (default)
#
# Environment:
#   WORK_DIR      checkout location            (default: ~/chromium-kindle)
#   CHROMIUM_REF  Chromium release tag         (default: the tested one below)
#   OUT_NAME      GN output dir under src/out  (default: kindle-fbdev)
#   FBINK_DIR     FBInk checkout for libeink   (default: $WORK_DIR/FBInk, cloned if missing)
#   INSTALL_DEPS=1  also run Chromium's install-build-deps.sh --arm (needs sudo)
set -euo pipefail

# macOS: Chromium's toolchain for Linux targets runs only on Linux, so the
# build runs in a Linux VM. With OrbStack (https://orbstack.dev) this script
# re-runs itself in the x86-64 machine $BUILD_VM (default kindle-build), which
# sees this repository at the same path. Variables you set are passed along.
if [ "$(uname -s)" = Darwin ]; then
    BUILD_VM=${BUILD_VM:-kindle-build}
    if ! command -v orb >/dev/null 2>&1; then
        echo "build.sh: on macOS the build runs in a Linux VM. Install OrbStack and" >&2
        echo "  orb create --arch amd64 ubuntu:24.04 $BUILD_VM" >&2
        echo "or run build/build.sh inside any x86-64 Linux VM (see docs/BUILDING.md)." >&2
        exit 1
    fi
    repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
    envs=()
    for v in WORK_DIR CHROMIUM_REF OUT_NAME FBINK_DIR FBINK_REF INSTALL_DEPS; do
        if [ -n "${!v:-}" ]; then envs+=("$v=${!v}"); fi
    done
    echo "build.sh: running in OrbStack machine '$BUILD_VM'" >&2
    exec orb run -m "$BUILD_VM" env ${envs[@]+"${envs[@]}"} bash "$repo/build/build.sh" "$@"
fi

# The release this project is tested with. Other releases may need the
# patches in build/ adjusted (they edit a few Chromium files in place).
TESTED_REF=158.0.8127.88
FBINK_REF=${FBINK_REF:-bab62e96716ef978dab52048eb4d1c79a8eecfa7}  # tested FBInk commit

SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO_DIR=$(cd "$SCRIPT_DIR/.." && pwd)
WORK_DIR=${WORK_DIR:-$HOME/chromium-kindle}
CHROMIUM_REF=${CHROMIUM_REF:-$TESTED_REF}
OUT_NAME=${OUT_NAME:-kindle-fbdev}
SRC_DIR=$WORK_DIR/src
OUT_DIR=$SRC_DIR/out/$OUT_NAME
DEPOT_TOOLS=$WORK_DIR/depot_tools
FBINK_DIR=${FBINK_DIR:-$WORK_DIR/FBInk}

log() { printf '\033[1;34m[build]\033[0m %s\n' "$*"; }
die() { printf '\033[1;31m[build] %s\033[0m\n' "$*" >&2; exit 1; }

check_host() {
    [ "$(uname -s)" = Linux ] || die "build on a Linux host (a VM or container is fine)"
    [ "$(uname -m)" = x86_64 ] || die "Chromium's toolchain is published for x86-64 Linux hosts only"
    for t in git python3 curl; do command -v "$t" >/dev/null || die "missing host tool: $t"; done
    mkdir -p "$WORK_DIR"
}

depot_tools() {
    if [ ! -x "$DEPOT_TOOLS/gclient" ]; then
        log "cloning depot_tools"
        git clone --depth 1 https://chromium.googlesource.com/chromium/tools/depot_tools.git "$DEPOT_TOOLS"
    fi
    export PATH="$DEPOT_TOOLS:$PATH"
}

fetch_src() {
    cd "$WORK_DIR"
    if [ ! -d "$SRC_DIR/.git" ]; then
        log "fetching Chromium (no history; ~30 GB)"
        fetch --nohooks --no-history chromium
    fi
    # Hooks then also download the ARM sysroot and toolchain pieces.
    grep -q "target_cpu" .gclient || echo 'target_cpu = ["arm"]' >> .gclient
}

sync_src() {
    cd "$SRC_DIR"
    log "checking out $CHROMIUM_REF"
    git fetch --depth 1 origin "+refs/tags/$CHROMIUM_REF:refs/tags/$CHROMIUM_REF"
    git checkout -f "tags/$CHROMIUM_REF"
    local commit
    commit=$(git rev-parse HEAD)
    cd "$WORK_DIR"
    # Pin src to the exact commit: dependencies are synced for this release and
    # gclient doesn't re-fetch src (slow on a shallow checkout).
    gclient sync -D --force --reset --no-history --nohooks --revision "src@$commit"
    gclient runhooks
    cd "$SRC_DIR"
    if [ "${INSTALL_DEPS:-0}" = 1 ]; then
        sudo ./build/install-build-deps.sh --arm --no-prompt --no-chromeos-fonts
    fi
    python3 build/linux/sysroot_scripts/install-sysroot.py --arch=arm
}

patch_src() {
    [ -d "$SRC_DIR/.git" ] || die "no checkout in $SRC_DIR (run fetch and sync first)"
    log "applying the framebuffer platform (build/ozone-fbdev)"
    sh "$SCRIPT_DIR/ozone-fbdev/apply.sh" "$SRC_DIR"
    log "applying the e-reader toolbar (build/kindle-shell)"
    sh "$SCRIPT_DIR/kindle-shell/apply.sh" "$SRC_DIR"
    log "applying the PartitionAlloc fix for kernels without madvise (build/patches)"
    python3 "$SCRIPT_DIR/patches/apply_pa_no_madvise.py" "$SRC_DIR"
}

# gn normally loads the whole build graph from //, which pulls in //chrome and
# features whose asserts fire with extensions/printing/... disabled. A small
# root that only depends on content_shell avoids that. It is set in src/.gn
# (not only on the gn command line) because some build steps run their own
# nested `gn desc`. Undo with: git -C src checkout .gn
GN_ROOT_DIR=kindle_root
GN_MARK_BEGIN="# >>> kobrowser build/build.sh (content_shell-only graph)"
GN_MARK_END="# <<< kobrowser"
write_gn_root() {
    mkdir -p "$SRC_DIR/$GN_ROOT_DIR"
    cat > "$SRC_DIR/$GN_ROOT_DIR/BUILD.gn" <<EOF
# Generated by kobrowser build/build.sh.
group("$GN_ROOT_DIR") {
  testonly = true
  deps = [ "//content/shell:content_shell" ]
}
EOF
    local dotfile="$SRC_DIR/.gn"
    # Drop a root set by earlier versions of this script.
    local old
    for old in chromium-kindle; do
        if grep -qF "# >>> $old" "$dotfile"; then
            sed -i "/^# >>> $old/,/^# <<< $old/d" "$dotfile"
        fi
    done
    if ! grep -qF "$GN_MARK_BEGIN" "$dotfile"; then
        {
            printf '\n%s\n' "$GN_MARK_BEGIN"
            printf 'root = "//%s"\n' "$GN_ROOT_DIR"
            printf 'root_patterns = [ "//%s:*" ]\n' "$GN_ROOT_DIR"
            printf '%s\n' "$GN_MARK_END"
        } >> "$dotfile"
        log "src/.gn: build graph rooted at //$GN_ROOT_DIR"
    fi
}

gen() {
    cd "$SRC_DIR"
    write_gn_root
    mkdir -p "$OUT_DIR"
    cp "$SCRIPT_DIR/args.gn" "$OUT_DIR/args.gn"
    log "gn gen $OUT_DIR"
    gn gen "$OUT_DIR" --root-target="//$GN_ROOT_DIR" --root-pattern="//$GN_ROOT_DIR:*"
}

build() {
    cd "$SRC_DIR"
    [ -f "$OUT_DIR/args.gn" ] || die "no $OUT_DIR/args.gn (run gen first)"
    log "autoninja -C $OUT_DIR content_shell"
    autoninja -C "$OUT_DIR" content_shell
    local bin="$OUT_DIR/content_shell"
    file -b "$bin" | grep -q 'ARM, EABI5' || die "$bin is not an ARM EABI5 binary"
    log "OK: $bin ($(du -h "$bin" | cut -f1))"
}

package() {
    if [ ! -d "$FBINK_DIR/.git" ]; then
        log "cloning FBInk (for libeink)"
        git clone https://github.com/NiLuJe/FBInk.git "$FBINK_DIR"
        git -C "$FBINK_DIR" checkout "$FBINK_REF"
        git -C "$FBINK_DIR" submodule update --init --recursive
    fi
    WORK_DIR=$WORK_DIR FBINK_DIR=$FBINK_DIR bash "$REPO_DIR/package/build.sh" "$OUT_DIR"
}

check_host
depot_tools
steps=("$@")
[ ${#steps[@]} -gt 0 ] || steps=(all)
for step in "${steps[@]}"; do
    case "$step" in
        fetch) fetch_src ;;
        sync) sync_src ;;
        patch) patch_src ;;
        gen) gen ;;
        build) build ;;
        package) package ;;
        all) fetch_src; sync_src; patch_src; gen; build; package ;;
        *) die "unknown step: $step (fetch|sync|patch|gen|build|package|all)" ;;
    esac
done
