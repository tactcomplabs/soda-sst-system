#include <stdint.h>
#include <string.h>

// Rev's own syscall wrappers: newlib's stdio needs brk(0) to return the current break, which Rev
// treats as out of memory.
#include "syscalls.h"

static void put(const char *s) { rev_write(1, s, strlen(s)); }
static void put_hex(uint64_t v) {
  char b[19] = "0x";
  int n = 2;
  int started = 0;
  for (int i = 60; i >= 0; i -= 4) {
    int d = (v >> i) & 15;
    if (d || started || i == 0) {
      b[n++] = "0123456789abcdef"[d];
      started = 1;
    }
  }
  b[n] = 0;
  put(b);
}
static void put_dec(uint64_t v) {
  char b[21];
  int n = 20;
  b[n] = 0;
  do {
    b[--n] = '0' + v % 10;
    v /= 10;
  } while (v);
  put(b + n);
}


// The gemm (PolyBench, MINI) kernel as a Rev coprocessor: C' = alpha*A*B + beta*C.
//
// The program sets up the data, hands the kernel the pointers, starts it, waits, and compares its
// result with one computed here. The values are small integers, so the float arithmetic is exact
// and the kernel's order of summation does not matter. Instructions: see
// src/rev/BambuKernelRevCoProc.h (rd is never a source register: "=&r").

#define KSETARG(i, v) __asm__ volatile(".insn r 0x0b, 0, 0, x0, %0, %1" ::"r"((uint64_t)(i)), "r"((uint64_t)(v)) : "memory")
#define KSTART() __asm__ volatile(".insn r 0x0b, 0, 1, x0, x0, x0" ::: "memory")
#define KSTATUS()                                                                                  \
  ({                                                                                               \
    uint64_t r_;                                                                                   \
    __asm__ volatile(".insn r 0x0b, 0, 2, %0, x0, x0" : "=&r"(r_)::"memory");                       \
    r_;                                                                                            \
  })
#define KCYCLES()                                                                                  \
  ({                                                                                               \
    uint64_t r_;                                                                                   \
    __asm__ volatile(".insn r 0x0b, 0, 3, %0, x0, x0" : "=&r"(r_)::"memory");                       \
    r_;                                                                                            \
  })

enum { NI = 20, NJ = 25, NK = 30 };

#ifndef RUNS
#define RUNS 1 // how many times the kernel is run back to back; the first run has cold caches
#endif

static float A[NI * NK], B[NK * NJ], C[NI * NJ], R[NI * NJ], alpha, beta;

int main(void) {
  alpha = 2.0f;
  beta = 3.0f;
  for (int i = 0; i < NI; i++)
    for (int k = 0; k < NK; k++)
      A[i * NK + k] = (float)((i + 2 * k) % 7 - 3);
  for (int k = 0; k < NK; k++)
    for (int j = 0; j < NJ; j++)
      B[k * NJ + j] = (float)((3 * k + j) % 5 - 2);
  for (int i = 0; i < NI; i++)
    for (int j = 0; j < NJ; j++)
      C[i * NJ + j] = (float)((i * j) % 4);

  // forward_kernel(A, B, alpha, beta, C, result): the order bambu derived from first use
#ifdef SWAP_ALPHA_BETA // a deliberately wrong run, to see that the comparison fails
  const void *args[6] = {A, B, &beta, &alpha, C, R};
#else
  const void *args[6] = {A, B, &alpha, &beta, C, R};
#endif
  for (uint64_t i = 0; i < 6; i++)
    KSETARG(i, args[i]);

  uint64_t cycles[RUNS];
  int bad = 0, firstbad = -1;
  for (int run = 0; run < RUNS; run++) {
    for (int i = 0; i < NI * NJ; i++)
      R[i] = -1.0f; // so a result left by the previous run cannot pass
    KSTART();       // waits for the stores above to be done
    while (KSTATUS() != 2) {}
    cycles[run] = KCYCLES();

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
    put_dec(cycles[run]);
  }
  put("\n");
  put_dec(bad);
  put(" of ");
  put_dec(RUNS * NI * NJ);
  put(" results wrong\n");
  if (bad) {
    put("first wrong result ");
    put_dec(firstbad);
    put("\n");
  }
  put(bad ? "FAILED\n" : "PASSED\n");
  return bad != 0;
}
