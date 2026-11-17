// Minimal runtime for a freestanding program on Vanadis: Linux syscalls and the kernel's RoCC
// instructions (custom-0), see ../src/BambuKernelRoCC.h.
#ifndef RT_H
#define RT_H

typedef unsigned long u64;

static inline long sys3(long n, long a, long b, long c) {
  register long a7 __asm__("a7") = n;
  register long a0 __asm__("a0") = a;
  register long a1 __asm__("a1") = b;
  register long a2 __asm__("a2") = c;
  __asm__ volatile("ecall" : "+r"(a0) : "r"(a7), "r"(a1), "r"(a2) : "memory");
  return a0;
}

static inline void put(const char *s) {
  long n = 0;
  while (s[n])
    n++;
  sys3(64, 1, (long)s, n);
}

static inline void put_u(u64 v) {
  char b[24];
  int i = 23;
  b[i] = 0;
  do {
    b[--i] = '0' + v % 10;
    v /= 10;
  } while (v);
  put(b + i);
}

// the name the Rev programs use (sw/rev/rt.h), so a program written for a kernel runs on both
static inline void put_dec(u64 v) { put_u(v); }

static inline void exit_(int code) {
  sys3(93, code, 0, 0);
  for (;;) {}
}

// Every kernel instruction uses rd = x0: Vanadis cannot return a RoCC result in a register that
// has been renamed (see ../src/BambuKernelRoCC.h).
// The unit is the opcode: custom-0 (0x0b) is the first kernel (--device), custom-1 (0x2b) the second
// (--kernel), then custom-2 (0x5b) and custom-3 (0x7b).
#define ROCC_UNIT(opcode, f7, rs1, rs2)                                                            \
  __asm__ volatile(".insn r %3, 0, %2, x0, %0, %1"                                                 \
                   :                                                                               \
                   : "r"((u64)(rs1)), "r"((u64)(rs2)), "i"(f7), "i"(opcode)                        \
                   : "memory")
#define ROCC(f7, rs1, rs2) ROCC_UNIT(0x0b, f7, rs1, rs2)
#define ROCC1(f7, rs1, rs2) ROCC_UNIT(0x2b, f7, rs1, rs2)
#define ROCC2(f7, rs1, rs2) ROCC_UNIT(0x5b, f7, rs1, rs2)
#define ROCC3(f7, rs1, rs2) ROCC_UNIT(0x7b, f7, rs1, rs2)

enum { K_SETARG = 0, K_START = 1, K_SETSTATUS = 2 };

// What the accelerator writes to the status record: the state, then the kernel's cycle count.
struct kstatus {
  volatile unsigned state; // 0 not started, 1 running, 2 finished
  unsigned reserved;
  volatile u64 cycles;
};

#endif
