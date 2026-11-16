// Two different bambu kernels on one Vanadis core: kernel A on unit 0 (custom-0, --device) and kernel B on
// unit 1 (custom-1, --kernel), the generic driver (sw/driver.c) for both. Each has its data from bambu's
// testbench (scripts/gen_driver.py, with the prefixes A_ and B_ in kernel_data_a.h and kernel_data_b.h), its own
// arena and its own memory (link.ld: KHEAP for A, KHEAP1 for B; configs/system.py moves B with its heap
// target). Both are started together and run at the same time; each result is compared with what bambu's
// own native run left.

#include "kernel_data_a.h"
#include "kernel_data_b.h"
#include "rt.h"

#ifndef RUNS
#define RUNS 1
#endif

extern char __kheap_start[], __kheap_end[], __kheap1_start[], __kheap1_end[];

static unsigned char arena_a[A_ARENA_SIZE + 64] __attribute__((aligned(64)));
static unsigned char arena_b[B_ARENA_SIZE + 64] __attribute__((aligned(64)));
static struct kstatus status_a __attribute__((aligned(16)));
static struct kstatus status_b __attribute__((aligned(16)));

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

static struct kdata K[2] = {KDATA(A_, arena_a, status_a, __kheap_start, __kheap_end),
                            KDATA(B_, arena_b, status_b, __kheap1_start, __kheap1_end)};

// the unit is the opcode, which must be a constant
#define RK(u, f7, a, b)                                                                            \
  do {                                                                                             \
    if ((u) == 0)                                                                                  \
      ROCC(f7, a, b);                                                                              \
    else                                                                                           \
      ROCC1(f7, a, b);                                                                             \
  } while (0)

int main(void) {
  for (int u = 0; u < 2; u++) {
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

  u64 cycles[2][RUNS], bad[2] = {0, 0}, checked[2] = {0, 0};
  for (int run = 0; run < RUNS; run++) {
    for (int u = 0; u < 2; u++) {
      for (u64 i = 0; i < K[u].arena_size; i++)
        K[u].arena[i] = K[u].init[i];
      K[u].status->state = 0;
    }
    __asm__ volatile("fence" ::: "memory");
    RK(0, K_START, 0, 0);
    RK(1, K_START, 0, 0);
    while (K[0].status->state != 2 || K[1].status->state != 2) {}
    for (int u = 0; u < 2; u++) {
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

  for (int u = 0; u < 2; u++) {
    put(u ? "kernel B, kernel cycles per run:" : "kernel A, kernel cycles per run:");
    for (int run = 0; run < RUNS; run++) {
      put(" ");
      put_u(cycles[u][run]);
    }
    put("\n");
    put_u(bad[u]);
    put(" of ");
    put_u(checked[u]);
    put(" bytes wrong\n");
  }
  put(bad[0] || bad[1] ? "FAILED\n" : "PASSED\n");
  exit_(bad[0] || bad[1] ? 1 : 0);
}
