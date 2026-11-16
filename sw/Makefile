# Programs for the Vanadis core: freestanding RISC-V (no libc), run on Vanadis's emulated Linux syscalls.
CC      = riscv64-elf-gcc
RUNS    ?= 1
CFLAGS  = -march=rv64imafd -mabi=lp64d -O2 -mno-relax -nostdlib -static -ffreestanding -DRUNS=$(RUNS)
LDFLAGS = -T link.ld -Wl,--no-warn-rwx-segments
# the kernel's memory, if it is not at 0x40000000 and 0x61000 bytes (relocation): make KHEAP=0x50000000
# [KHEAP_SIZE=...] [OUT=gemm_k50]
comma := ,
LDFLAGS += $(if $(KHEAP),-Wl$(comma)--defsym=KHEAP=$(KHEAP)) $(if $(KHEAP_SIZE),-Wl$(comma)--defsym=KHEAP_SIZE=$(KHEAP_SIZE))
# a second kernel's memory (gemm2): KHEAP1 [KHEAP1_SIZE]
LDFLAGS += $(if $(KHEAP1),-Wl$(comma)--defsym=KHEAP1=$(KHEAP1)) $(if $(KHEAP1_SIZE),-Wl$(comma)--defsym=KHEAP1_SIZE=$(KHEAP1_SIZE))
gemm2: KHEAP1_SIZE ?= 0x61000

all: gemm gemm2

%: %.c crt0.S rt.h link.ld
	$(CC) $(CFLAGS) $(LDFLAGS) -o $(or $(OUT),$@) crt0.S $<

clean:
	rm -f gemm gemm2 gemm_k*
