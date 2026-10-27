// A program that uses the gemm kernel (PolyBench, MINI) as part of its own computation on a Rev core.
//
// It owns its data, calls the kernel twice and feeds the first result into the second call:
//
//     R1 = alpha1 * A * B + beta1 * C0       (kernel, started asynchronously)
//     R2 = alpha2 * A * B + beta2 * R1       (kernel, run after the first has finished)
//
// While the first call runs the core does work of its own, here the same computation on the core,
// which then serves as the reference for the result. Only gemm_kernel.h (generated for the kernel,
// it brings in bambu_kernel.h) is needed to use the kernel; rt.h is only here for output.
//
// Build:  see scripts/example_user.sh
#include "gemm_kernel.h"
#include "rt.h"

enum { NI = 20, NJ = 25, NK = 30 }; // gemm's MINI dataset
_Static_assert(GEMM_A_ELEMS == NI * NK, "the kernel was built for different dimensions");
_Static_assert(GEMM_B_ELEMS == NK * NJ, "the kernel was built for different dimensions");
_Static_assert(GEMM_C_ELEMS == NI * NJ, "the kernel was built for different dimensions");
_Static_assert(GEMM_OUT_ELEMS == NI * NJ, "the kernel was built for different dimensions");

// the kernel reads and writes these through its own memory port: ordinary static arrays
static float A[NI * NK], B[NK * NJ], C0[NI * NJ], R1[NI * NJ], R2[NI * NJ];
static float ref1[NI * NJ], ref2[NI * NJ];
static float alpha1 = 1.5f, beta1 = 0.5f, alpha2 = 2.0f, beta2 = 1.0f;

static uint32_t rng = 12345;
static float next_value(void) { // deterministic values in [-1, 1)
  rng = rng * 1664525u + 1013904223u;
  return (float)(int32_t)(rng >> 8) / (float)(1 << 23) - 1.0f;
}

// the same computation on the core: out = alpha * A * B + beta * C
static void gemm_on_core(float alpha, float beta, const float *C, float *out) {
  for (int i = 0; i < NI; i++)
    for (int j = 0; j < NJ; j++) {
      float acc = 0.0f;
      for (int k = 0; k < NK; k++)
        acc += A[i * NK + k] * B[k * NJ + j];
      out[i * NJ + j] = alpha * acc + beta * C[i * NJ + j];
    }
}

static float max_error(const float *got, const float *want, int n) {
  float worst = 0.0f;
  for (int i = 0; i < n; i++) {
    float d = got[i] - want[i], s = want[i] < 0 ? -want[i] : want[i];
    if (d < 0) d = -d;
    if (s < 1.0f) s = 1.0f;
    if (d / s > worst) worst = d / s;
  }
  return worst;
}

static void report(const char *what, uint64_t cycles, float err) {
  put(what);
  put(": ");
  put_dec(cycles);
  put(" kernel cycles, largest relative error ");
  put_dec((uint64_t)(err * 1e9f));
  put("e-9\n");
}

int main(void) {
  for (int i = 0; i < NI * NK; i++) A[i] = next_value();
  for (int i = 0; i < NK * NJ; i++) B[i] = next_value();
  for (int i = 0; i < NI * NJ; i++) C0[i] = next_value();

  // call 1: start the kernel, work on the core meanwhile, then wait for it
  gemm_start(&alpha1, &beta1, C0, A, B, R1);
  gemm_on_core(alpha1, beta1, C0, ref1); // reads A, B and C0, which the kernel only reads too
  bk_wait();
  const uint64_t cycles1 = bk_cycles();
  const float err1 = max_error(R1, ref1, NI * NJ);

  // call 2: the first result is the C input
  gemm_run(&alpha2, &beta2, R1, A, B, R2);
  const uint64_t cycles2 = bk_cycles();
  gemm_on_core(alpha2, beta2, R1, ref2);
  const float err2 = max_error(R2, ref2, NI * NJ);

  report("call 1", cycles1, err1);
  report("call 2", cycles2, err2);
  const int ok = err1 < 1e-4f && err2 < 1e-4f;
  put(ok ? "PASSED\n" : "FAILED\n");
  return !ok;
}
