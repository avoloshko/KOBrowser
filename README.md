# KOBrowser

**A real web browser for Kindle and Kobo e-readers.** It opens the modern
sites that the built-in browsers can't, because it is built on current
Chromium (Blink + V8, version 158). It draws straight to the e-ink screen,
and has its own on-screen keyboard, a toolbar like the Kindle's own browser,
bookmarks, history and settings. Runs on jailbroken Kindles and on Kobos with
KOReader or NickelMenu, and starts from KOReader, KUAL, the Kindle launcher or
NickelMenu.

<p>
<img src="docs/images/kindle-wikipedia.png" width="240" alt="Wikipedia on a Kindle Paperwhite">
<img src="docs/images/kobo-menu.png" width="240" alt="The toolbar menu on a Kobo Libra 2">
<img src="docs/images/kobo-keyboard.png" width="240" alt="The on-screen keyboard on a Kobo Libra 2">
</p>

## Features

* **Modern web**: current Chromium, so sites that need a modern browser work.
* **Draws directly to the e-ink framebuffer**: no X server, no Amazon or
  Kobo browser underneath. Screen updates go through
  [FBInk](https://github.com/NiLuJe/FBInk), one at a time with the REAGL
  waveform, plus a clean-up refresh when the screen settles.
* **Toolbar**: back, forward, address/search box, reload, menu, exit.
* **Menu**: browser settings, bookmarks, bookmark this page, history, about,
  legal.
* **Settings**: home page, text size (100-200%), JavaScript on/off, images
  on/off, mobile or desktop sites, clear cookies and cache, clear history.
* **On-screen keyboard**: opens for any text field (web pages and the address
  box).
* **Several ways to start it**:
  * KOReader plugin (Kindle and Kobo): Tools → KOBrowser;
  * Kindle launcher shortcut (KPP Mods "Apps" tab, library), and KUAL;
  * Kobo NickelMenu.
* **Comes back where you left off**: KOReader, Nickel and the Kindle UI are
  paused while the browser runs, not restarted.

## Supported devices

| Device | Status |
| --- | --- |
| Kobo Libra 2 | Tested |
| Kindle Paperwhite (2024, "PaperWhite 6"), firmware 5.20 | Tested |
| Other 32-bit ARM Kindles and Kobos (i.MX, MediaTek, Allwinner) | Expected to work, untested |

Requirements:
* **Kindle**: jailbroken.
* **Kobo**: KOReader or NickelMenu installed.
* **Both**:
  * about 170 MB of storage;
  * 512 MB RAM or more (the browser uses about 300 MB while running);
  * Wi-Fi.

See [docs/DEVICES.md](docs/DEVICES.md) for device notes, settings you can
tune and troubleshooting.

## Install

Download the zip for your device from the
[Releases](../../releases) page:

* **Kobo**: `kobrowser-kobo-<version>.zip`
* **Kindle**: `kobrowser-kindle-<version>.zip`

Connect the e-reader over USB and unzip the file into the root of its drive,
merging folders when asked. Then eject the drive.

| | Kobo | Kindle |
| --- | --- | --- |
| Browser | `.adds/kobrowser/` | `kobrowser/` |
| KOReader plugin | `.adds/koreader/plugins/kobrowser.koplugin/` | `koreader/plugins/kobrowser.koplugin/` |
| Launchers | `.adds/nm/kobrowser` (NickelMenu) | `documents/KOBrowser.sh` (launcher/library), `extensions/kobrowser/` (KUAL) |

Restart KOReader once so it loads the plugin.

## Use

* **Start it**:
  * from KOReader: **Tools → KOBrowser → Open home page / Open URL…**;
  * Kobo without KOReader: NickelMenu → **KOBrowser**;
  * Kindle without KOReader: **KOBrowser** in the KPP Mods Apps tab or
    the library, or KUAL → **KOBrowser**.
* **Type an address**: tap the address box and type a web address, or words
  to search.
* **Popup windows**: a link that opens a new window covers the page; **←**
  on its first page closes it.
* **Exit**: **✕** returns you to where you started.

## Build it yourself

The browser is upstream Chromium plus a few files and patches in `build/`. A
first build needs a Linux x86-64 machine (or VM), about 120 GB of disk and
several hours; after that, rebuilding the parts this project changes takes
1-2 minutes.

```sh
git clone <this repository> kobrowser && cd kobrowser
build/build.sh            # fetch, sync, patch, gen, build, package -> dist/*.zip
```

See [docs/BUILDING.md](docs/BUILDING.md) for details and the development
loop, and [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for how it works.

## Repository layout

```
build/
  build.sh            the whole build: checkout, patches, gn, ninja, packaging
  args.gn             GN build arguments
  ozone-fbdev/        the framebuffer platform (ui/ozone/platform/fbdev) + its patches
  kindle-shell/       the e-reader toolbar, menu, bookmarks/history/settings (content_shell)
  patches/            PartitionAlloc fix for kernels without madvise()
  eink/               libeink: FBInk as a small dlopen()-able library
  package_bundle.sh   collects the binary and every library it needs
package/
  build.sh            builds the release zips
  kobrowser/run.sh     the launcher on the device (system UI handover, flags)
  koreader/           KOReader plugin
  kindle/, kobo/      Kindle shortcut + KUAL extension, NickelMenu entry
tools/                on-device debugging helpers (tap injector, crash tracer, ...)
```

## License

The code in this repository is released under the [BSD 3-Clause license](LICENSE),
the same license as Chromium: use it, change it and build on it.

The release zips also contain Chromium and system libraries under their own
licenses, and `libeink`, which links FBInk and is therefore GPL-3.0. See
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

This project is not affiliated with Google, Amazon, Rakuten Kobo or the
KOReader project. Kindle and Kobo are trademarks of their owners.
