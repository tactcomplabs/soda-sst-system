// A program that uses two different kernels at once, on a Vanadis core: gemm on RoCC unit 0 and bicg on
// unit 1, both started, both running while the core waits, then both checked against the core's own
// computation.
//
// Each kernel's calls are in a file of its own (kernel_unit_gemm.c, kernel_unit_bicg.c), compiled with the
// kernel's unit (-DBK_UNIT=n): bambu_kernel.h is a header for one unit. The program is linked with the
// second kernel's memory at its own address (sw/link.ld KHEAP1), and the system moves the kernel there
// (--kernel bicg:<model>:0x50000000). Build and run: scripts/example_user.sh.
#include <stdint.h>
#include "rt.h"

#define GEMM_NI 20
#define GEMM_NJ 25
#define GEMM_NK 30
#define BICG_N 42
#define BICG_M 38

void gemm_unit_start(const float *alpha, const float *beta, const float *C, const float *A, const float *B,
                     float *out);
void gemm_unit_wait(void);
unsigned long long gemm_unit_cycles(void);
void bicg_unit_start(const float *A, const float *p, const float *r, float *s, float *q);
void bicg_unit_wait(void);
unsigned long long bicg_unit_cycles(void);

static float gA[GEMM_NI * GEMM_NK], gB[GEMM_NK * GEMM_NJ], gC[GEMM_NI * GEMM_NJ], gout[GEMM_NI * GEMM_NJ];
static float alpha = 1.5f, beta = 0.5f;
static float bA[BICG_N * BICG_M], bp[BICG_M], br[BICG_N], bs[BICG_M], bq[BICG_N];

static uint32_t rng = 4242;
static float next_value(void) { // deterministic values in [-1, 1)
  rng = rng * 1664525u + 1013904223u;
  return (float)(int32_t)(rng >> 8) / (float)(1 << 23) - 1.0f;
}

static float rel(float got, float want) {
  float d = got - want, m = want < 0 ? -want : want;
  d = d < 0 ? -d : d;
  return d / (m < 1.0f ? 1.0f : m);
}

int main(void) {
  for (int i = 0; i < GEMM_NI * GEMM_NK; i++) gA[i] = next_value();
  for (int i = 0; i < GEMM_NK * GEMM_NJ; i++) gB[i] = next_value();
  for (int i = 0; i < GEMM_NI * GEMM_NJ; i++) gC[i] = next_value();
  for (int i = 0; i < BICG_N * BICG_M; i++) bA[i] = next_value();
  for (int i = 0; i < BICG_M; i++) bp[i] = next_value();
  for (int i = 0; i < BICG_N; i++) br[i] = next_value();

  gemm_unit_start(&alpha, &beta, gC, gA, gB, gout); // both running at once
  bicg_unit_start(bA, bp, br, bs, bq);
  gemm_unit_wait();
  bicg_unit_wait();

  float worst = 0.0f;
  for (int i = 0; i < GEMM_NI; i++)
    for (int j = 0; j < GEMM_NJ; j++) {
      float acc = 0.0f;
      for (int k = 0; k < GEMM_NK; k++) acc += gA[i * GEMM_NK + k] * gB[k * GEMM_NJ + j];
      float e = rel(gout[i * GEMM_NJ + j], alpha * acc + beta * gC[i * GEMM_NJ + j]);
      if (e > worst) worst = e;
    }
  for (int j = 0; j < BICG_M; j++) {
    float acc = 0.0f;
    for (int i = 0; i < BICG_N; i++) acc += bA[i * BICG_M + j] * br[i];
    float e = rel(bs[j], acc);
    if (e > worst) worst = e;
  }
  for (int i = 0; i < BICG_N; i++) {
    float acc = 0.0f;
    for (int j = 0; j < BICG_M; j++) acc += bA[i * BICG_M + j] * bp[j];
    float e = rel(bq[i], acc);
    if (e > worst) worst = e;
  }

  put("gemm (unit 0): ");
  put_dec(gemm_unit_cycles());
  put(" kernel cycles; bicg (unit 1): ");
  put_dec(bicg_unit_cycles());
  put(" kernel cycles; largest relative error ");
  put_dec((uint64_t)(worst * 1e9f));
  put("e-9\n");
  const int ok = worst < 1e-4f;
  put(ok ? "PASSED\n" : "FAILED\n");
  return !ok;
}
