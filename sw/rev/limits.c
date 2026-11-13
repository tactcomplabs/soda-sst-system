// What happens when a program on a Rev core uses more heap or stack than Rev gives it (the cases of
// docs/Addressing.md, "When Rev's own heap or stack grows too large"). One of, with -D:
//
//   LIMIT_BRK    rev_brk past the static data, then touch the new memory
//   LIMIT_MMAP   rev_mmap 16 MiB at a time until Rev stops it
//   LIMIT_STACK  recurse with 1000-byte frames until the stack runs out
//
// Run with scripts/rev_limits.sh (configs/rev_plain.py: a Rev core and no memory system).

#include <stdint.h>
#include <string.h>
#include "syscalls.h"

static void put(const char *s) { rev_write(1, s, strlen(s)); }
static void putn(const char *s, unsigned long n) {
  char b[32], *p = b + 31;
  *p = 0;
  if (!n)
    *--p = '0';
  for (; n; n /= 10)
    *--p = '0' + n % 10;
  put(s);
  put(p);
  put("\n");
}

#if defined(LIMIT_STACK)
#define FRAME 1000
static unsigned long top;
__attribute__((noinline)) static unsigned long recurse(unsigned long depth) {
  volatile char buf[FRAME];
  buf[0] = (char)depth;
  buf[FRAME - 1] = (char)depth;
  if (depth % 64 == 0)
    putn("stack used, bytes: ", top - (unsigned long)(uintptr_t)&buf[0]);
  return recurse(depth + 1) + buf[0] + buf[FRAME - 1];
}
#endif

int main(void) {
#if defined(LIMIT_BRK)
  extern char _end;
  unsigned long brk = (unsigned long)&_end + (16u << 20);
  putn("end of static data: ", (unsigned long)&_end);
  rev_brk(brk); // returns: Rev only moves its break
  *(volatile char *)(brk - 1) = 1; // the new memory is not mapped
  put("brk memory usable\n");
#elif defined(LIMIT_MMAP)
  unsigned long total = 0;
  for (;;) {
    uint64_t a = rev_mmap(0, 16u << 20, 3, 0x22, -1, 0); // PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS
    if (a == (uint64_t)-1 || a == 0) {
      putn("mmap refused after MiB: ", total >> 20);
      return 0;
    }
    ((volatile char *)a)[(16u << 20) - 1] = 1;
    total += 16u << 20;
    putn("mmap ok at address: ", a);
  }
#elif defined(LIMIT_STACK)
  volatile char here;
  top = (unsigned long)(uintptr_t)&here;
  putn("stack top (main's frame): ", top);
  return (int)recurse(0);
#else
#error "define LIMIT_BRK, LIMIT_MMAP or LIMIT_STACK"
#endif
  return 0;
}
