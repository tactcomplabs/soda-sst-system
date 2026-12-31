// The integer GEMM on a RoCC unit of its own, for two_tools.c. bambu_kernel.h is a header for one unit, so each kernel's
// calls are in a source file of their own, compiled with its unit: -DBK_UNIT=1 for this one. KERNEL_H is the kernel's
// header and KERNEL_START its function, as in gemm_rev.c.
#include KERNEL_H

void int_unit_start(int32_t *A, int32_t *B, int32_t *C, int32_t *out) { KERNEL_START(A, B, C, out); }
void int_unit_wait(void) { bk_wait(); }
unsigned long long int_unit_cycles(void) { return bk_cycles(); }
