#!/bin/sh
# kindle patch: content_shell with an e-reader toolbar (back, forward, address,
# reload, menu with bookmarks/history/settings, exit):
#   sh build/kindle-shell/apply.sh ~/chromium-kindle/src
# Safe to re-run.
set -eu
SRC=${1:?usage: apply.sh <chromium src>}
HERE=$(cd "$(dirname "$0")" && pwd)

for f in shell_platform_delegate_views.cc kindle_browser_data.cc kindle_browser_data.h; do
    cmp -s "$HERE/content/shell/browser/$f" "$SRC/content/shell/browser/$f" ||
        cp "$HERE/content/shell/browser/$f" "$SRC/content/shell/browser/$f"
done

python3 - "$SRC/content/shell/BUILD.gn" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
if "kindle_browser_data.cc" in s:
    sys.exit(0)
anchor = '        "browser/shell_platform_delegate_views.cc",\n'
assert s.count(anchor) == 1, "views delegate source not found"
s = s.replace(anchor, anchor + '        "browser/kindle_browser_data.cc",\n'
                               '        "browser/kindle_browser_data.h",\n')
open(p, "w").write(s)
PY
