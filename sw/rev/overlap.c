// Does the core work while the kernel runs? The gemm kernel (as in gemm.c) and some independent
// work of the core's own, timed with the core's cycle counter:
//
//   work      the work alone
//   kernel    start, wait: the kernel alone (kernel warm: one run first)
//   overlap   start, the work, wait
//
// If they overlap, overlap is close to the longer of work and kernel, not their sum (the test
// fails if it is more than 15% above the longer). Two kinds of
// work: alu (registers only, nothing shared with the kernel) and mem (streams an array of its own,
// through the same L1 the kernel uses, so the two compete for it). The kernel's result is checked
// at the end, and the work's checksum must be the same alone and while the kernel runs.

#include "rt.h"

enum { NI = 20, NJ = 25, NK = 30 };

#ifndef ALU_ITERS
#define ALU_ITERS 40000 // iterations of the alu work
#endif
#ifndef MEM_PASSES
#define MEM_PASSES 12 // passes over the array of the mem work
#endif
enum { BUFWORDS = 1024 }; // 4 KiB

static float A[NI * NK], B[NK * NJ], C[NI * NJ], R[NI * NJ], alpha = 2.0f, beta = 3.0f;
static uint32_t buf[BUFWORDS];

static inline uint64_t cycles_now(void) {
  uint64_t c;
  __asm__ volatile("rdcycle %0" : "=r"(c)::"memory");
  return c;
}

static uint64_t work_alu(void) {
  uint64_t x = 0x9e3779b97f4a7c15ull, sum = 0;
  for (int i = 0; i < ALU_ITERS; i++) {
    x = x * 6364136223846793005ull + 1442695040888963407ull;
    sum += x >> 33;
  }
  return sum;
}

static uint64_t work_mem(void) {
  for (int i = 0; i < BUFWORDS; i++)
    buf[i] = (uint32_t)i;
  uint64_t sum = 0;
  for (int p = 0; p < MEM_PASSES; p++)
    for (int i = 0; i < BUFWORDS; i++) {
      buf[i] = buf[i] * 3u + (uint32_t)p;
      sum += buf[i];
    }
  return sum;
}

static void kernel_run(void) {
  KSTART();
  while (KSTATUS() != 2) {}
}

static int bad_results(void) {
  int bad = 0;
  for (int i = 0; i < NI; i++)
    for (int j = 0; j < NJ; j++) {
      float acc = 0.0f;
      for (int k = 0; k < NK; k++)
        acc += A[i * NK + k] * B[k * NJ + j];
      if (R[i * NJ + j] != alpha * acc + beta * C[i * NJ + j])
        bad++;
    }
  return bad;
}

static uint64_t work_alone, kernel_alone, both, still_running, checksum_alone, checksum_both;
static int mismatch, no_overlap;

static void measure(const char *name, uint64_t (*work)(void)) {
  uint64_t t0 = cycles_now();
  checksum_alone = work();
  work_alone = cycles_now() - t0;

  for (int i = 0; i < NI * NJ; i++)
    R[i] = -1.0f;
  t0 = cycles_now();
  kernel_run();
  kernel_alone = cycles_now() - t0;
  const uint64_t kernel_cycles = KCYCLES();

  for (int i = 0; i < NI * NJ; i++)
    R[i] = -1.0f;
  t0 = cycles_now();
  KSTART();
  checksum_both = work();
  still_running = KSTATUS() == 1; // the kernel was still running when the work finished
  while (KSTATUS() != 2) {}
  both = cycles_now() - t0;
  if (bad_results())
    mismatch++;
  if (checksum_both != checksum_alone)
    mismatch++;
  const uint64_t longer = work_alone > kernel_alone ? work_alone : kernel_alone;
  if (both * 100 > longer * 115)
    no_overlap++;

  put(name);
  put(": work ");
  put_dec(work_alone);
  put(", kernel ");
  put_dec(kernel_alone);
  put(" (");
  put_dec(kernel_cycles);
  put(" kernel clocks), kernel + work ");
  put_dec(work_alone + kernel_alone);
  put(", overlapped ");
  put_dec(both);
  put(still_running ? ", kernel still running when the work ended\n" : ", work ended after the kernel\n");
}

int main(void) {
  for (int i = 0; i < NI; i++)
    for (int k = 0; k < NK; k++)
      A[i * NK + k] = (float)((i + 2 * k) % 7 - 3);
  for (int k = 0; k < NK; k++)
    for (int j = 0; j < NJ; j++)
      B[k * NJ + j] = (float)((3 * k + j) % 5 - 2);
  for (int i = 0; i < NI * NJ; i++)
    C[i] = (float)(((i / NJ) * (i % NJ)) % 4);

  const void *args[6] = {A, B, &alpha, &beta, C, R};
  for (uint64_t i = 0; i < 6; i++)
    KSETARG(i, args[i]);
  kernel_run(); // warm the caches

  put("core cycles\n");
  measure("alu", work_alu);
  measure("mem", work_mem);
  if (no_overlap)
    put("the work and the kernel did not overlap\n");
  if (mismatch)
    put("a result or a checksum is wrong\n");
  put(mismatch || no_overlap ? "FAILED\n" : "PASSED\n");
  return mismatch || no_overlap;
}
