// trmm and symm (PolyBench, MINI) from a program of its own: two kernels that carry constant tables in their own
// memory, which the generated header writes there (on a Vanadis core: <kernel>_start() does it; a Rev core's
// configuration loads them with globals_file). Each result is checked against the same computation on the core.
//
//   trmm:  out = alpha * (tril(A) + I)^T * B                  (the PyTorch module: A is 20x20, B 20x30)
//   symm:  out = beta * C + alpha * A_sym * B                 (A symmetric, its lower triangle stored)
//
// One kernel per program here (-DUSE_TRMM or -DUSE_SYMM), since a kernel's header brings in its own memory.
#ifdef USE_SYMM
#include "symm_kernel.h"
#else
#include "trmm_kernel.h"
#endif
#include "rt.h"

enum { M = 20, N = 30 };
static float A[M * M], B[M * N], C[M * N], out[M * N], ref[M * N];
static float alpha = 1.5f, beta = 1.2f;

static uint32_t rng = 777;
static float next_value(void) {
  rng = rng * 1664525u + 1013904223u;
  return (float)(int32_t)(rng >> 8) / (float)(1 << 23) - 1.0f;
}

int main(void) {
  for (int i = 0; i < M * M; i++) A[i] = next_value();
  for (int i = 0; i < M * N; i++) B[i] = next_value();
  for (int i = 0; i < M * N; i++) C[i] = next_value();

#ifdef USE_SYMM
  static float Cres[M * N];
  for (int i = 0; i < M * N; i++) Cres[i] = C[i];
  for (int i = 0; i < M; i++) // PolyBench's symm
    for (int j = 0; j < N; j++) {
      float temp2 = 0;
      for (int k = 0; k < i; k++) {
        Cres[k * N + j] += alpha * B[i * N + j] * A[i * M + k];
        temp2 += B[k * N + j] * A[i * M + k];
      }
      Cres[i * N + j] = beta * Cres[i * N + j] + alpha * B[i * N + j] * A[i * M + i] + alpha * temp2;
    }
  for (int i = 0; i < M * N; i++) ref[i] = Cres[i];
  symm_run(&alpha, &beta, C, A, B, out);
  const char *name = "symm";
#else
  for (int i = 0; i < M; i++)
    for (int j = 0; j < N; j++) {
      float acc = (1.0f + A[i * M + i]) * B[i * N + j]; // the module's tril(A) + I counts the diagonal twice
      for (int k = i + 1; k < M; k++)
        acc += A[k * M + i] * B[k * N + j];
      ref[i * N + j] = alpha * acc;
    }
  trmm_run(&alpha, A, B, out);
  const char *name = "trmm";
#endif
  const uint64_t cycles = bk_cycles();

  float worst = 0.0f;
  for (int i = 0; i < M * N; i++) {
    float d = out[i] - ref[i], s = ref[i] < 0 ? -ref[i] : ref[i];
    if (d < 0) d = -d;
    if (s < 1.0f) s = 1.0f;
    if (d / s > worst) worst = d / s;
  }
  put(name);
  put(": ");
  put_dec(cycles);
  put(" kernel cycles, largest relative error ");
  put_dec((uint64_t)(worst * 1e9f));
  put("e-9\n");
  const int ok = worst < 1e-4f;
  put(ok ? "PASSED\n" : "FAILED\n");
  return !ok;
}
