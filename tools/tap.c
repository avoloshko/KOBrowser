// Test helper: taps the Kobo/Kindle touchscreen from the shell.
//   tap <x> <y> [hold_ms]     screen pixels (portrait framebuffer)
//   tap info
// Writes multitouch events to $TAP_DEVICE (default /dev/input/event0). The
// browser must not hold an exclusive grab (FBDEV_GRAB_TOUCH=0). Assumes the
// panel is landscape under a portrait screen (x/y swapped), like the Libra 2;
// TAP_MIRROR_X=1 / TAP_MIRROR_Y=1 for mirrored panels.
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <unistd.h>

static int fd;
static void emit(int type, int code, int value) {
  struct input_event ev;
  memset(&ev, 0, sizeof(ev));
  gettimeofday(&ev.time, NULL);
  ev.type = type;
  ev.code = code;
  ev.value = value;
  if (write(fd, &ev, sizeof(ev)) != sizeof(ev)) perror("write");
}

int main(int argc, char** argv) {
  const char* dev = getenv("TAP_DEVICE") ? getenv("TAP_DEVICE") : "/dev/input/event0";
  fd = open(dev, O_RDWR);
  if (fd < 0) { perror(dev); return 1; }
  struct input_absinfo ax, ay;
  ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &ax);
  ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &ay);
  const int W = 1264, H = 1680;
  if (argc >= 2 && !strcmp(argv[1], "info")) {
    printf("MT_X %d..%d  MT_Y %d..%d\n", ax.minimum, ax.maximum, ay.minimum, ay.maximum);
    struct input_absinfo am; ioctl(fd, EVIOCGABS(ABS_MT_TOUCH_MAJOR), &am);
    printf("MT_TOUCH_MAJOR %d..%d value %d\n", am.minimum, am.maximum, am.value);
    return 0;
  }
  if (argc < 3) { fprintf(stderr, "usage: tap x y [hold_ms] | tap info\n"); return 2; }
  int sx = atoi(argv[1]), sy = atoi(argv[2]);
  int hold = argc > 3 ? atoi(argv[3]) : 80;
  if (getenv("TAP_MIRROR_X") && atoi(getenv("TAP_MIRROR_X"))) sx = W - 1 - sx;
  if (getenv("TAP_MIRROR_Y") && atoi(getenv("TAP_MIRROR_Y"))) sy = H - 1 - sy;
  // Swapped panel: raw X runs along the screen's height, raw Y along its width.
  int rx = ax.minimum + (long)sy * (ax.maximum - ax.minimum + 1) / H;
  int ry = ay.minimum + (long)sx * (ay.maximum - ay.minimum + 1) / W;
  static int id = 100;
  id = getpid() & 0xffff;
  emit(EV_ABS, ABS_MT_SLOT, 0);
  emit(EV_ABS, ABS_MT_TRACKING_ID, id);
  emit(EV_ABS, ABS_MT_POSITION_X, rx);
  emit(EV_ABS, ABS_MT_POSITION_Y, ry);
  emit(EV_ABS, ABS_MT_TOUCH_MAJOR, 5);
  emit(EV_ABS, ABS_MT_PRESSURE, 50);
  emit(EV_KEY, BTN_TOUCH, 1);
  emit(EV_SYN, SYN_REPORT, 0);
  usleep(hold * 1000);
  emit(EV_ABS, ABS_MT_TRACKING_ID, -1);
  emit(EV_KEY, BTN_TOUCH, 0);
  emit(EV_SYN, SYN_REPORT, 0);
  close(fd);
  return 0;
}
