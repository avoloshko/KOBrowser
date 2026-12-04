# Building

The browser is Chromium's `content_shell` built for 32-bit ARM (armhf), with
this project's framebuffer platform, toolbar and a few small patches. Everything
is driven by [`build/build.sh`](../build/build.sh).

## Requirements

* Linux x86-64 host: Chromium's toolchain for Linux targets runs only there.
  On a Mac, see below.
* About 120 GB of free disk, 16 GB RAM or more (32 GB recommended: the ThinLTO
  link is memory hungry), and many cores if you can.
* `git`, `python3`, `curl`. Chromium's other build dependencies are installed by
  `INSTALL_DEPS=1` (uses `sudo` and apt).

Time: fetching the source takes about an hour on a fast connection. The first
full build took 4.5 hours on 13 cores (an x86-64 VM under Rosetta on Apple
Silicon). Afterwards, rebuilding this project's own files takes 1-2 minutes.

### On a Mac

The build runs in a Linux VM; `build/build.sh` handles that for you with
[OrbStack](https://orbstack.dev). Create an x86-64 Ubuntu machine once, give
OrbStack enough memory (Settings → System, 16 GB or more), and run the script
from your Mac terminal as usual:

```sh
orb create --arch amd64 ubuntu:24.04 kindle-build
INSTALL_DEPS=1 build/build.sh          # runs inside 'kindle-build'
```

On macOS the script re-runs itself in that machine, which sees this repository
at the same path. `BUILD_VM` names a different machine; `WORK_DIR`,
`CHROMIUM_REF`, `OUT_NAME`, `FBINK_DIR` and `INSTALL_DEPS` are passed along.
The Chromium checkout lives inside the VM (default `~/chromium-kindle` there),
not on the Mac's disk, because file access across the VM boundary is much
slower. Any other Linux VM works too: clone the repository inside it and run
the script there.

## Full build

```sh
git clone <this repository> kobrowser
cd kobrowser
INSTALL_DEPS=1 build/build.sh       # = fetch sync patch gen build package
```

The steps, which can also be run one by one (`build/build.sh gen build`):

| Step | What it does |
| --- | --- |
| `fetch` | depot_tools and a Chromium checkout without history in `$WORK_DIR` (default `~/chromium-kindle`) |
| `sync` | checks out the tested release (`158.0.8127.88`), syncs dependencies, installs the armhf sysroot |
| `patch` | copies this project's files into the checkout and applies its small patches (safe to re-run) |
| `gen` | copies [`build/args.gn`](../build/args.gn) to `src/out/kindle-fbdev/args.gn` and runs `gn gen` |
| `build` | `autoninja -C src/out/kindle-fbdev content_shell` |
| `package` | the release zips: `dist/kobrowser-{kobo,kindle}-<version>.zip` and `dist/SHA256SUMS` |

Environment variables:

| Variable | Default | |
| --- | --- | --- |
| `WORK_DIR` | `~/chromium-kindle` | where Chromium, depot_tools, FBInk and the staging area live |
| `KOBROWSER_REF` | `158.0.8127.88` | Chromium release tag. Others may need the patches adjusted. |
| `OUT_NAME` | `kindle-fbdev` | output directory under `src/out` |
| `FBINK_DIR` | `$WORK_DIR/FBInk` | FBInk checkout (cloned at the tested commit if missing) |
| `INSTALL_DEPS` | `0` | `1`: run Chromium's `install-build-deps.sh --arm` during `sync` |

## What `patch` changes in Chromium

All changes are applied by scripts that are safe to run again:

| File(s) | Change | Script |
| --- | --- | --- |
| `ui/ozone/platform/fbdev/` (new) | the framebuffer Ozone platform: drawing, e-ink refresh, touch input, on-screen keyboard | `build/ozone-fbdev/apply.sh` |
| `ui/ozone/BUILD.gn` | adds the `ozone_platform_fbdev` build argument and platform | same |
| `ui/events/ozone/evdev/input_device_opener_evdev.cc` | exclusive touchscreen grab (`FBDEV_GRAB_TOUCH=1`), so the system UI underneath doesn't also get the taps | same |
| `ui/events/ozone/evdev/event_device_info.cc` | treat multitouch-only panels (e.g. Kindle Paperwhite's) as touchscreens | same |
| `content/shell/browser/shell_platform_delegate_views.cc` | replaced: the e-reader toolbar and menu | `build/kindle-shell/apply.sh` |
| `content/shell/browser/kindle_browser_data.{h,cc}` (new), `content/shell/BUILD.gn` | bookmarks, history, settings and their pages | same |
| `base/allocator/partition_allocator/.../page_allocator_internals_posix.h` | works on kernels built without `madvise()` (Kobo Libra 2) | `build/patches/apply_pa_no_madvise.py` |
| `.gn`, `kindle_root/BUILD.gn` (new) | a build graph rooted at `content_shell` only (avoids `//chrome`) | `build/build.sh gen` |

To undo everything: `git -C src checkout . && git -C src clean -fd ui/ozone/platform/fbdev kindle_root content/shell/browser/kindle_browser_data.*`.

## Development loop

The project's sources live in this repository; the scripts copy them into the
Chromium checkout. After editing anything under `build/`:

```sh
build/build.sh patch build      # copies changed files, rebuilds (1-2 minutes)
```

Only changed files are copied, so ninja rebuilds just what changed.

To try a build on a device without making a release, strip the binary and copy
it over the installed one (the device must be on Wi-Fi with SSH access, e.g.
KOReader's SSH server on the Kobo on port 2222, or USBNetwork/jobman on the
Kindle):

```sh
L=~/chromium-kindle/src/third_party/llvm-build/Release+Asserts/bin
$L/llvm-strip -o /tmp/content_shell ~/chromium-kindle/src/out/kindle-fbdev/content_shell
scp /tmp/content_shell root@<kobo>:/mnt/onboard/.adds/kobrowser/bin/content_shell   # Kobo
scp /tmp/content_shell root@<kindle>:/mnt/us/kobrowser/bin/content_shell            # Kindle
```

`package/kobrowser/run.sh` and the KOReader plugin can be copied the same way;
they are used as they are.

Useful while developing:

* **Log**: `/tmp/kobrowser.log` (Kobo), `/var/tmp/kobrowser.log` (Kindle).
* **DevTools**: the browser listens on `127.0.0.1:9222` on the device. Tunnel it
  with `ssh -L 9222:127.0.0.1:9222 root@<device>`, then open
  `http://localhost:9222` on your computer.
* **Input log**: `FBDEV_DEBUG_INPUT=1` logs every touch event reaching the
  browser, with screen coordinates.
* **Debugging tools**: see [`tools/`](../tools/README.md): a touch injector, a
  crash tracer that works without core dumps, and a file-open tracer.

## libeink

`build/eink/build.sh` builds `libeink-kobo.so` and `libeink-kindle.so` from
FBInk (MINIMAL build, one per platform) and `build/eink/einkshim.c`, using
Chromium's clang and sysroot. `build/build.sh package` runs it. To build it
alone:

```sh
sh build/eink/build.sh ~/chromium-kindle/FBInk ~/chromium-kindle/src build/eink/out
```

## Packaging

`build/build.sh package` (or `package/build.sh <out dir>`):

1. `build/package_bundle.sh` stages the binary with its data files and a
   private runtime: the glibc loader and every shared library it needs, taken
   from pinned Debian bullseye packages (the devices' own glibc is too old).
2. `build/eink/build.sh` builds libeink.
3. The stage, libeink, `run.sh`, the KOReader plugin, the launchers, `VERSION`
   and the license texts are zipped in each device's folder layout.

## Continuous integration

Two GitHub Actions workflows live in `.github/workflows/`:

* **`ci.yml`** runs on every push and pull request, in a few minutes:
  * builds libeink for Kobo and Kindle from FBInk source with a standard ARM
    cross-compiler, and checks its exported functions;
  * checks the shell scripts (shellcheck), the KOReader plugin's Lua syntax, the
    Python and JSON files, and that `VERSION` has a `CHANGELOG.md` section.
* **`release.yml`** builds the release zips on free runners, started by a
  `v*` tag or by hand (Actions → Release build → Run workflow). A full build
  takes 12-14 hours on a 4-core runner and a job may run 6, so it is a chain of
  up to six jobs (`build-part.yml`). Each fetches Chromium again (about 16
  minutes), sets all source timestamps to one fixed date, restores the build
  directory the previous job saved as an artifact, and compiles until its time
  is up. The job that finishes packages the zips; the rest are skipped. The
  zips are kept as the run's `kobrowser-dist` artifact; for a tag, the workflow
  also publishes the GitHub release with them and a provenance attestation.

See [RELEASING.md](RELEASING.md) for making a release.
