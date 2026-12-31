// Calyx's GEMM on a RoCC unit of its own, for two_tools.c. bambu_kernel.h is a header for one unit, so each kernel's
// calls are in a source file of their own, compiled with its unit: -DBK_UNIT=1 for this one.
#include "calyxgemm_kernel.h"

void calyx_unit_start(int32_t *A, int32_t *B, int32_t *C, int32_t *out) { calyxgemm_start(A, B, C, out); }
void calyx_unit_wait(void) { bk_wait(); }
unsigned long long calyx_unit_cycles(void) { return bk_cycles(); }
