// running_sum.mlir on a Rev or a Vanadis core: a[i] = k * a[i - 1] + a[i] in place, on 16-bit integers. It has what the
// GEMM does not: an integer argument, an array that is read and written, and loads that need an earlier store.
//
// Every run has another k and other data; the result is compared with the core's own. tests/circt_test.sh runs it.
#include "rt.h"
#include "circtsum_kernel.h"

enum { N = CIRCTSUM_a_ELEMS, RUNS = 3 };

static int16_t a[N], expected[N];

int main(void) {
  static const int16_t ks[RUNS] = {-3, 7, -32768};
  uint64_t cycles[RUNS];
  int bad = 0;
  for (int run = 0; run < RUNS; run++) {
    for (int i = 0; i < N; i++)
      expected[i] = a[i] = (int16_t)(i * 7919 + 101 * run);
    for (int i = 1; i < N; i++)
      expected[i] = (int16_t)(ks[run] * expected[i - 1] + expected[i]);
    circtsum_run(a, ks[run]);
    cycles[run] = bk_cycles();
#ifdef CORRUPT // a deliberately wrong result, to see that the comparison fails
    a[N - 1]++;
#endif
    for (int i = 0; i < N; i++)
      bad += a[i] != expected[i];
  }
  put("kernel cycles per run:");
  for (int run = 0; run < RUNS; run++) {
    put(" ");
    put_dec(cycles[run]);
  }
  put("\n");
  put_dec(bad);
  put(" of ");
  put_dec(RUNS * N);
  put(" results wrong\n");
  put(bad ? "FAILED\n" : "PASSED\n");
  return bad != 0;
}
