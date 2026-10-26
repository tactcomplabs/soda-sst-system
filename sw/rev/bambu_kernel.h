/* bambu_kernel.h -- using a bambu-generated kernel from a program on a Rev core.
 *
 * The kernel is a coprocessor of the Rev core (src/rev/BambuKernelRevCoProc.h). A program gives it
 * pointers to its arguments, starts it, and waits; the kernel reads and writes the arguments in
 * memory itself, through a memory port of its own on the same cache as the core.
 *
 *     bk_set_arg(0, A);  bk_set_arg(1, B);  ...   // the kernel's parameters, in the order it takes
 *     bk_start();                                 // returns at once; the kernel runs
 *     ... independent work ...
 *     bk_wait();                                  // returns when the kernel is done
 *
 * Each kernel has a generated header (<kernel>_kernel.h, scripts/package_kernel.sh) with a typed
 * function that does exactly this with the parameters in the order of the PyTorch module's
 * forward(), which hides the order the kernel itself takes them in. Prefer that to bk_set_arg.
 *
 * What the program must keep to:
 *
 *  - Every argument is a pointer to contiguous memory the program owns (static arrays; newlib's
 *    malloc does not work on Rev, which treats brk(0) as out of memory). Scalars are passed as
 *    pointers to one element too.
 *  - Between bk_start() and the point bk_wait() returns, the program must not touch the kernel's
 *    result buffers, and must not write its inputs: there is no interlock, the kernel and the core
 *    share the memory.
 *  - Do not put data in the kernel's own memory, which bambu places at 0x40000000 and up (about
 *    390 KiB for its malloc pool and a few tables); Rev's stack ends just below it.
 *  - One kernel runs at a time, and bk_start() while it is running is an error that stops the
 *    simulation. Restarting after bk_wait() is fine (the arguments stay set).
 *
 * The instructions are custom-0 (see BambuKernelRevCoProc.h): SETARG, START, STATUS and CYCLES. The
 * core stalls from the cycle after SETARG, STATUS or CYCLES until the coprocessor has taken the
 * operands or written the answer; START does not stall (rd is x0) but first waits, inside the
 * coprocessor, for every store the core has queued, so the kernel sees the data just written.
 */
#ifndef BAMBU_KERNEL_H
#define BAMBU_KERNEL_H

#include <stdint.h>

/* Set the kernel's argument i (counting in the order the kernel takes its parameters) to ptr. */
static inline void bk_set_arg(unsigned i, const void *ptr) {
  __asm__ volatile(".insn r 0x0b, 0, 0, x0, %0, %1" ::"r"((uint64_t)i), "r"((uint64_t)ptr) : "memory");
}

/* Start the kernel on the arguments that are set. Returns at once. */
static inline void bk_start(void) { __asm__ volatile(".insn r 0x0b, 0, 1, x0, x0, x0" ::: "memory"); }

/* 0: never started, 1: running, 2: finished and every memory request answered. */
static inline unsigned bk_status(void) {
  uint64_t r;
  /* the result register is kept apart from the inputs (early clobber); the coprocessor does not
   * need that, since it stalls the core until the answer is written, but it costs nothing */
  __asm__ volatile(".insn r 0x0b, 0, 2, %0, x0, x0" : "=&r"(r)::"memory");
  return (unsigned)r;
}

/* Wait until the kernel is finished. */
static inline void bk_wait(void) {
  while (bk_status() != 2) {
  }
}

/* The kernel cycles the last finished run took. */
static inline uint64_t bk_cycles(void) {
  uint64_t r;
  __asm__ volatile(".insn r 0x0b, 0, 3, %0, x0, x0" : "=&r"(r)::"memory");
  return r;
}

#endif /* BAMBU_KERNEL_H */
