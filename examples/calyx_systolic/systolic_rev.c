// The systolic array of gen_systolic.py on a Rev core, as its coprocessor: out = A x B on 32-bit integers.
//
// The array has a memory, and so an argument, for each row of A, each column of B and each row of out: too many for a
// function call to read well, so the program sets them in a loop with bk_set_arg. They stay set from run to run. B is
// stored by columns. The arrays are aligned to a cache line, so that no wide request is split over two.
//
// The program writes the data, runs the kernel RUNS times on it and compares each result with the same computation on
// the core. Every run has other values in A, written just before the start and so still dirty in the L1: a kernel that
// did not see the core's last stores would give the previous run's result.
//
// ROWS, COLS and DEPTH have to be the ones the kernel was generated with; its width of loads and stores does not
// matter here. The core cycles need a machine with Zicntr (rev_system.py --machine RV64GC_Zicntr_Xcoproc).

#include "bambu_kernel.h"
#include "rt.h"

#ifndef ROWS
#define ROWS 8
#define COLS 8
#define DEPTH 32
#endif
#ifndef RUNS
#define RUNS 3
#endif

static int32_t A[ROWS][DEPTH] __attribute__((aligned(64)));
static int32_t Bt[COLS][DEPTH] __attribute__((aligned(64))); // Bt[c] is column c of B
static int32_t out[ROWS][COLS] __attribute__((aligned(64)));
static int32_t expected[ROWS][COLS];

static inline uint64_t core_cycles(void) {
  uint64_t c;
  __asm__ volatile("fence; rdcycle %0" : "=r"(c)::"memory");
  return c;
}

static void put_runs(const char *what, const uint64_t *v) {
  put(what);
  for (int run = 0; run < RUNS; run++) {
    put(" ");
    put_dec(v[run]);
  }
  put("\n");
}

int main(void) {
  uint64_t kernel[RUNS], call[RUNS], software[RUNS];
  int bad = 0;
  for (int c = 0; c < COLS; c++)
    for (int k = 0; k < DEPTH; k++)
      Bt[c][k] = ((c * DEPTH + k) * 37) % 201 - 100;
  for (int run = 0; run < RUNS; run++) {
    for (int r = 0; r < ROWS; r++)
      for (int c = 0; c < COLS; c++)
        out[r][c] = 0x5a5a5a5a; // so that a result nobody wrote cannot pass
    for (int r = 0; r < ROWS; r++)
      for (int k = 0; k < DEPTH; k++)
        A[r][k] = ((r * DEPTH + k) * 29 + 7 * run) % 199 - 99;

    uint64_t t = core_cycles();
    if (run == 0) {
      for (int r = 0; r < ROWS; r++)
        bk_set_arg(r, A[r]);
      for (int c = 0; c < COLS; c++)
        bk_set_arg(ROWS + c, Bt[c]);
      for (int r = 0; r < ROWS; r++)
        bk_set_arg(ROWS + COLS + r, out[r]);
    }
    bk_start();
    bk_wait();
    call[run] = core_cycles() - t;
    kernel[run] = bk_cycles();
#ifdef CORRUPT // a deliberately wrong result, to see that the comparison fails
    out[ROWS - 1][COLS - 1]++;
#endif

    t = core_cycles();
    for (int r = 0; r < ROWS; r++)
      for (int c = 0; c < COLS; c++) {
        int32_t acc = 0;
        for (int k = 0; k < DEPTH; k++)
          acc += A[r][k] * Bt[c][k];
        expected[r][c] = acc;
      }
    software[run] = core_cycles() - t;
    for (int r = 0; r < ROWS; r++)
      for (int c = 0; c < COLS; c++)
        bad += out[r][c] != expected[r][c];
  }
  put_runs("kernel cycles per run:", kernel);
  put_runs("core cycles per run, from the arguments to the end of the wait:", call);
  put_runs("core cycles per run, the same product on the core:", software);
  put_dec(bad);
  put(" of ");
  put_dec(RUNS * ROWS * COLS);
  put(" results wrong\n");
  put(bad ? "FAILED\n" : "PASSED\n");
  return bad != 0;
}
