// Kernels from two generators on one Vanadis core at the same time: bambu's GEMM of the PyTorch model, on floats, on
// RoCC unit 0, and the integer GEMM of Calyx (gen_gemm.py) or CIRCT (examples/circt) on unit 1. Both are started, then waited for, and both results
// compared with the core's own.
//
// The calls are in kernel_unit_gemm.c (examples/rev_user) and int_unit.c. tests/calyx_test.sh and tests/circt_test.sh
// build and run it.
#include <stdint.h>
#include "rt.h"

enum { NI = 20, NJ = 25, NK = 30 };

void gemm_unit_start(const float *alpha, const float *beta, const float *C, const float *A, const float *B,
                     float *out);
void gemm_unit_wait(void);
unsigned long long gemm_unit_cycles(void);
void int_unit_start(int32_t *A, int32_t *B, int32_t *C, int32_t *out);
void int_unit_wait(void);
unsigned long long int_unit_cycles(void);

static float fA[NI * NK], fB[NK * NJ], fC[NI * NJ], fout[NI * NJ];
static float alpha = 1.5f, beta = 0.5f;
static int32_t iA[NI * NK], iB[NK * NJ], iC[NI * NJ], iout[NI * NJ];

int main(void) {
  for (int i = 0; i < NI * NK; i++) {
    iA[i] = (i * 29) % 199 - 99;
    fA[i] = iA[i] / 128.0f;
  }
  for (int i = 0; i < NK * NJ; i++) {
    iB[i] = (i * 37) % 201 - 100;
    fB[i] = iB[i] / 128.0f;
  }
  for (int i = 0; i < NI * NJ; i++) {
    iC[i] = (i * 53) % 301 - 150;
    fC[i] = iC[i] / 128.0f;
    iout[i] = 0x5a5a5a5a; // so that a result nobody wrote cannot pass
    fout[i] = 1e9f;
  }

  gemm_unit_start(&alpha, &beta, fC, fA, fB, fout);
  int_unit_start(iA, iB, iC, iout);
  int_unit_wait();
  gemm_unit_wait();

  int fbad = 0, ibad = 0;
  for (int i = 0; i < NI; i++)
    for (int j = 0; j < NJ; j++) {
      float facc = 0;
      int32_t iacc = 0;
      for (int k = 0; k < NK; k++) {
        facc += fA[i * NK + k] * fB[k * NJ + j];
        iacc += iA[i * NK + k] * iB[k * NJ + j];
      }
      const float d = fout[i * NJ + j] - (alpha * facc + beta * fC[i * NJ + j]);
      if (!(d < 1e-3f && d > -1e-3f))
        fbad++;
      if (iout[i * NJ + j] != 3 * iacc + 2 * iC[i * NJ + j])
        ibad++;
    }

  put("kernel cycles per run: ");
  put_dec(gemm_unit_cycles());
  put(" ");
  put_dec(int_unit_cycles());
  put("\nbambu: ");
  put_dec(fbad);
  put(", integer: ");
  put_dec(ibad);
  put(" of 500 results wrong\n");
  put(fbad || ibad ? "FAILED\n" : "PASSED\n");
  return fbad || ibad;
}
