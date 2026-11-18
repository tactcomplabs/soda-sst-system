// A program that uses a kernel that is not a PolyBench one: out = relu(a + b) on vectors of 64 floats
// (soda-benchmarks' benches/Custom/vadd_relu), from the generated vadd_relu_kernel.h. The core computes the
// same thing and compares; the data has negative sums, so the rectifier matters.
//
// Build: see scripts/example_user.sh
#include "vadd_relu_kernel.h"
#include "rt.h"

enum { N = 64 }; // the MINI dataset of vadd_relu
_Static_assert(VADD_RELU_A_ELEMS == N && VADD_RELU_B_ELEMS == N && VADD_RELU_OUT_ELEMS == N,
               "the kernel was built for different dimensions");

static float a[N], b[N], out[N];

int main(void) {
  for (int i = 0; i < N; i++) {
    a[i] = (float)((i * 7) % N) / (float)N - 0.5f;
    b[i] = (float)((i * 3 + 1) % N) / (float)N - 0.5f;
  }

  vadd_relu_run(a, b, out);
  const uint64_t cycles = bk_cycles();

  int wrong = 0, clipped = 0;
  for (int i = 0; i < N; i++) {
    float s = a[i] + b[i];
    float want = s > 0.0f ? s : 0.0f;
    clipped += s < 0.0f;
    float d = out[i] - want;
    if (d < -1e-6f || d > 1e-6f) wrong++;
  }

  put("vadd_relu: ");
  put_dec(cycles);
  put(" kernel cycles, ");
  put_dec((uint64_t)clipped);
  put(" sums clipped to 0, ");
  put_dec((uint64_t)wrong);
  put(" of 64 wrong\n");
  put(wrong == 0 ? "PASSED\n" : "FAILED\n");
  return wrong != 0;
}
