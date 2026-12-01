// Lists /dev/input the way base::FileEnumerator does (readdir + fstatat).
#define _GNU_SOURCE
#include <dirent.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <stdio.h>
#include <sys/stat.h>
#include <errno.h>
#include <string.h>
int main(void) {
  DIR* d = opendir("/dev/input");
  if (!d) { perror("opendir"); return 1; }
  struct dirent* e;
  errno = 0;
  while ((e = readdir(d))) {
    struct stat st;
    int rc = fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW);
    char full[300]; snprintf(full, sizeof full, "/dev/input/%s", e->d_name);
    struct stat st2; int rc2 = lstat(full, &st2); int e2 = errno;
    struct stat st3; int rc3 = stat(full, &st3); int e3 = errno;
    printf("   lstat=%d(%d) mode=%o  stat=%d(%d) mode=%o\n", rc2, rc2 ? e2 : 0, rc2 ? 0 : st2.st_mode, rc3, rc3 ? e3 : 0, rc3 ? 0 : st3.st_mode);
    printf("%-10s d_type=%d fstatat=%d errno=%d mode=%o match=%d\n", e->d_name, e->d_type, rc,
           rc ? errno : 0, rc ? 0 : st.st_mode, fnmatch("event*[0-9]", e->d_name, FNM_NOESCAPE) == 0);
  }
  printf("readdir end errno=%d\n", errno);
  return 0;
}
