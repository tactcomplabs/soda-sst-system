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
     reserve it so the pages exist in the program's address space. */
  . = 0x40000000;
  .kheap (NOLOAD) : { . += 0x61000; }
}
