// The generic program for a bambu kernel on a Rev core: the data comes from bambu's testbench
// (scripts/gen_driver.py writes kernel_data.h), so it needs no per-kernel code.
//
// It copies the arguments' initial memory into an array of its own, gives the kernel pointers into
// it, runs the kernel RUNS times and after each run compares the bytes bambu's testbench checks
// with what bambu's own native run left. The reference is bambu's (the kernel's LLVM IR compiled
// and run natively), not an independent computation: sw/rev/gemm.c is the example of that.

#include "kernel_data.h"
#include "rt.h"

#ifndef RUNS
#define RUNS 1 // how many times the kernel is run back to back; the first run has cold caches
#endif

// the arena keeps the alignment of the first argument pointer in bambu's testbench
static unsigned char arena_raw[ARENA_SIZE + 64] __attribute__((aligned(64)));

int main(void) {
  unsigned char *arena = arena_raw + ARENA_SKEW;

  for (uint64_t i = 0; i < KARGS; i++)
    KSETARG(i, arena + arg_off[i]);

  uint64_t cycles[RUNS], bad = 0, checked = 0, firstbad = 0;
  for (int run = 0; run < RUNS; run++) {
    for (uint64_t i = 0; i < ARENA_SIZE; i++)
      arena[i] = arena_init[i];
    KSTART(); // waits for the stores above to be done
    while (KSTATUS() != 2) {}
    cycles[run] = KCYCLES();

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
    put_dec(cycles[run]);
  }
  put("\n");
  put_dec(bad);
  put(" of ");
  put_dec(checked);
  put(" bytes wrong\n");
  if (bad) {
    put("first wrong byte at arena offset ");
    put_dec(firstbad);
    put("\n");
  }
  put(bad ? "FAILED\n" : "PASSED\n");
  return bad != 0;
}
