/* Freestanding RISC-V programs for the Vanadis core. */
ENTRY(_start)
SECTIONS
{
  . = 0x10000;
  .text   : { *(.text*) }
  .rodata : { *(.rodata*) }
  .data   : { *(.data*) *(.sdata*) }
  .bss    : { *(.bss*) *(.sbss*) *(COMMON) }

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
}
