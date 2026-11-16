// Two gemm kernels on one core: unit 0 (custom-0, --device) and unit 1 (custom-1, --kernel), the same
// hardware model twice, each with its own memory (link.ld: KHEAP and KHEAP1; configs/system.py moves the
// second with its heap target) and its own data. Both are started together, so they run at the same
// time; each result is compared with one computed here from its own inputs.

#include "rt.h"

enum { NI = 20, NJ = 25, NK = 30 };

#ifndef RUNS
#define RUNS 1
#endif

struct problem {
  float A[NI * NK], B[NK * NJ], C[NI * NJ], R[NI * NJ], alpha, beta;
  struct kstatus status __attribute__((aligned(16)));
};
static struct problem P[2];
extern char __kheap_start[], __kheap_end[], __kheap1_start[], __kheap1_end[];

static void touch(char *lo, char *hi) {
  for (volatile char *p = lo; p < hi; p += 4096)
    *p = 0;
}

static void fill(struct problem *p, int seed) {
  p->alpha = seed ? 3.0f : 2.0f;
  p->beta = seed ? 1.0f : 3.0f;
  for (int i = 0; i < NI; i++)
    for (int k = 0; k < NK; k++)
      p->A[i * NK + k] = (float)((i + (2 + seed) * k) % 7 - 3);
  for (int k = 0; k < NK; k++)
    for (int j = 0; j < NJ; j++)
      p->B[k * NJ + j] = (float)((3 * k + (1 + seed) * j) % 5 - 2);
  for (int i = 0; i < NI; i++)
    for (int j = 0; j < NJ; j++)
      p->C[i * NJ + j] = (float)((i * j + seed) % 4);
}

#define SETUP(unit, p)                                                                             \
  do {                                                                                             \
    const void *args[6] = {(p)->A, (p)->B, &(p)->alpha, &(p)->beta, (p)->C, (p)->R};              \
    for (u64 i = 0; i < 6; i++)                                                                    \
      unit(K_SETARG, i, args[i]);                                                                  \
    unit(K_SETSTATUS, &(p)->status, 0);                                                            \
  } while (0)

int main(void) {
  touch(__kheap_start, __kheap_end);
  touch(__kheap1_start, __kheap1_end);
  fill(&P[0], 0);
  fill(&P[1], 1);
  SETUP(ROCC, &P[0]);
  SETUP(ROCC1, &P[1]);

  u64 cycles[2][RUNS];
  int bad[2] = {0, 0};
  for (int run = 0; run < RUNS; run++) {
    for (int u = 0; u < 2; u++) {
      for (int i = 0; i < NI * NJ; i++)
        P[u].R[i] = -1.0f;
      P[u].status.state = 0;
    }
    __asm__ volatile("fence" ::: "memory");
    ROCC(K_START, 0, 0);
    ROCC1(K_START, 0, 0);
    while (P[0].status.state != 2 || P[1].status.state != 2) {}
    for (int u = 0; u < 2; u++) {
      cycles[u][run] = P[u].status.cycles;
      struct problem *p = &P[u];
      for (int i = 0; i < NI; i++)
        for (int j = 0; j < NJ; j++) {
          float acc = 0.0f;
          for (int k = 0; k < NK; k++)
            acc += p->A[i * NK + k] * p->B[k * NJ + j];
          if (p->R[i * NJ + j] != p->alpha * acc + p->beta * p->C[i * NJ + j])
            bad[u]++;
        }
    }
  }

  for (int u = 0; u < 2; u++) {
    put(u ? "kernel 1, kernel cycles per run:" : "kernel 0, kernel cycles per run:");
    for (int run = 0; run < RUNS; run++) {
      put(" ");
      put_u(cycles[u][run]);
    }
    put("\n");
    put_u(bad[u]);
    put(" of ");
    put_u(RUNS * NI * NJ);
    put(" results wrong\n");
  }
  put(bad[0] || bad[1] ? "FAILED\n" : "PASSED\n");
  exit_(bad[0] || bad[1]);
}
