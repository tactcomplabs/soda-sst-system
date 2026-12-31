// The integer GEMM of examples/calyx_gemm, out = 3 * A x B + 2 * C on 32-bit integers, for CIRCT's hlstool:
// scripts/build_circt_kernel.sh. The arguments are in the same order, so gen_gemm.py's data and gemm_rev.c fit it.
func.func @gemm(%A: memref<20x30xi32>, %B: memref<30x25xi32>, %C: memref<20x25xi32>, %out: memref<20x25xi32>) {
  %zero = arith.constant 0 : i32
  %alpha = arith.constant 3 : i32
  %beta = arith.constant 2 : i32
  affine.for %i = 0 to 20 {
    affine.for %j = 0 to 25 {
      %sum = affine.for %k = 0 to 30 iter_args(%acc = %zero) -> (i32) {
        %a = affine.load %A[%i, %k] : memref<20x30xi32>
        %b = affine.load %B[%k, %j] : memref<30x25xi32>
        %p = arith.muli %a, %b : i32
        %s = arith.addi %acc, %p : i32
        affine.yield %s : i32
      }
      %c = affine.load %C[%i, %j] : memref<20x25xi32>
      %x = arith.muli %alpha, %sum : i32
      %y = arith.muli %beta, %c : i32
      %r = arith.addi %x, %y : i32
      affine.store %r, %out[%i, %j] : memref<20x25xi32>
    }
  }
  return
}
