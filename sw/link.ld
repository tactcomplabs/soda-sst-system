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
}
