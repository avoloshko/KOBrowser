# How it works

```
 ┌──────────────── content_shell (Chromium 158, armhf) ────────────────┐
 │  Blink + V8 (--jitless)        Views window: e-reader toolbar,      │
 │  one renderer process          menu, bookmarks/history/settings     │
 │            │                                │                       │
 │            └─────── software compositing ───┘                       │
 │                              │                                      │
 │   Ozone platform "fbdev" (build/ozone-fbdev)                         │
 │   ├─ surface: copy damaged rects to /dev/fb0 (BGRA → 8-bit gray)     │
 │   ├─ e-ink refresh: libeink (FBInk) one update at a time + settle    │
 │   ├─ input: evdev touchscreen (exclusive grab), keys                 │
 │   └─ on-screen keyboard, drawn straight to the framebuffer           │
 └──────────────────────────────────────────────────────────────────────┘
        ▲ started by run.sh (KOReader plugin, NickelMenu, Kindle launcher, KUAL)
```

## Why a custom Ozone platform

Chromium's Linux UI runs on an abstraction called Ozone, with platforms for
X11, Wayland, DRM and headless. The e-readers have none of these that suit a
browser: the Kindle runs an old X server whose UI would fight the browser, and
the Kobo has nothing but a framebuffer. So the project adds a small platform,
`fbdev`, of about 2,000 lines in `build/ozone-fbdev/ui/ozone/platform/fbdev/`.

It reuses the headless platform for windows and screens (`HeadlessWindow`,
`HeadlessScreen`), and adds:

* **Drawing** (`fbdev_surface_factory.cc`). Chromium composites in software
  into a canvas per window; on each frame the damaged rectangle is copied to
  the memory-mapped framebuffer at the window's position, converting to the
  panel's format (8-bit gray on both tested devices, 16 and 32 bpp are also
  handled).
* **E-ink refresh** (same file). Copying pixels doesn't change an e-ink
  screen; the panel controller must be told to update a region, with a chosen
  waveform. That goes through `libeink`, a tiny library made from
  [FBInk](https://github.com/NiLuJe/FBInk), which knows the refresh ioctls of
  every Kindle and Kobo generation:
  * Chromium presents up to 60 frames a second, while an e-ink update takes
    hundreds of milliseconds, and updates that overlap on the panel smear. So
    page updates go through one loop: send an update for everything that
    changed, wait until the panel has finished it (`eink_wait`), repeat.
    Changes made in the meantime merge into the next update.
  * Page updates use the REAGL waveform (GL16 where unavailable).
  * Once the screen has been still for 500 ms, the area that changed gets one
    high-quality GC16 refresh, which removes leftover ghosting.
  * Keyboard keys use the fast DU waveform, directly.
* **Input** (`ozone_platform_fbdev.cc`). Chromium's own evdev code reads the
  touchscreen; the platform lists `/dev/input/event*` itself (Chromium's
  scanner relies on `fnmatch`, which the Kindle's locale breaks), maps touch
  coordinates to the screen (axis swap and mirroring per device), and
  delivers events to the topmost window, so menus and dropdowns get their
  taps. The touchscreen is grabbed exclusively (`EVIOCGRAB`), so the frozen
  system UI underneath doesn't react too.
* **Windows**. Pages always fill the screen minus the keyboard, whatever size
  content_shell asks for. Popups (menus, `<select>` dropdowns) are drawn at
  their own positions, and the area under a closed popup is repainted.
* **On-screen keyboard** (`fbdev_keyboard.cc`). It appears when a text field
  gets focus (Chromium's input method reports the text input type). It is
  drawn with Skia straight into the framebuffer, below the shrunk browser
  window. Window frames are clipped so they can't paint over it. Typing goes
  to the focused field through Chromium's input method API; Backspace and
  Enter are sent as key events.

## The toolbar and pages

`build/kindle-shell/` replaces content_shell's own window layout
(`shell_platform_delegate_views.cc`) with a toolbar laid out like the
Kindle's built-in browser: back, forward, address box, reload, menu, exit. The
icons are drawn with Skia, so no icon font is needed. The menu is an opaque,
high-contrast popup; Chromium's own Views menus are translucent and shadowed,
which e-ink renders badly.

`kindle_browser_data.cc` keeps bookmarks, history and settings as JSON in the
profile. Their pages (bookmarks, history, settings, about, legal) are plain
HTML files that work without JavaScript, because JavaScript can be switched
off in the settings. They act through links and forms: a URL such as
`bookmarks.html?del=3` runs the command when it loads, then the page is shown
again without it.

Settings take effect as follows:
* **Text size**: Chromium's default zoom level.
* **JavaScript and images**: WebKit preferences, applied to every tab.
* **Mobile sites**: an Android-style user agent applied per navigation.

## Other patches

* **PartitionAlloc without `madvise()`**: the Kobo Libra 2 kernel is built
  without it. Where `madvise` fails with `ENOSYS`, discarded memory is
  replaced with fresh anonymous pages instead, which has the same effect.
* **Multitouch-only touchscreens**: Chromium only counted a device as a
  touchscreen if it reported single-touch axes; the Kindle Paperwhite's panel
  reports only multitouch ones.

## Runtime

The zip contains the binary and a private runtime: the glibc loader and every
shared library the binary needs, taken from Debian bullseye. The devices'
own libraries are too old. `run.sh` starts the browser through that loader
(`lib/ld-linux-armhf.so.3 --library-path lib bin/content_shell`) with flags
tuned for these devices:
* single process for networking and GPU, one renderer process;
* `--jitless`;
* low-end device mode;
* no smooth scrolling;
* device scale factor 2.

It also writes a fontconfig file that maps the generic font families to the
fonts KOReader ships (Noto Sans, Noto Serif, Droid Sans Mono, Noto CJK),
because the devices have no system font configuration.
