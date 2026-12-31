// The integer GEMM of examples/calyx_gemm, out = 3 * A x B + 2 * C (20 x 25 x 30), on a Rev core with the systolic
// array of gen_systolic.py as its coprocessor: the array computes the product a tile of ROWS x COLS at a time.
//
// The matrices are the plain row-major ones any GEMM kernel gets, so the program has work of its own around the array,
// and times it:
//
//   pack     A copied with its rows filled up to DEPTH with zeros (and scaled by 3 on the way), B copied by columns;
//            both filled up to whole tiles
//   tiles    for each tile, the pointers of its rows, columns and results, and a run
//   finish   the product without its padding, plus 2 * C
//
// -DKERNEL_ADDS_C is for a kernel generated with --beta 2, which takes the rows of C too. It writes the result itself,
// straight into out, so there is no finish. Nothing may be written past a row of out, so the last tiles start early
// enough to end with the matrix: they overlap the ones before and compute some results again, to the same values.
//
// -DA_IN_PLACE, with -DKERNEL_ADDS_C, gives the array the rows of A where they are, and scales B by 3 instead, so only B
// is packed. The array reads DEPTH elements of a row of NK: the ones past its end are multiplied by B's zeros. They are
// the start of the next row, and for the last row what follows A, so memory the kernel may read has to follow it.
//
// -DB_BY_ROWS, with both, is for a kernel generated with --b-rows and --alpha 3 too. It takes the rows of B where they
// are and does the scaling, so nothing is packed. B has NK rows and the array takes DEPTH: the others are a row of zeros.
//
// The kernel takes its arguments when it starts, so the pointers of the next tile are set while this one runs;
// -DSET_BETWEEN sets them between the runs instead, to see what that saves.
//
// Each of the RUNS runs has other values in A and is compared with the same GEMM on the core. DEPTH has to be at least
// NK: a longer product would need the array to keep its sums from one run to the next, which it does not. The core
// cycles need a machine with Zicntr (rev_system.py --machine RV64GC_Zicntr_Xcoproc).

#include "bambu_kernel.h"
#include "rt.h"

#ifndef ROWS // the array the kernel was generated with
#define ROWS 8
#define COLS 8
#define DEPTH 32
#endif
#ifndef RUNS
#define RUNS 3
#endif

enum { NI = 20, NJ = 25, NK = 30 };
enum { TI = (NI + ROWS - 1) / ROWS, TJ = (NJ + COLS - 1) / COLS }; // tiles
_Static_assert(DEPTH >= NK, "the array is not deep enough");

#if defined(B_BY_ROWS) && !defined(A_IN_PLACE)
#error "B_BY_ROWS needs A_IN_PLACE: the kernel scales, so there is no reason to copy A"
#endif
#ifdef A_IN_PLACE
#ifndef KERNEL_ADDS_C
#error "A_IN_PLACE needs KERNEL_ADDS_C: the padded tiles have rows that A does not"
#endif
static struct {
  int32_t rows[NI][NK];
  int32_t after[DEPTH - NK]; // read with the last row
} a;
#define A a.rows
#else
static int32_t A[NI][NK];
#endif
static int32_t B[NK][NJ], C[NI][NJ], out[NI][NJ], expected[NI][NJ];
// for the array: whole tiles, aligned so that no wide request is split over two cache lines
#ifndef A_IN_PLACE
static int32_t Ap[TI * ROWS][DEPTH] __attribute__((aligned(64)));
#endif
#ifdef B_BY_ROWS
static int32_t zeros[COLS] __attribute__((aligned(64)));
enum { B_ARGS = DEPTH };
#else
static int32_t Bp[TJ * COLS][DEPTH] __attribute__((aligned(64)));
enum { B_ARGS = COLS };
#endif
#ifndef KERNEL_ADDS_C
static int32_t product[TI * ROWS][TJ * COLS] __attribute__((aligned(64)));
#endif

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

// The padding is zero from the start and nothing writes it.
static void pack(void) {
#ifndef B_BY_ROWS
#ifdef A_IN_PLACE
  const int scale = 3;
#else
  const int scale = 1;
  for (int i = 0; i < NI; i++)
    for (int k = 0; k < NK; k++)
      Ap[i][k] = 3 * A[i][k];
#endif
  for (int k = 0; k < NK; k++)
    for (int j = 0; j < NJ; j++)
      Bp[j][k] = scale * B[k][j];
#endif
}

