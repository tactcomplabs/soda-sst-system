// Two to four different bambu kernels on one Vanadis core, at the same time: kernel A on unit 0 (custom-0,
// --device), B on unit 1 (custom-1, the first --kernel), C on unit 2, D on unit 3 (-DNK=2, 3 or 4). The generic
// driver (sw/driver.c) for each: its data from bambu's testbench (scripts/gen_driver.py with the prefixes A_, B_,
// C_, D_ in kernel_data_a.h to kernel_data_d.h), its own arena, its own memory (link.ld: KHEAP, KHEAP1, KHEAP2,
// KHEAP3; configs/system.py moves all but the first with their heap targets) and its own constants. All are
// started together; each result is compared with what bambu's own native run left.

#include "kernel_data_a.h"
#include "kernel_data_b.h"
#if NK > 2
#include "kernel_data_c.h"
#endif
#if NK > 3
#include "kernel_data_d.h"
#endif
#include "rt.h"

#ifndef RUNS
#define RUNS 1
#endif

extern char __kheap_start[], __kheap_end[], __kheap1_start[], __kheap1_end[], __kheap2_start[], __kheap2_end[],
    __kheap3_start[], __kheap3_end[];

struct kdata {
  unsigned long nargs, arena_size;
  const unsigned long *arg_off;
  int nchecked;
  const unsigned long (*checked)[3];
  const unsigned char *init, *expected;
  int nglobals;
  const unsigned long (*globals)[3];
  const unsigned char *globals_bytes;
  unsigned char *arena;
  struct kstatus *status;
  volatile char *heap, *heap_end;
};

#define KDATA(P, arena, status, hs, he)                                                            \
  {P##KARGS,        P##ARENA_SIZE,    P##arg_off,    P##NRUNS_CHECKED, P##checked_runs,            \
   P##arena_init,   P##expected_bytes, P##NGLOBALS,  P##globals_runs,  P##globals_bytes,           \
   (arena) + P##ARENA_SKEW, &(status), (volatile char *)(hs), (volatile char *)(he)}

#define KSTORAGE(l, P)                                                                             \
  static unsigned char arena_##l[P##ARENA_SIZE + 64] __attribute__((aligned(64)));                \
  static struct kstatus status_##l __attribute__((aligned(16)));
KSTORAGE(a, A_)
KSTORAGE(b, B_)
#if NK > 2
KSTORAGE(c, C_)
#endif
#if NK > 3
KSTORAGE(d, D_)
#endif

static struct kdata K[NK] = {
    KDATA(A_, arena_a, status_a, __kheap_start, __kheap_end),
    KDATA(B_, arena_b, status_b, __kheap1_start, __kheap1_end),
#if NK > 2
    KDATA(C_, arena_c, status_c, __kheap2_start, __kheap2_end),
#endif
#if NK > 3
    KDATA(D_, arena_d, status_d, __kheap3_start, __kheap3_end),
#endif
};

// the unit is the opcode, which must be a constant
#define RK(u, f7, a, b)                                                                            \
  do {                                                                                             \
    switch (u) {                                                                                   \
    case 0: ROCC(f7, a, b); break;                                                                 \
    case 1: ROCC1(f7, a, b); break;                                                                \
    case 2: ROCC2(f7, a, b); break;                                                                \
    default: ROCC3(f7, a, b); break;                                                               \
    }                                                                                              \
  } while (0)

int main(void) {
  for (int u = 0; u < NK; u++) {
    struct kdata *k = &K[u];
    for (volatile char *p = k->heap; p < k->heap_end; p += 4096)
      *p = 0; // the OS maps a page on its first touch
    for (int g = 0; g < k->nglobals; g++) // the kernel's constants, written by the program
      for (unsigned long i = 0; i < k->globals[g][1]; i++)
        k->heap[k->globals[g][0] + i] = k->globals_bytes[k->globals[g][2] + i];
    for (u64 i = 0; i < k->nargs; i++)
      RK(u, K_SETARG, i, k->arena + k->arg_off[i]);
    RK(u, K_SETSTATUS, k->status, 0);
  }

  u64 cycles[NK][RUNS], bad[NK], checked[NK];
  for (int u = 0; u < NK; u++)
    bad[u] = checked[u] = 0;
  for (int run = 0; run < RUNS; run++) {
    for (int u = 0; u < NK; u++) {
      for (u64 i = 0; i < K[u].arena_size; i++)
        K[u].arena[i] = K[u].init[i];
      K[u].status->state = 0;
    }
    __asm__ volatile("fence" ::: "memory");
    for (int u = 0; u < NK; u++)
      RK(u, K_START, 0, 0);
    for (;;) {
      int all = 1;
      for (int u = 0; u < NK; u++)
        all &= K[u].status->state == 2;
      if (all)
        break;
    }
    for (int u = 0; u < NK; u++) {
      struct kdata *k = &K[u];
      cycles[u][run] = k->status->cycles;
      for (int r = 0; r < k->nchecked; r++) {
        const unsigned long off = k->checked[r][0], len = k->checked[r][1], pos = k->checked[r][2];
        for (unsigned long i = 0; i < len; i++) {
          checked[u]++;
          if (k->arena[off + i] != k->expected[pos + i])
            bad[u]++;
        }
      }
    }
  }

  int fail = 0;
  for (int u = 0; u < NK; u++) {
    put("kernel ");
    put_u(u);
    put(", kernel cycles per run:");
    for (int run = 0; run < RUNS; run++) {
      put(" ");
      put_u(cycles[u][run]);
    }
    put("\n");
    put_u(bad[u]);
    put(" of ");
    put_u(checked[u]);
    put(" bytes wrong\n");
    fail |= bad[u] != 0;
  }
  put(fail ? "FAILED\n" : "PASSED\n");
  exit_(fail);
}
