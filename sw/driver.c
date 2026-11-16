// The generic program for a bambu kernel on a Vanadis core: the data comes from bambu's testbench
// (scripts/gen_driver.py writes kernel_data.h), so it needs no per-kernel code. The same program as
// sw/rev/driver.c, on Vanadis's RoCC instructions (sw/rt.h): it copies the arguments' initial memory
// into an array of its own, gives the kernel pointers into it, runs the kernel RUNS times and after each
// run compares the bytes bambu's testbench checks with what bambu's own native run left.

#include "kernel_data.h"
#include "rt.h"

#ifndef RUNS
#define RUNS 1 // how many times the kernel is run back to back; the first run has cold caches
#endif

// the arena keeps the alignment of the first argument pointer in bambu's testbench
static unsigned char arena_raw[ARENA_SIZE + 64] __attribute__((aligned(64)));
static struct kstatus status __attribute__((aligned(16)));
extern char __kheap_start[], __kheap_end[]; // the kernel's own memory, reserved by link.ld

int main(void) {
  for (volatile char *p = __kheap_start; p < __kheap_end; p += 4096)
    *p = 0; // the OS maps a page on its first touch
  // the kernel's constants (trmm, symm): its addresses are virtual, so the program writes them into its own
  // kernel memory (the init phase of the Rev core cannot: it writes physical memory)
  for (int g = 0; g < NGLOBALS; g++)
    for (unsigned long i = 0; i < globals_runs[g][1]; i++)
      ((volatile unsigned char *)__kheap_start)[globals_runs[g][0] + i] = globals_bytes[globals_runs[g][2] + i];
  unsigned char *arena = arena_raw + ARENA_SKEW;

  for (u64 i = 0; i < KARGS; i++)
    ROCC(K_SETARG, i, arena + arg_off[i]);
  ROCC(K_SETSTATUS, &status, 0);

  u64 cycles[RUNS], bad = 0, checked = 0, firstbad = 0;
  for (int run = 0; run < RUNS; run++) {
    for (u64 i = 0; i < ARENA_SIZE; i++)
      arena[i] = arena_init[i];
    status.state = 0;
    __asm__ volatile("fence" ::: "memory"); // the data is in the cache before the kernel looks
    ROCC(K_START, 0, 0);
    while (status.state != 2) {}
    cycles[run] = status.cycles;

    for (int r = 0; r < NRUNS_CHECKED; r++) {
      const unsigned long off = checked_runs[r][0], len = checked_runs[r][1], pos = checked_runs[r][2];
      for (unsigned long i = 0; i < len; i++) {
        checked++;
        if (arena[off + i] != expected_bytes[pos + i] && !bad++)
          firstbad = off + i;
      }
    }
  }

  put("kernel cycles per run:");
  for (int run = 0; run < RUNS; run++) {
    put(" ");
    put_u(cycles[run]);
  }
  put("\n");
  put_u(bad);
  put(" of ");
  put_u(checked);
  put(" bytes wrong\n");
  if (bad) {
    put("first wrong byte at arena offset ");
    put_u(firstbad);
    put("\n");
  }
  put(bad ? "FAILED\n" : "PASSED\n");
  exit_(bad != 0);
}
