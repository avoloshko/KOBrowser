# Debugging tools

Small helpers that were useful while bringing the browser up on devices
without core dumps, strace or gdb. Build them on the build host with
`sh tools/build.sh` (they land in `tools/out/`), copy them to the device, and
run them through the browser's bundled loader, because the devices' own glibc
is older than the build sysroot's:

```sh
L=/mnt/us/kobrowser/lib            # Kindle; /mnt/onboard/.adds/kobrowser/lib on Kobo
$L/ld-linux-armhf.so.3 --library-path $L ./tap info
```

| Tool | What it does |
| --- | --- |
| `tap x y [hold_ms]` | Injects a tap on the touchscreen at screen pixel x,y (`tap info` prints the panel's ranges). Lets you drive the browser remotely and screenshot the result (`cat /dev/fb0`). The browser must run with `FBDEV_GRAB_TOUCH=0`: an exclusive grab also blocks injected events. `TAP_DEVICE`, `TAP_MIRROR_X/Y` adjust it; it assumes a landscape panel under a portrait screen, like the Kobo Libra 2. |
| `traptrace.so` | Preload library: on SIGSEGV/SIGTRAP/SIGILL/SIGBUS/SIGABRT, prints the pc and the frame-pointer chain as `object+offset`, then dies with the same signal. Run the browser with `KOBROWSER_PRELOAD=/path/traptrace.so KOBROWSER_FLAGS=--disable-in-process-stack-traces`, then symbolize the offsets against the unstripped binary with `llvm-symbolizer`. |
| `opentrace.so` | Preload library: logs `open`/`opendir`/`readdir64` calls on `/dev/input` paths. Found the Kindle locale problem (devices listed, then all rejected by `fnmatch`). Easy to adapt to other paths. |
| `lsinput` | Lists `/dev/input` the way Chromium's file enumerator does (`readdir` + `fstatat` + `fnmatch`). |
