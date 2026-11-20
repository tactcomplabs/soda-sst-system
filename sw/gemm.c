// Drives the gemm (PolyBench, MINI) kernel, a RoCC accelerator of this core: C' = alpha*A*B + beta*C.
//
// The program sets up the data, hands the kernel the pointers, starts it, waits, and compares its
// result with one computed here. The values are small integers, so the float arithmetic is exact
// and the kernel's order of summation does not matter.

#include "rt.h"

enum { NI = 20, NJ = 25, NK = 30 };

#ifndef RUNS
#define RUNS 1 // how many times the kernel is run back to back; the first run has cold caches
#endif

static float A[NI * NK], B[NK * NJ], C[NI * NJ], R[NI * NJ], alpha, beta;
static struct kstatus status __attribute__((aligned(16)));
extern char __kheap_start[], __kheap_end[]; // the kernel's own memory, reserved by link.ld

int main(void) {
  // the kernel's own heap is in the address space (link.ld) but no page of it has been touched yet
  for (volatile char *p = __kheap_start; p < __kheap_end; p += 4096)
    *p = 0;

  alpha = 2.0f;
  beta = 3.0f;
  for (int i = 0; i < NI; i++)
    for (int k = 0; k < NK; k++)
      A[i * NK + k] = (float)((i + 2 * k) % 7 - 3);
  for (int k = 0; k < NK; k++)
    for (int j = 0; j < NJ; j++)
      B[k * NJ + j] = (float)((3 * k + j) % 5 - 2);
  for (int i = 0; i < NI; i++)
    for (int j = 0; j < NJ; j++) {
      C[i * NJ + j] = (float)((i * j) % 4);
    }

  // forward_kernel(A, B, alpha, beta, C, result): the order soda-opt's outlining derived from first use
#ifdef SWAP_ALPHA_BETA // a deliberately wrong run, to see that the comparison fails
  const void *args[6] = {A, B, &beta, &alpha, C, R};
#else
  const void *args[6] = {A, B, &alpha, &beta, C, R};
#endif
  for (u64 i = 0; i < 6; i++)
    ROCC(K_SETARG, i, args[i]);
  ROCC(K_SETSTATUS, &status, 0);

  u64 cycles[RUNS];
  int bad = 0, firstbad = -1;
  for (int run = 0; run < RUNS; run++) {
    for (int i = 0; i < NI * NJ; i++)
      R[i] = -1.0f; // so a result left by the previous run cannot pass
    status.state = 0; // so is a status left by it: the accelerator writes 1 and then 2
    __asm__ volatile("fence" ::: "memory"); // the data is in the cache before the kernel looks
    ROCC(K_START, 0, 0);
    while (status.state != 2) {}
    cycles[run] = status.cycles;

    for (int i = 0; i < NI; i++)
      for (int j = 0; j < NJ; j++) {
        float acc = 0.0f;
        for (int k = 0; k < NK; k++)
          acc += A[i * NK + k] * B[k * NJ + j];
        const float want = alpha * acc + beta * C[i * NJ + j];
        if (R[i * NJ + j] != want && !bad++)
          firstbad = run * NI * NJ + i * NJ + j;
      }
  }

  put("gemm on the kernel, kernel cycles per run:");
  for (int run = 0; run < RUNS; run++) {
    put(" ");
    put_u(cycles[run]);
  }
  put("\n");
  put_u(bad);
  put(" of ");
  put_u(RUNS * NI * NJ);
  put(" results wrong\n");
  if (bad) {
    put("first wrong result ");
    put_u(firstbad);
    put("\n");
  }
  put(bad ? "FAILED\n" : "PASSED\n");
  return bad != 0;
}
