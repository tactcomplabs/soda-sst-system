// Runtime for programs on the Rev core: output through Rev's own syscall wrappers (newlib's stdio
// needs brk(0), which Rev treats as out of memory) and the kernel's custom-0 instructions
// (src/rev/BambuKernelRevCoProc.h; rd is never a source register: "=&r").
#ifndef REV_RT_H
#define REV_RT_H

#include <stdint.h>
#include <string.h>

// Rev's own syscall wrappers: newlib's stdio needs brk(0) to return the current break, which Rev
// treats as out of memory.
#include "syscalls.h"

static void put(const char *s) { rev_write(1, s, strlen(s)); }
static void put_hex(uint64_t v) {
  char b[19] = "0x";
  int n = 2;
  int started = 0;
  for (int i = 60; i >= 0; i -= 4) {
    int d = (v >> i) & 15;
    if (d || started || i == 0) {
      b[n++] = "0123456789abcdef"[d];
      started = 1;
    }
  }
  b[n] = 0;
  put(b);
}
static void put_dec(uint64_t v) {
  char b[21];
  int n = 20;
  b[n] = 0;
  do {
    b[--n] = '0' + v % 10;
    v /= 10;
  } while (v);
  put(b + n);
}


#define KSETARG(i, v) __asm__ volatile(".insn r 0x0b, 0, 0, x0, %0, %1" ::"r"((uint64_t)(i)), "r"((uint64_t)(v)) : "memory")
#define KSTART() __asm__ volatile(".insn r 0x0b, 0, 1, x0, x0, x0" ::: "memory")
#define KSTATUS()                                                                                  \
  ({                                                                                               \
    uint64_t r_;                                                                                   \
    __asm__ volatile(".insn r 0x0b, 0, 2, %0, x0, x0" : "=&r"(r_)::"memory");                       \
    r_;                                                                                            \
  })
#define KCYCLES()                                                                                  \
  ({                                                                                               \
    uint64_t r_;                                                                                   \
    __asm__ volatile(".insn r 0x0b, 0, 3, %0, x0, x0" : "=&r"(r_)::"memory");                       \
    r_;                                                                                            \
  })


#endif
