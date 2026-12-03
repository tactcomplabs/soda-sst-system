# examples/rev_user: a kernel from your own program

Programs that call a kernel through the header `scripts/package_kernel.sh` generates, as a program of your own
would. Despite the directory's name, the programs build for both cores from the same
source: Rev with Rev's newlib compiler, Vanadis with `riscv64-elf-gcc`. `scripts/example_user.sh` builds the
kernels it needs, then builds and runs every program here but `eels.c`, which `scripts/example_eels.sh` runs (it
takes about an hour and a half). Each program compares its result with the same
computation on the core (`eels.c` with TensorFlow's), and fails if they differ.

| Program | Shows | Rev | Vanadis |
|---|---|---|---|
| `gemm_chain.c` | calls gemm twice on its own data, feeding the first result into the second call, and works on the core while the first call runs | yes | yes |
| `bicg_pair.c` | bicg returns two results and takes its parameters in a different order than the PyTorch module; the header hides both | yes | yes |
| `vadd_relu.c` | a kernel that is not from PolyBench (soda-benchmarks' `benches/Custom/vadd_relu`) | yes | yes |
| `eels.c`, with `eels_data.h` | the TensorFlow model EELS (soda-benchmarks' `models/tensorflow/EELS`): its weights are constants in the kernel's memory, so the program compares with TensorFlow's result for the same spectrum, not with the core's | yes | yes |
| `trmm_symm.c` | trmm or symm (`-DUSE_TRMM`, `-DUSE_SYMM`), kernels with constant tables that the generated `<kernel>_start` writes | — | yes |
| `two_kernels.c`, with `kernel_unit_gemm.c` and `kernel_unit_bicg.c` | two different kernels at once, gemm on RoCC unit 0 and bicg on unit 1; each kernel's calls are in a file compiled with its unit (`-DBK_UNIT=n`) | — | yes |

`system.py` is an SST system of your own with the kernel on a Rev core, deliberately different from
`configs/rev_system.py` (slower core, larger L1, slower memory, a 500 MHz kernel), to show that only
`bambu_rev.add_kernel` is specific to the kernel. Copy it for a Rev system. The Vanadis runs use
`configs/system.py`; for a Vanadis system of your own see [OwnSystem](../../docs/OwnSystem.md#on-a-vanadis-core).

The steps, from a built kernel to a program of your own: [HOWTO-Rev](../../docs/HOWTO-Rev.md#3-call-the-kernel-from-your-own-program)
and [HOWTO-Vanadis](../../docs/HOWTO-Vanadis.md#3-call-the-kernel-from-your-own-program). The C API and its rules:
[Integrating](../../docs/Integrating.md).
