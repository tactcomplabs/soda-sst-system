# Programs for the Rev core (newlib toolchain; RVCC defaults to the one Rev's own build uses).
RVCC ?= $(HOME)/git/riscv-tools/riscv-gnu-toolchain/install/bin/riscv64-unknown-elf-gcc
REV_SRC ?= $(HOME)/git/rev
CFLAGS = -march=rv64gc -static -O1 -I$(REV_SRC)/common/syscalls

all: spike gemm

%: %.c
	$(RVCC) $(CFLAGS) -o $@.exe $<

clean:
	rm -f *.exe