static void set_tile(int t) {
  const int ti = t % TI, tj = t / TI;
  int i = ti * ROWS, j = tj * COLS; // the tile's first row and column
#ifdef KERNEL_ADDS_C
  if (i > NI - ROWS)
    i = NI - ROWS;
  if (j > NJ - COLS)
    j = NJ - COLS;
#endif
  for (int r = 0; r < ROWS; r++) {
#ifdef A_IN_PLACE
    bk_set_arg(r, A[i + r]);
#else
    bk_set_arg(r, Ap[i + r]);
#endif
#ifdef KERNEL_ADDS_C
    bk_set_arg(ROWS + B_ARGS + r, &C[i + r][j]);
    bk_set_arg(ROWS + B_ARGS + ROWS + r, &out[i + r][j]);
#else
    bk_set_arg(ROWS + B_ARGS + r, &product[i + r][j]);
#endif
  }
  if (ti == 0) // the part of B stays for all the tiles below each other
#ifdef B_BY_ROWS
    for (int k = 0; k < DEPTH; k++)
      bk_set_arg(ROWS + k, k < NK ? &B[k][j] : zeros);
#else
    for (int c = 0; c < COLS; c++)
      bk_set_arg(ROWS + c, Bp[j + c]);
#endif
}

// Returns the kernel cycles of all the tiles.
static uint64_t tiles(void) {
  uint64_t kernel = 0;
#ifndef SET_BETWEEN
  set_tile(0);
#endif
  for (int t = 0; t < TI * TJ; t++) {
#ifdef SET_BETWEEN
    set_tile(t);
#endif
    bk_start();
#ifndef SET_BETWEEN
    if (t + 1 < TI * TJ)
      set_tile(t + 1);
#endif
    bk_wait();
    kernel += bk_cycles();
  }
  return kernel;
}

static void finish(void) {
#ifndef KERNEL_ADDS_C
  for (int i = 0; i < NI; i++)
    for (int j = 0; j < NJ; j++)
      out[i][j] = product[i][j] + 2 * C[i][j];
#endif
}

int main(void) {
  uint64_t kernel[RUNS], packing[RUNS], tiling[RUNS], finishing[RUNS], total[RUNS], software[RUNS];
  int bad = 0;
#ifdef A_IN_PLACE
  for (int k = 0; k < DEPTH - NK; k++)
    a.after[k] = 0x5a5a5a5a; // not zero, so that it would show in the result
#endif
  for (int k = 0; k < NK; k++)
    for (int j = 0; j < NJ; j++)
      B[k][j] = ((k * NJ + j) * 37) % 201 - 100;
  for (int i = 0; i < NI; i++)
    for (int j = 0; j < NJ; j++)
      C[i][j] = ((i * NJ + j) * 53) % 301 - 150;
  for (int run = 0; run < RUNS; run++) {
    for (int i = 0; i < NI; i++)
      for (int k = 0; k < NK; k++)
        A[i][k] = ((i * NK + k) * 29 + 7 * run) % 199 - 99;

    for (int i = 0; i < NI; i++)
      for (int j = 0; j < NJ; j++)
        out[i][j] = 0x5a5a5a5a; // so that a result nobody wrote cannot pass

    const uint64_t t0 = core_cycles();
    pack();
    const uint64_t t1 = core_cycles();
    kernel[run] = tiles();
    const uint64_t t2 = core_cycles();
    finish();
    const uint64_t t3 = core_cycles();
    packing[run] = t1 - t0;
    tiling[run] = t2 - t1;
    finishing[run] = t3 - t2;
    total[run] = t3 - t0;
#ifdef CORRUPT // a deliberately wrong result, to see that the comparison fails
    out[NI - 1][NJ - 1]++;
#endif

    const uint64_t t = core_cycles();
    for (int i = 0; i < NI; i++)
      for (int j = 0; j < NJ; j++) {
        int32_t acc = 0;
        for (int k = 0; k < NK; k++)
          acc += A[i][k] * B[k][j];
        expected[i][j] = 3 * acc + 2 * C[i][j];
      }
    software[run] = core_cycles() - t;
    for (int i = 0; i < NI; i++)
      for (int j = 0; j < NJ; j++)
        bad += out[i][j] != expected[i][j];
  }
  put_runs("kernel cycles per run:", kernel);
  put_runs("core cycles per run, pack:", packing);
  put_runs("core cycles per run, tiles:", tiling);
  put_runs("core cycles per run, finish:", finishing);
  put_runs("core cycles per run, all of the GEMM:", total);
  put_runs("core cycles per run, the same GEMM on the core:", software);
  put_dec(bad);
  put(" of ");
  put_dec(RUNS * NI * NJ);
  put(" results wrong\n");
  put(bad ? "FAILED\n" : "PASSED\n");
  return bad != 0;
}
