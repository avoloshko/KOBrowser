// LD preload (ld-linux --preload): logs opens/opendirs of /dev/input paths.
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>

static void note(const char* fn, const char* path, long rc) {
  if (path && strstr(path, "/dev/input"))
    fprintf(stderr, "opentrace: %s(%s) = %ld errno=%d\n", fn, path, rc, rc < 0 ? errno : 0);
}
#define WRAP_OPEN(name)                                              \
  int name(const char* path, int flags, ...) {                      \
    static int (*real)(const char*, int, ...);                      \
    if (!real) real = dlsym(RTLD_NEXT, #name);                      \
    va_list ap; va_start(ap, flags); int mode = va_arg(ap, int); va_end(ap); \
    int rc = real(path, flags, mode); note(#name, path, rc); return rc; }
WRAP_OPEN(open)
WRAP_OPEN(open64)
int openat(int dirfd, const char* path, int flags, ...) {
  static int (*real)(int, const char*, int, ...);
  if (!real) real = dlsym(RTLD_NEXT, "openat");
  va_list ap; va_start(ap, flags); int mode = va_arg(ap, int); va_end(ap);
  int rc = real(dirfd, path, flags, mode); note("openat", path, rc); return rc;
}
int openat64(int dirfd, const char* path, int flags, ...) {
  static int (*real)(int, const char*, int, ...);
  if (!real) real = dlsym(RTLD_NEXT, "openat64");
  va_list ap; va_start(ap, flags); int mode = va_arg(ap, int); va_end(ap);
  int rc = real(dirfd, path, flags, mode); note("openat64", path, rc); return rc;
}
DIR* opendir(const char* path) {
  static DIR* (*real)(const char*);
  if (!real) real = dlsym(RTLD_NEXT, "opendir");
  DIR* d = real(path); note("opendir", path, d ? 1 : -1); return d;
}
int __open_2(const char* path, int flags) {
  static int (*real)(const char*, int);
  if (!real) real = dlsym(RTLD_NEXT, "__open_2");
  int rc = real(path, flags); note("__open_2", path, rc); return rc;
}
int __open64_2(const char* path, int flags) {
  static int (*real)(const char*, int);
  if (!real) real = dlsym(RTLD_NEXT, "__open64_2");
  int rc = real(path, flags); note("__open64_2", path, rc); return rc;
}
int close(int fd) {
  static int (*real)(int);
  if (!real) real = dlsym(RTLD_NEXT, "close");
  char link[64], target[256];
  snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
  ssize_t n = readlink(link, target, sizeof target - 1);
  if (n > 0) { target[n] = 0; note("close", target, fd); }
  return real(fd);
}
struct dirent64* readdir64(DIR* d) {
  static struct dirent64* (*real)(DIR*);
  if (!real) real = dlsym(RTLD_NEXT, "readdir64");
  errno = 0;
  struct dirent64* e = real(d);
  int err = errno;
  char link[64], target[256];
  snprintf(link, sizeof link, "/proc/self/fd/%d", dirfd(d));
  ssize_t n = readlink(link, target, sizeof target - 1);
  if (n > 0) { target[n] = 0; if (strstr(target, "/dev/input")) fprintf(stderr, "opentrace: readdir64(%s) = %s errno=%d\n", target, e ? e->d_name : "(end)", err); }
  errno = err;
  return e;
}
