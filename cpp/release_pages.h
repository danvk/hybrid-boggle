#ifndef RELEASE_PAGES_H
#define RELEASE_PAGES_H

#include <sys/mman.h>
#include <unistd.h>

#include <cstdint>
#include <cstring>

/**
 * Give the physical pages that lie entirely inside [begin, end) back to the OS. The
 * address range stays allocated, but its contents are lost: it must not be read again
 * before it is written. Returns the first address that was not released, which is where
 * the next call for an adjacent range should begin.
 */
inline char* ReleasePages(char* begin, char* end) {
  static const uintptr_t page = sysconf(_SC_PAGESIZE);
  auto lo = (reinterpret_cast<uintptr_t>(begin) + page - 1) & ~(page - 1);
  auto hi = reinterpret_cast<uintptr_t>(end) & ~(page - 1);
  if (lo >= hi) {
    return begin;
  }
#ifdef RELEASE_POISON
  // For testing: macOS keeps the old contents until it needs the memory, which would
  // hide a read of released data.
  memset(reinterpret_cast<char*>(lo), 0xff, hi - lo);
#elif defined(__APPLE__)
  // Unlike MADV_DONTNEED on macOS, this takes the pages out of the process's footprint.
  madvise(reinterpret_cast<void*>(lo), hi - lo, MADV_FREE_REUSABLE);
#else
  madvise(reinterpret_cast<void*>(lo), hi - lo, MADV_DONTNEED);
#endif
  return reinterpret_cast<char*>(hi);
}

#endif  // RELEASE_PAGES_H
