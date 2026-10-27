// Exercises RevSpikeCoProc (src/rev/): the coprocessor's own memory port against the core's.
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

#define KSTORE(addr, val) __asm__ volatile(".insn r 0x0b, 0, 0, x0, %0, %1" ::"r"(addr), "r"(val) : "memory")
#define KLOAD(addr)                                                                                \
  ({                                                                                               \
    uint64_t r_;                                                                                   \
    __asm__ volatile(".insn r 0x0b, 0, 1, %0, %1, x0" : "=&r"(r_) : "r"(addr) : "memory");          \
    r_;                                                                                            \
  })
#define KPENDING()                                                                                 \
  ({                                                                                               \
    uint64_t r_;                                                                                   \
    __asm__ volatile(".insn r 0x0b, 0, 2, %0, x0, x0" : "=&r"(r_)::"memory");                        \
    r_;                                                                                            \
  })
#define KSYNC()                                                                                    \
  ({                                                                                               \
    uint64_t r_;                                                                                   \
    __asm__ volatile(".insn r 0x0b, 0, 3, %0, x0, x0" : "=&r"(r_)::"memory");                        \
    r_;                                                                                            \
  })

static uint64_t buf[32] __attribute__((aligned(64)));

int main(void) {
  int bad = 0;

  // 1. the core writes, then waits for its stores to be done (SYNC), the coprocessor reads
  for (int i = 0; i < 8; i++)
    buf[i] = 0x1000 + i;
#ifndef NO_SYNC // a deliberately wrong run: without SYNC the core's stores may not be done yet
  KSYNC();
#endif
  for (int i = 0; i < 8; i++) {
    uint64_t r = KLOAD(&buf[i]);
    if (r != 0x1000 + (uint64_t)i) {
      bad++;
      put("coproc read buf["); put_dec(i); put("] = "); put_hex(r); put(", expected "); put_hex(0x1000UL + i); put("\n");
    }
  }

  // 2. the coprocessor writes, the program waits for them to be answered, the core reads
  for (int i = 0; i < 8; i++)
    KSTORE(&buf[16 + i], 0xabc000UL + i);
#ifndef NO_WAIT // likewise: without waiting, the core may read before the coprocessor's stores land
  while (KPENDING() != 0) {}
#endif
  for (int i = 0; i < 8; i++)
    if (buf[16 + i] != 0xabc000UL + i) {
      bad++;
      put("core read buf["); put_dec(16 + i); put("] = "); put_hex(buf[16 + i]); put(", expected "); put_hex(0xabc000UL + i); put("\n");
    }

  // 3. a loaded value used straight away (the dependency on rd)
  buf[24] = 7;
  KSYNC();
  uint64_t v = KLOAD(&buf[24]);
  v = v * 6;
  if (v != 42) {
    bad++;
    put("dependent use of a loaded value: "); put_dec(v); put(", expected 42\n");
  }

  put(bad ? "FAILED: " : "PASSED: "); put_dec(bad); put(" wrong\n");
  return bad != 0;
}
