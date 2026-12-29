// A program that uses a TensorFlow model: the encoder of soda-benchmarks' EELS model, which maps an electron
// energy-loss spectrum of 240 channels to the 16 means of its latent space (z_mean), from the generated
// eels_kernel.h. The network's weights are constants in the kernel's own memory, not data of the program, so
// the core cannot compute the same thing; the program compares with what TensorFlow computes for the same
// spectrum instead (eels_data.h), within the tolerance its model.json's check uses.
//
// Build and run: scripts/example_eels.sh. On a Rev core the run needs the kernel's constants (--globals
// <package>/eels_globals.mem); on a Vanadis core the header writes them itself, at the first eels_start.
#include "eels_kernel.h"
#include "eels_data.h"
#include "rt.h"

enum { CHANNELS = 240, LATENT = 16 };
_Static_assert(EELS_X1_ELEMS == CHANNELS && EELS_Z_MEAN_ELEMS == LATENT,
               "the kernel was built for different dimensions");

static float spectrum[CHANNELS], z_mean[LATENT];

int main(void) {
  // the spectrum, as a program would read it into a buffer of its own
  for (int i = 0; i < CHANNELS; i++)
    spectrum[i] = eels_spectrum[i];

  eels_run(spectrum, z_mean);
  const uint64_t cycles = bk_cycles();

  // the check of the model's model.json: |kernel - TensorFlow| / max(1, |TensorFlow|) <= 1e-3
  float worst = 0.0f;
  int wrong = 0;
  for (int i = 0; i < LATENT; i++) {
    const float want = eels_z_mean_tensorflow[i];
    const float d = z_mean[i] > want ? z_mean[i] - want : want - z_mean[i];
    const float scale = want > 1.0f ? want : want < -1.0f ? -want : 1.0f;
    const float err = d / scale;
    if (!(err <= 1e-3f)) wrong++; // also catches NaN
    if (err > worst) worst = err;
  }

  put("eels: ");
  put_dec(cycles);
  put(" kernel cycles, largest error against TensorFlow ");
  put_dec((uint64_t)(worst * 1e9f));
  put("e-9, ");
  put_dec((uint64_t)wrong);
  put(" of 16 out of tolerance\n");
  put(wrong == 0 ? "PASSED\n" : "FAILED\n");
  return wrong != 0;
}
