# Third-party software

This project's own code (the files in this repository) is licensed under the
BSD 3-Clause license, see [LICENSE](LICENSE). The release zips also contain
software by others, under their own licenses. Each zip carries the license
texts in `licenses/`.

| Component | Where | License | Source |
| --- | --- | --- | --- |
| Chromium (content_shell, Blink, V8, Skia and the third-party code Chromium includes) | `bin/` | BSD 3-Clause, plus the licenses of Chromium's third-party components (MIT, BSD, Apache 2.0, LGPL, MPL and others) | https://chromium.googlesource.com/chromium/src/+/refs/tags/158.0.8127.88 |
| FBInk (linked into `lib/libeink-kobo.so` and `lib/libeink-kindle.so`) | `lib/libeink-*.so` | GPL-3.0-or-later | https://github.com/NiLuJe/FBInk (commit bab62e96716ef978dab52048eb4d1c79a8eecfa7) |
| GNU C Library (the bundled `ld-linux-armhf.so.3`, `libc.so.6`, ...) | `lib/` | LGPL-2.1-or-later | Debian bullseye `glibc` 2.31-13+deb11u5, https://snapshot.debian.org/package/glibc/ |
| Other bundled libraries (NSS/NSPR, expat, SQLite, D-Bus, X11 client libraries, zstd, lz4, xz, libgcrypt, ...) | `lib/` | Various (see `licenses/libraries/`) | Debian bullseye, snapshot 20250129T203412Z, https://snapshot.debian.org/ |

## What the GPL-3.0 component means for you

`libeink-*.so` is a small library made of FBInk plus this project's
`build/eink/einkshim.c`. Because it links FBInk, that library as a whole is
distributed under GPL-3.0-or-later. Its complete corresponding source is
FBInk at the commit above plus `build/eink/` in this repository, and
`build/eink/build.sh` rebuilds it. The browser loads it at runtime with
`dlopen()`, and it can be replaced by any library exporting the same four
functions (`eink_init`, `eink_refresh`, `eink_wait`, `eink_device`).

If you redistribute the release zips, you redistribute that GPL-3.0 library,
so pass on the same source information. Everything else in this repository
stays under the BSD 3-Clause license.
