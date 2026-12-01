# Devices, settings and troubleshooting

## Tested devices

| Device | SoC / panel | Firmware | Notes |
| --- | --- | --- | --- |
| Kobo Libra 2 | i.MX6 SoloLite, 1 core ~1 GHz, 512 MB, 1264x1680 8bpp (`mxc_epdc_fb`) | Linux 4.1.15, KOReader 2026.07.1 | The kernel has no `madvise()`: handled by the PartitionAlloc patch. |
| Kindle Paperwhite 2024 ("PaperWhite 6") | MediaTek, 1 GB, 1272x1696 8bpp | 5.20.2.0.1, Linux 5.15 | The touch panel reports only multitouch axes, and the system locale (`en_US.utf8`) breaks the bundled glibc's pattern matching: both handled. |

Other 32-bit ARM Kindles and Kobos should work: screen updates go through
FBInk, which supports their panels, and input is plain Linux evdev. If you try
one, please report how it went.

## How it starts and stops

`run.sh` on the device starts the browser in one of two modes:

* **`run.sh run [url]`**: used by the KOReader plugin. KOReader releases the
  touchscreen and buttons; `run.sh` starts the browser and freezes KOReader
  (`SIGSTOP`) until the browser exits, then wakes it (`SIGCONT`).
* **`run.sh launch [url]`**: used by NickelMenu, the Kindle launcher shortcut
  and KUAL. It takes the screen from the system UI and gives it back
  afterwards:
  * **Kobo**: Nickel and its helpers are frozen, not killed, so the return is
    instant. The screen image is saved first and put back on exit.
  * **Kindle**: the Pillow UI is disabled and the `awesome` window manager is
    frozen; both are restored on exit.

Either way the browser grabs the touchscreen exclusively, so whatever is
frozen underneath never sees your taps.

Memory: a frozen program keeps its memory (there is no swap). Measured on the
Kobo Libra 2: KOReader about 36 MB, Nickel about 110 MB plus about 23 MB for its
helpers. With either frozen, the browser has 290-390 MB available, which is
enough with `--renderer-process-limit=1`.

## Files on the device

| | Kobo | Kindle |
| --- | --- | --- |
| Browser | `/mnt/onboard/.adds/kobrowser` | `/mnt/us/kobrowser` |
| Profile (cookies, bookmarks, history, settings) | `.adds/kobrowser/profile` | `/var/local/kobrowser` (the USB drive can't lock files) |
| Disk cache (32 MB) | `/tmp/kobrowser-cache` | `/var/tmp/kobrowser-cache` |
| Log | `/tmp/kobrowser.log` | `/var/tmp/kobrowser.log` |

Bookmarks, history and settings are plain JSON files in `<profile>/kindle/`.
The home page is also in `<profile>/kindle/home.txt`, which `run.sh` reads when
started without a URL.

## Settings for `run.sh`

Set these in the environment of `run.sh`, for example in the NickelMenu entry
or the Kindle shortcut script. The KOReader plugin passes the touch values
from KOReader's own device database.

| Variable | Default | |
| --- | --- | --- |
| `FBDEV_TOUCH_SWAP_XY` | auto | `1`/`0`: swap the touch axes. Auto: swap when the panel's orientation differs from the screen's. |
| `FBDEV_TOUCH_MIRROR_X`, `FBDEV_TOUCH_MIRROR_Y` | `0` | `1`: mirror the touch axis |
| `FBDEV_WAVEFORM` | `reagl` | e-ink waveform for page updates: `reagl` (GL16 where missing), `gl16`, `du` (fastest, ghosts), `auto` |
| `FBDEV_SETTLE_MS` | `500` | after the screen has been still this long, refresh the changed area in full quality; `0` turns it off |
| `FBDEV_GRAB_TOUCH` | `1` | `0`: don't take the touchscreen exclusively (testing only: the UI underneath also gets taps) |
| `FBDEV_DEBUG_INPUT` | unset | `1`: log every touch event to the log |
| `FBDEV_BAR` | unset | `1`: a minimal bar drawn by the platform layer (Close page / Keyboard / Exit), for builds without the toolbar |
| `KOBROWSER_SCALE` | `2` | device scale factor (zoom of the whole UI) |
| `KOBROWSER_FLAGS` | | extra Chromium command-line flags |
| `KOBROWSER_PROFILE` | see above | profile directory |
| `KOBROWSER_PRELOAD` | | a library to preload (debugging, see `tools/`) |

## Troubleshooting

**Nothing reacts to touch.** Check the log for
`fbdev: touchscreen /dev/input/eventN` and `fbdev: grabbed`. If neither
appears, the panel wasn't recognised; run with `FBDEV_DEBUG_INPUT=1` and open
an issue with the log and the output of `cat /proc/bus/input/devices`.

**Taps land in the wrong place.** Set `FBDEV_TOUCH_SWAP_XY`,
`FBDEV_TOUCH_MIRROR_X` and `FBDEV_TOUCH_MIRROR_Y`.

**Ghosting or smearing.** Try `FBDEV_WAVEFORM=gl16`; for more speed and more
ghosting, `du`.

**The browser closes right after starting.** Usually memory: close other apps
(and on a Kobo started from NickelMenu, Nickel's 110 MB stay in use). The log
ends with the reason.

**Kindle: database lock warnings in the log** (`leveldb ... LOCK`). Known,
harmless for browsing; some site data may not persist between sessions.

## Known limitations

* No video or audio (codecs are not built in), no PDF viewer, no downloads,
  no printing.
* Portrait only. The KOReader plugin switches to portrait while the browser
  runs.
* The power button and sleep aren't handled: exit the browser before putting
  the device to sleep.
* JavaScript runs without a JIT (`--jitless`) to save memory, so script-heavy
  sites are slow.
* One page at a time; links opening new windows stack on top.
