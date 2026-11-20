// The gemm kernel on one RoCC unit of a Vanadis core, for a program that uses more than one kernel
// (two_kernels.c). bambu_kernel.h takes the unit from BK_UNIT, as a macro, so each kernel's calls are in a
// source file of their own, compiled with that kernel's unit: -DBK_UNIT=0 for this one. scripts/example_user.sh.
#include "gemm_kernel.h"

void gemm_unit_start(const float *alpha, const float *beta, const float *C, const float *A, const float *B,
                     float *out) {
  gemm_start(alpha, beta, C, A, B, out);
}
void gemm_unit_wait(void) { bk_wait(); }
unsigned long long gemm_unit_cycles(void) { return bk_cycles(); }
