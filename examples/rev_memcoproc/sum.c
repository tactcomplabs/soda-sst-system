// A program for SumCoProc (examples/rev_memcoproc): the coprocessor sums an array while the core
// does work of its own, and the program checks the sum against one computed on the core.
//
// The instructions are custom-0, funct7 the command, funct3 = { xd, xs1, xs2 } (docs/Extension.md).

#include <stdint.h>
#include <string.h>

#include "syscalls.h" // Rev's own wrappers: newlib's printf needs brk(0), which Rev refuses

enum { WORDS = 4096 }; // 16 KiB

static uint32_t data[WORDS] __attribute__((aligned(64)));
static volatile uint64_t sink;

static void put(const char *s) { rev_write(1, s, strlen(s)); }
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

static inline void set_array(const void *p, uint64_t words) { /* xs1 xs2 */
  __asm__ volatile(".insn r 0x0b, 3, 0, x0, %0, %1" ::"r"((uint64_t)p), "r"(words) : "memory");
}
static inline void start(void) { __asm__ volatile(".insn r 0x0b, 0, 1, x0, x0, x0" ::: "memory"); }
static inline uint64_t status(void) { /* xd */
  uint64_t r;
  __asm__ volatile(".insn r 0x0b, 4, 2, %0, x0, x0" : "=r"(r)::"memory");
  return r;
}
static inline uint64_t result(void) { /* xd */
  uint64_t r;
  __asm__ volatile(".insn r 0x0b, 4, 3, %0, x0, x0" : "=r"(r)::"memory");
  return r;
}

int main(void) {
  uint64_t want = 0;
  for (uint32_t i = 0; i < WORDS; i++) {
    data[i] = i * 2654435761u; // anything; wraps at 32 bits, which the coprocessor sees as unsigned
    want += data[i];
  }

  set_array(data, WORDS);
  start(); // returns at once; the coprocessor first waits for the stores above

  uint64_t other = 0, seen_running = 0; // work of the core's own, not touching data[]
  while (status() != 2) {
    seen_running += 1;
    for (int k = 0; k < 50; k++)
      other += (other ^ k) * 3 + 1;
  }

  const uint64_t got = result();
  put("sum on the coprocessor ");
  put_dec(got);
  put(", on the core ");
  put_dec(want);
  put("; the core polled ");
  put_dec(seen_running);
  put(" times while it ran\n");
  const int ok = got == want && seen_running > 0;
  put(ok ? "PASSED\n" : "FAILED\n");
  sink = other; // so the work is not optimised away
  return !ok;
}
