// The bicg kernel on RoCC unit 1 of a Vanadis core (-DBK_UNIT=1), next to gemm on unit 0: see
// kernel_unit_gemm.c and two_kernels.c.
#include "bicg_kernel.h"

void bicg_unit_start(const float *A, const float *p, const float *r, float *s, float *q) {
  bicg_start(A, p, r, s, q);
}
void bicg_unit_wait(void) { bk_wait(); }
unsigned long long bicg_unit_cycles(void) { return bk_cycles(); }
