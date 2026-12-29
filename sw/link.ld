/* Freestanding RISC-V programs for the Vanadis core. */
ENTRY(_start)
SECTIONS
{
  . = 0x10000;
  .text   : { *(.text*) }
  .rodata : { *(.rodata*) }

  /* the data on a page of its own, so it is a segment of its own: Vanadis's OS shares the pages of the segment
     with the entry point ("text") between all processes running this program, and writes to them are not
     copied. One program on every core (configs/system.py --per-core) needs each process's data to be its own. */
  . = ALIGN(4096);
  .data   : { *(.data*) *(.sdata*) }
  .bss    : { *(.bss*) *(.sbss*) *(COMMON) }

  /* -DARENA_AT_END (sw/driver.c): the program's data ends exactly at a page boundary, with an unmapped
     page after it, to see what a kernel read of the last bytes does (docs/Addressing.md, readSize). */
  .arena_end (NOLOAD) : ALIGN(4096) { *(.arena_end) . = ALIGN(4096); }

  /* bambu's kernels keep their malloc heap at 0x40000000 (POOL_SIZE 384 KiB plus its bookkeeping);
     reserve it so the pages exist in the program's address space. A kernel moved by relocation
     (relocateTo, configs/system.py --heap-target) needs this at its new address: link with
     -Wl,--defsym=KHEAP=<address> (make KHEAP=...), and -Wl,--defsym=KHEAP_SIZE=<bytes> for a kernel
     whose memory is larger than the default (trmm and symm have constants above it). */
  . = DEFINED(KHEAP) ? KHEAP : 0x40000000;
  __kheap_start = .;
  .kheap (NOLOAD) : { . += DEFINED(KHEAP_SIZE) ? KHEAP_SIZE : 0x61000; }
  __kheap_end = .;

  /* the memory of a second kernel (the next RoCC unit, configs/system.py --kernel): none unless
     KHEAP1_SIZE is given; KHEAP1 is where (default 0x50000000). */
  . = DEFINED(KHEAP1) ? KHEAP1 : 0x50000000;
  __kheap1_start = .;
  .kheap1 (NOLOAD) : { . += DEFINED(KHEAP1_SIZE) ? KHEAP1_SIZE : 0; }
  __kheap1_end = .;

  /* the third and fourth kernels (units 2 and 3): none unless KHEAP2_SIZE / KHEAP3_SIZE are given */
  . = DEFINED(KHEAP2) ? KHEAP2 : 0x51000000;
  __kheap2_start = .;
  .kheap2 (NOLOAD) : { . += DEFINED(KHEAP2_SIZE) ? KHEAP2_SIZE : 0; }
  __kheap2_end = .;
  . = DEFINED(KHEAP3) ? KHEAP3 : 0x52000000;
  __kheap3_start = .;
  .kheap3 (NOLOAD) : { . += DEFINED(KHEAP3_SIZE) ? KHEAP3_SIZE : 0; }
  __kheap3_end = .;
}
