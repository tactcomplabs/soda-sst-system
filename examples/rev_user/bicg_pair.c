// A program that uses the bicg kernel (PolyBench, MINI) from its own code: two results from one call.
//
//     s = A^T * r        q = A * p
//
// bicg takes its parameters in a different order than forward(A, p, r) lists them (soda-opt's outlining
// pass orders them by first use: A, r, p), and returns two tensors; the generated bicg_kernel.h hides both. The core
// computes the same thing and compares.
//
// Build: see scripts/example_user.sh
#include "bicg_kernel.h"
#include "rt.h"

enum { N = 42, M = 38 }; // bicg's MINI dataset: A is N x M
_Static_assert(BICG_A_ELEMS == N * M, "the kernel was built for different dimensions");
_Static_assert(BICG_P_ELEMS == M && BICG_R_ELEMS == N, "the kernel was built for different dimensions");
_Static_assert(BICG_OUT0_ELEMS == M && BICG_OUT1_ELEMS == N, "the kernel was built for different dimensions");

static float A[N * M], p[M], r[N], s[M], q[N];

static uint32_t rng = 777;
static float next_value(void) { // deterministic values in [-1, 1)
  rng = rng * 1664525u + 1013904223u;
  return (float)(int32_t)(rng >> 8) / (float)(1 << 23) - 1.0f;
}

int main(void) {
  for (int i = 0; i < N * M; i++) A[i] = next_value();
  for (int j = 0; j < M; j++) p[j] = next_value();
  for (int i = 0; i < N; i++) r[i] = next_value();

  bicg_run(A, p, r, s, q); // results last, in the order forward() returns them: (s, q)
  const uint64_t cycles = bk_cycles();

  float worst = 0.0f;
  for (int j = 0; j < M; j++) {
    float acc = 0.0f;
    for (int i = 0; i < N; i++)
      acc += A[i * M + j] * r[i];
    float d = s[j] - acc, m = acc < 0 ? -acc : acc;
    d = d < 0 ? -d : d;
    if (d / (m < 1.0f ? 1.0f : m) > worst) worst = d / (m < 1.0f ? 1.0f : m);
  }
  for (int i = 0; i < N; i++) {
    float acc = 0.0f;
    for (int j = 0; j < M; j++)
      acc += A[i * M + j] * p[j];
    float d = q[i] - acc, m = acc < 0 ? -acc : acc;
    d = d < 0 ? -d : d;
    if (d / (m < 1.0f ? 1.0f : m) > worst) worst = d / (m < 1.0f ? 1.0f : m);
  }

  put("bicg: ");
  put_dec(cycles);
  put(" kernel cycles, largest relative error ");
  put_dec((uint64_t)(worst * 1e9f));
  put("e-9\n");
  const int ok = worst < 1e-4f;
  put(ok ? "PASSED\n" : "FAILED\n");
  return !ok;
}
