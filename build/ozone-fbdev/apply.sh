#!/bin/sh
# Adds the fbdev Ozone platform to a Chromium checkout:
#   sh build/ozone-fbdev/apply.sh ~/chromium-kindle/src
# then set `ozone_platform_fbdev = true` in args.gn and run with
# --ozone-platform=fbdev. Safe to re-run.
set -eu
SRC=${1:?usage: apply.sh <chromium src>}
HERE=$(cd "$(dirname "$0")" && pwd)

mkdir -p "$SRC/ui/ozone/platform/fbdev"
cp "$HERE"/ui/ozone/platform/fbdev/* "$SRC/ui/ozone/platform/fbdev/"

python3 - "$SRC/ui/ozone/BUILD.gn" <<'EOF'
import sys
p = sys.argv[1]
s = open(p).read()
if "ozone_platform_fbdev" in s:
    sys.exit(0)
anchor = """if (ozone_platform_headless) {
  ozone_platforms += [ "headless" ]
"""
assert s.count(anchor) == 1, "headless block not found"
block = """# kindle patch: draw straight into /dev/fb0 (e-readers).
declare_args() {
  ozone_platform_fbdev = false
}

if (ozone_platform_fbdev) {
  ozone_platforms += [ "fbdev" ]
  ozone_platform_deps += [ "platform/fbdev" ]
}

"""
s = s.replace(anchor, block + anchor)
open(p, "w").write(s)
EOF
# Exclusive touchscreen grab (FBDEV_GRAB_TOUCH=1): on the Kindle the X server
# reads the same touchscreen and would also act on every tap.
python3 - "$SRC/ui/events/ozone/evdev/input_device_opener_evdev.cc" <<'EOF2'
import sys
p = sys.argv[1]
s = open(p).read()
if "fbdev: touchscreen" in s:
    sys.exit(0)
if "FBDEV_GRAB_TOUCH" in s:  # older version of this patch
    s = s[:s.index("  // kindle patch: take touchscreens")] + s[s.index("  return CreateConverter(params, std::move(fd), devinfo);"):]
old = """  return CreateConverter(params, std::move(fd), devinfo);
}"""
new = """  // kindle patch: take touchscreens exclusively when asked (e-readers where
  // another process, e.g. the Kindle's X server, reads the same device).
  if (devinfo.HasTouchscreen()) {
    LOG(WARNING) << "fbdev: touchscreen " << path.value() << " ("
                 << devinfo.name() << ")";
    if (getenv("FBDEV_GRAB_TOUCH") && strcmp(getenv("FBDEV_GRAB_TOUCH"), "0")) {
      if (ioctl(fd.get(), EVIOCGRAB, 1)) {
        PLOG(ERROR) << "EVIOCGRAB " << path.value();
      } else {
        LOG(WARNING) << "fbdev: grabbed " << path.value();
      }
    }
  }

  return CreateConverter(params, std::move(fd), devinfo);
}"""
assert s.count(old) == 1, "OpenInputDevice tail not found"
s = s.replace(old, new)
for inc in ("<stdlib.h>", "<string.h>", "<sys/ioctl.h>"):
    if "#include " + inc not in s:
        s = s.replace("#include <fcntl.h>\n", "#include <fcntl.h>\n#include " + inc + "\n", 1)
open(p, "w").write(s)
EOF2

# Touchscreens that report only multitouch axes (the Kindle's fts_ts panel has
# ABS_MT_POSITION_X/Y but no ABS_X/Y) were treated as generic devices and
# their touches dropped.
python3 - "$SRC/ui/events/ozone/evdev/event_device_info.cc" <<'EOF3'
import sys
p = sys.argv[1]
s = open(p).read()
if "kindle patch" in s:
    sys.exit(0)
old = """bool EventDeviceInfo::HasTouchscreen() const {
  return HasAbsXY() && HasDirect();
}"""
new = """bool EventDeviceInfo::HasTouchscreen() const {
  // kindle patch: also multitouch-only panels.
  return (HasAbsXY() || HasMTAbsXY()) && HasDirect();
}"""
assert s.count(old) == 1, "HasTouchscreen not found"
open(p, "w").write(s.replace(old, new))
EOF3

echo "fbdev platform applied to $SRC"
