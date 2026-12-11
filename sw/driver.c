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

// UNIT (default 0): the RoCC unit the kernel is on, and so its memory in sw/link.ld (KHEAP for unit 0, KHEAP1 to
// KHEAP3 for units 1 to 3). A program for one stream of several kernels on every core (configs/system.py
// --per-core with an --exe per process) drives only its own unit.
#ifndef UNIT
#define UNIT 0
#endif
#if UNIT == 0
#define KROCC(f7, rs1, rs2) ROCC_UNIT(0x0b, f7, rs1, rs2)
#define KHEAP_START __kheap_start
#define KHEAP_END __kheap_end
#elif UNIT == 1
#define KROCC(f7, rs1, rs2) ROCC_UNIT(0x2b, f7, rs1, rs2)
#define KHEAP_START __kheap1_start
#define KHEAP_END __kheap1_end
#elif UNIT == 2
#define KROCC(f7, rs1, rs2) ROCC_UNIT(0x5b, f7, rs1, rs2)
#define KHEAP_START __kheap2_start
#define KHEAP_END __kheap2_end
#elif UNIT == 3
#define KROCC(f7, rs1, rs2) ROCC_UNIT(0x7b, f7, rs1, rs2)
#define KHEAP_START __kheap3_start
#define KHEAP_END __kheap3_end
#else
#error "UNIT is 0 to 3"
#endif

// the arena keeps the alignment of the first argument pointer in bambu's testbench
#ifdef ARENA_AT_END
// the arena ends exactly at a page boundary (sw/link.ld .arena_end) and the page after it is unmapped: a
// kernel read of the last bytes that is wider than the data crosses into it
#define ARENA_PAGES ((ARENA_SIZE + 4095) / 4096 * 4096)
static unsigned char arena_raw[ARENA_PAGES] __attribute__((aligned(4096), section(".arena_end")));
#define ARENA_BASE (arena_raw + ARENA_PAGES - ARENA_SIZE)
#else
static unsigned char arena_raw[ARENA_SIZE + 64] __attribute__((aligned(64)));
#define ARENA_BASE (arena_raw + ARENA_SKEW)
#endif
static struct kstatus status __attribute__((aligned(16)));
extern char KHEAP_START[], KHEAP_END[]; // the kernel's own memory, reserved by link.ld

int main(void) {
  for (volatile char *p = KHEAP_START; p < KHEAP_END; p += 4096)
    *p = 0; // the OS maps a page on its first touch
  // the kernel's constants (trmm, symm): its addresses are virtual, so the program writes them into its own
  // kernel memory (the init phase of the Rev core cannot: it writes physical memory)
  for (int g = 0; g < NGLOBALS; g++)
    for (unsigned long i = 0; i < globals_runs[g][1]; i++)
      ((volatile unsigned char *)KHEAP_START)[globals_runs[g][0] + i] = globals_bytes[globals_runs[g][2] + i];
  unsigned char *arena = ARENA_BASE;

#ifdef PROBE_AFTER_ARENA // control: the core itself reads the page after the arena; it stops if that is unmapped
  put("probing the page after the arena\n");
  put_u(*(volatile unsigned char *)(arena + ARENA_SIZE));
  put("\nthe page after the arena is mapped\n");
#endif
  for (u64 i = 0; i < KARGS; i++)
    KROCC(K_SETARG, i, arena + arg_off[i]);
  KROCC(K_SETSTATUS, &status, 0);

  u64 cycles[RUNS], bad = 0, checked = 0, firstbad = 0;
  for (int run = 0; run < RUNS; run++) {
    for (u64 i = 0; i < ARENA_SIZE; i++)
      arena[i] = arena_init[i];
    status.state = 0;
    __asm__ volatile("fence" ::: "memory"); // the data is in the cache before the kernel looks
    KROCC(K_START, 0, 0);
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
