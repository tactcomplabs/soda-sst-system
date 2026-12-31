// The integer GEMM of gen_gemm.py on a Rev or a Vanadis core, as its accelerator: out = 3 * A x B + 2 * C on 32-bit integers.
//
// The program writes the data, runs the kernel RUNS times on it and compares each result with the same computation on
// the core. Every run has other values in A, written just before the start and so still dirty in the L1: a kernel that
// did not see the core's last stores would give the previous run's result.
//
// KERNEL_H is the kernel's header (scripts/build_calyx_kernel.sh writes it) and KERNEL_RUN its function, so that any
// kernel with these four arguments can be put in Calyx's place.

#include "rt.h"
#include KERNEL_H

#ifndef NI // the sizes the kernel was generated with
#define NI 20
#define NJ 25
#define NK 30
#endif

#ifndef RUNS
#define RUNS 3
#endif

static int32_t A[NI * NK], B[NK * NJ], C[NI * NJ], out[NI * NJ];

int main(void) {
  uint64_t cycles[RUNS];
  int bad = 0;
  for (int i = 0; i < NK * NJ; i++)
    B[i] = (i * 37) % 201 - 100;
  for (int i = 0; i < NI * NJ; i++)
    C[i] = (i * 53) % 301 - 150;
  for (int run = 0; run < RUNS; run++) {
    for (int i = 0; i < NI * NJ; i++)
      out[i] = 0x5a5a5a5a; // so that a result nobody wrote cannot pass
    for (int i = 0; i < NI * NK; i++)
      A[i] = (i * 29 + 7 * run) % 199 - 99;
#ifdef BAD_POINTER // an address the system has no memory at, to see that the run stops
    KERNEL_RUN((int32_t *)BAD_POINTER, B, C, out);
#else
    KERNEL_RUN(A, B, C, out);
#endif
    cycles[run] = bk_cycles();
#ifdef CORRUPT // a deliberately wrong result, to see that the comparison fails
    out[NI * NJ - 1]++;
#endif
    for (int i = 0; i < NI; i++)
      for (int j = 0; j < NJ; j++) {
        int32_t acc = 0;
        for (int k = 0; k < NK; k++)
          acc += A[i * NK + k] * B[k * NJ + j];
        if (out[i * NJ + j] != 3 * acc + 2 * C[i * NJ + j])
          bad++;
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
  put_dec(RUNS * NI * NJ);
  put(" results wrong\n");
  put(bad ? "FAILED\n" : "PASSED\n");
  return bad != 0;
}
