/* bambu_kernel.h -- using a kernel (bambu's, Calyx's or CIRCT's) from a program on a Vanadis core.
 *
 * The same functions as sw/rev/bambu_kernel.h (bk_set_arg, bk_start, bk_status, bk_wait, bk_cycles), so a
 * program that calls a kernel through its generated <kernel>_kernel.h (scripts/package_kernel.sh)
 * is the same source on a Rev core and on a Vanadis core. The kernel is a RoCC accelerator of the core
 * (src/KernelRoCC.h), its requests are the program's virtual addresses, through the core's TLB.
 *
 * What the program must keep to, besides what sw/rev/bambu_kernel.h lists:
 *
 *  - Link it with sw/link.ld and sw/crt0.S (freestanding, no libc): the linker script reserves the kernel's
 *    own memory (bambu's malloc heap, 0x40000000 and up) in the program's address space, and the
 *    generated <kernel>_start() touches every page of it before the first run (the OS maps a page on its
 *    first touch) and writes the kernel's constants into it (trmm and symm have some).
 *  - The OS maps a page of the program's data on its first touch, and the first call is slower for it
 *    (gemm: 1.38 M kernel cycles against 0.44 M for the second). bk_touch(ptr, bytes) maps a buffer
 *    beforehand; a result buffer left untouched worked in every run so far (gemm_chain).
 *  - BK_UNIT (0..3, default 0): which RoCC unit, custom-0 to custom-3, the kernel is attached to
 *    (configs/system.py --device is unit 0, --kernel the next ones); its memory is __kheap<unit>_start.
 *  - The kernel's memory is where the program was linked with it (-Wl,--defsym=KHEAP=...) and the SST
 *    configuration relocates the kernel to (configs/system.py --heap-target): docs/Addressing.md.
 */
#ifndef BAMBU_KERNEL_H
#define BAMBU_KERNEL_H

#include <stdint.h>

#ifndef BK_UNIT
#define BK_UNIT 0
#endif
#define BK_OPCODE (BK_UNIT == 0 ? 0x0b : BK_UNIT == 1 ? 0x2b : BK_UNIT == 2 ? 0x5b : 0x7b)

/* Every kernel instruction uses rd = x0: Vanadis cannot return a RoCC result in a register that has been
   renamed (src/KernelRoCC.h), so the status is a record in memory the accelerator writes. */
#define BK_ROCC(f7, rs1, rs2)                                                                      \
  __asm__ volatile(".insn r %3, 0, %2, x0, %0, %1"                                                 \
                   :                                                                               \
                   : "r"((uint64_t)(rs1)), "r"((uint64_t)(rs2)), "i"(f7), "i"(BK_OPCODE)           \
                   : "memory")

struct bk_status_record {
  volatile unsigned state; /* 0 not started, 1 running, 2 finished */
  unsigned reserved;
  volatile uint64_t cycles;
};
static struct bk_status_record bk_record __attribute__((aligned(16)));

#if BK_UNIT == 0
extern char __kheap_start[], __kheap_end[];
#define BK_MEMORY_START __kheap_start
#define BK_MEMORY_END __kheap_end
#else
#define BK_CAT(a, b, c) a##b##c
#define BK_XCAT(a, b, c) BK_CAT(a, b, c)
extern char BK_XCAT(__kheap, BK_UNIT, _start)[], BK_XCAT(__kheap, BK_UNIT, _end)[];
#define BK_MEMORY_START BK_XCAT(__kheap, BK_UNIT, _start)
#define BK_MEMORY_END BK_XCAT(__kheap, BK_UNIT, _end)
#endif

/* Touch every page of [p, p + bytes): the OS maps a page on its first touch. */
static inline void bk_touch(void *p, unsigned long bytes) {
  volatile char *c = (volatile char *)p;
  for (unsigned long i = 0; i < bytes; i += 4096)
    c[i] = c[i];
  if (bytes)
    c[bytes - 1] = c[bytes - 1];
}

/* Map the kernel's own memory (what the generated <kernel>_start does first). */
static inline void bk_touch_memory(void) {
  for (volatile char *p = BK_MEMORY_START; p < BK_MEMORY_END; p += 4096)
    *p = 0;
}

/* Vanadis hands a RoCC instruction to the accelerator as soon as its operands are ready, even on a path that a
   mispredicted branch should not have taken, and the accelerator cannot take it back: a loop of bk_set_arg ran one
   argument too far. A fence alone does not hold it back. So the instructions that change something get an operand
   that depends on this load. The load waits for the fence, the fence for the store, and a store only leaves the core
   once every branch before it is decided. Always 0; everything stored before is in the cache when it returns. */
static volatile uint64_t bk_gate_word;
static inline uint64_t bk_gate(void) {
  bk_gate_word = 0;
  __asm__ volatile("fence" ::: "memory");
  return bk_gate_word;
}

/* Set the kernel's argument i (counting in the order the kernel takes its parameters) to ptr. */
static inline void bk_set_arg(unsigned i, const void *ptr) { BK_ROCC(0, i + bk_gate(), ptr); }

/* Start the kernel on the arguments that are set. Returns at once. */
static inline void bk_start(void) {
  BK_ROCC(2, &bk_record, 0);
  bk_record.state = 0;
  BK_ROCC(1, bk_gate(), 0); /* after the gate: the data is in the cache before the kernel looks */
}

/* 0: never started, 1: running, 2: finished. */
static inline unsigned bk_status(void) { return bk_record.state; }

/* Wait until the kernel is finished. */
static inline void bk_wait(void) {
  while (bk_status() != 2) {
  }
}

/* The kernel cycles the last finished run took. */
static inline uint64_t bk_cycles(void) { return bk_record.cycles; }

#endif /* BAMBU_KERNEL_H */
