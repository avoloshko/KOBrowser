#!/usr/bin/env bash
# Builds the release zips (on the Linux build host, after build/build.sh build):
#   bash package/build.sh [chromium out dir]
# ->  dist/kobrowser-kobo-<version>.zip    unzip onto the Kobo's USB drive
#     dist/kobrowser-kindle-<version>.zip  unzip onto the Kindle's USB drive
#     dist/SHA256SUMS
#
# Environment: WORK_DIR (Chromium checkout parent, default ~/chromium-kindle),
# FBINK_DIR (default $WORK_DIR/FBInk), RUNTIME_ROOT, STAGE_DIR.
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd)
WORK_DIR=${WORK_DIR:-$HOME/chromium-kindle}
OUT=${1:-$WORK_DIR/src/out/kindle-fbdev}
SRC=$(cd "$OUT/../.." && pwd)
FBINK_DIR=${FBINK_DIR:-$WORK_DIR/FBInk}
STAGE=${STAGE_DIR:-$WORK_DIR/stage}
RUNTIME_ROOT=${RUNTIME_ROOT:-$WORK_DIR/runtime}
VERSION=$(cat "$REPO/VERSION")
DIST=$REPO/dist
mkdir -p "$DIST"

# 1. Runtime: content_shell + its libraries (our own glibc), stripped.
BINARY=content_shell STAGE_DIR="$STAGE" RUNTIME_ROOT="$RUNTIME_ROOT" SKIP_QEMU=1 \
bash "$REPO/build/package_bundle.sh" "$OUT"

# 2. FBInk as a library, per platform.
sh "$REPO/build/eink/build.sh" "$FBINK_DIR" "$SRC" "$REPO/build/eink/out"

# 3. Zips (symlinks stored as copies: both devices' USB storage is FAT).
python3 - "$REPO" "$STAGE" "$DIST" "$VERSION" "$SRC" "$FBINK_DIR" "$RUNTIME_ROOT" <<'EOF'
import glob, hashlib, os, stat, sys, zipfile
repo, stage, dist, version, src, fbink, runtime = sys.argv[1:8]
pkg = os.path.join(repo, "package")

def add_tree(z, src_dir, dst):
    for root, dirs, files in os.walk(src_dir, followlinks=True):
        for f in sorted(files):
            path = os.path.join(root, f)
            add_file(z, path, os.path.join(dst, os.path.relpath(path, src_dir)))

def add_file(z, src_file, dst):
    st = os.stat(src_file)  # follows symlinks
    info = zipfile.ZipInfo(dst, date_time=(2026, 1, 1, 0, 0, 0))
    info.external_attr = (stat.S_IFREG | (0o755 if st.st_mode & 0o111 else 0o644)) << 16
    info.compress_type = zipfile.ZIP_DEFLATED
    with open(src_file, "rb") as fh:
        z.writestr(info, fh.read())

def licenses(z, base):
    d = f"{base}/licenses"
    add_file(z, os.path.join(repo, "LICENSE"), f"{d}/LICENSE.txt")
    add_file(z, os.path.join(repo, "THIRD_PARTY_NOTICES.md"), f"{d}/THIRD_PARTY_NOTICES.md")
    add_file(z, os.path.join(src, "LICENSE"), f"{d}/chromium/LICENSE.txt")
    for name in ("LICENSE", "COPYING"):
        p = os.path.join(fbink, name)
        if os.path.exists(p):
            add_file(z, p, f"{d}/fbink/{name}.txt")
    # The Debian packages the bundled libraries come from (glibc, NSS, ...).
    for c in sorted(glob.glob(os.path.join(runtime, "root/usr/share/doc/*/copyright"))):
        add_file(z, c, f"{d}/libraries/{os.path.basename(os.path.dirname(c))}.txt")

def runtime_files(z, base, device):
    for d in ("bin", "lib", "share"):
        add_tree(z, os.path.join(stage, d), f"{base}/{d}")
    add_file(z, os.path.join(repo, f"build/eink/out/libeink-{device}.so"), f"{base}/lib/libeink-{device}.so")
    add_file(z, os.path.join(pkg, "kobrowser/run.sh"), f"{base}/run.sh")
    add_file(z, os.path.join(pkg, "README.txt"), f"{base}/README.txt")
    add_file(z, os.path.join(repo, "VERSION"), f"{base}/VERSION")
    licenses(z, base)

def plugin(z, base):
    add_tree(z, os.path.join(pkg, "koreader/plugins/kobrowser.koplugin"),
             f"{base}/plugins/kobrowser.koplugin")

layouts = {
    "kobo": lambda z: (runtime_files(z, ".adds/kobrowser", "kobo"),
                       plugin(z, ".adds/koreader"),
                       add_file(z, os.path.join(pkg, "kobo/nm/kobrowser"), ".adds/nm/kobrowser")),
    "kindle": lambda z: (runtime_files(z, "kobrowser", "kindle"),
                         plugin(z, "koreader"),
                         add_tree(z, os.path.join(pkg, "kindle/extensions/kobrowser"), "extensions/kobrowser"),
                         add_file(z, os.path.join(pkg, "kindle/documents/KOBrowser.sh"), "documents/KOBrowser.sh")),
}
sums = []
for device, fill in layouts.items():
    name = f"kobrowser-{device}-{version}.zip"
    out = os.path.join(dist, name)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        fill(z)
    with open(out, "rb") as fh:
        sums.append(f"{hashlib.sha256(fh.read()).hexdigest()}  {name}\n")
    print(f"{out}: {os.path.getsize(out) / 1e6:.1f} MB")
with open(os.path.join(dist, "SHA256SUMS"), "w") as f:
    f.writelines(sums)
EOF
