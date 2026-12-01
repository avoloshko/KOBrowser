# kindle patch: PartitionAlloc on kernels without madvise() (Kobo Libra 2,
# Linux 4.1 built without CONFIG_ADVISE_SYSCALLS: madvise fails with ENOSYS).
# Discarded memory is committed read-write memory, so replacing it with fresh
# anonymous pages has the same effect as MADV_DONTNEED (released, reads zero).
#   python3 apply_pa_no_madvise.py <chromium src>
import sys
p = sys.argv[1] + "/base/allocator/partition_allocator/src/partition_alloc/page_allocator_internals_posix.h"
s = open(p).read()
if "kindle patch" in s:
    sys.exit(0)
old = """  // Therefore, we just do the simple thing: MADV_DONTNEED.
  PA_PCHECK(0 == madvise(ptr, length, MADV_DONTNEED));
"""
new = """  // Therefore, we just do the simple thing: MADV_DONTNEED.
  int ret = madvise(ptr, length, MADV_DONTNEED);
  // kindle patch: some e-reader kernels are built without madvise (ENOSYS).
  // Discarded pages are committed read-write memory; fresh anonymous pages
  // give the same result (memory released, reads back as zero).
  if (ret != 0 && errno == ENOSYS) {
    ret = mmap(ptr, length, PROT_READ | PROT_WRITE,
               MAP_FIXED | MAP_ANONYMOUS | MAP_PRIVATE, -1, 0) == MAP_FAILED
              ? -1
              : 0;
  }
  PA_PCHECK(ret == 0);
"""
assert s.count(old) == 1, "DiscardSystemPagesInternal not found"
s = s.replace(old, new)
open(p, "w").write(s)
print("patched", p)
