// Drives the gemm (PolyBench, MINI) kernel, a RoCC accelerator of this core: C' = alpha*A*B + beta*C.
//
// The program sets up the data, hands the kernel the pointers, starts it, waits, and compares its
// result with one computed here. The values are small integers, so the float arithmetic is exact
// and the kernel's order of summation does not matter.

#include "rt.h"

enum { NI = 20, NJ = 25, NK = 30 };

static float A[NI * NK], B[NK * NJ], C[NI * NJ], R[NI * NJ], alpha, beta;
static struct kstatus status __attribute__((aligned(16)));

int main(void) {
  // the kernel's own heap is in the address space but no page of it has been touched yet
  volatile char *heap = (volatile char *)0x40000000;
  for (u64 off = 0; off < 0x61000; off += 4096)
    heap[off] = 0;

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
      R[i * NJ + j] = -1.0f;
    }

  // forward_kernel(A, B, alpha, beta, C, result): the order bambu derived from first use
#ifdef SWAP_ALPHA_BETA // a deliberately wrong run, to see that the comparison fails
  const void *args[6] = {A, B, &beta, &alpha, C, R};
#else
  const void *args[6] = {A, B, &alpha, &beta, C, R};
#endif
  for (u64 i = 0; i < 6; i++)
    ROCC(K_SETARG, i, args[i]);
  ROCC(K_SETSTATUS, &status, 0);
  __asm__ volatile("fence" ::: "memory"); // the data is in the cache before the kernel looks
  ROCC(K_START, 0, 0);
  while (status.state != 2) {}
  const u64 cycles = status.cycles;

  int bad = 0, firstbad = -1;
  for (int i = 0; i < NI; i++)
    for (int j = 0; j < NJ; j++) {
      float acc = 0.0f;
      for (int k = 0; k < NK; k++)
        acc += A[i * NK + k] * B[k * NJ + j];
      const float want = alpha * acc + beta * C[i * NJ + j];
      if (R[i * NJ + j] != want) {
        if (!bad++)
          firstbad = i * NJ + j;
      }
    }

  put("gemm on the kernel: ");
  put_u(cycles);
  put(" kernel cycles, ");
  put_u(bad);
  put(" of ");
  put_u(NI * NJ);
  put(" results wrong\n");
  if (bad) {
    put("first wrong element ");
    put_u(firstbad);
    put("\n");
  }
  put(bad ? "FAILED\n" : "PASSED\n");
  return bad != 0;
}
