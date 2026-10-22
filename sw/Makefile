# Programs for the Vanadis core: freestanding RISC-V (no libc), run on Vanadis's emulated Linux syscalls.
CC      = riscv64-elf-gcc
CFLAGS  = -march=rv64imafd -mabi=lp64d -O2 -mno-relax -nostdlib -static -ffreestanding
LDFLAGS = -T link.ld -Wl,--no-warn-rwx-segments

all: gemm

%: %.c crt0.S rt.h link.ld
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ crt0.S $<

clean:
	rm -f gemm
