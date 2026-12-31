// a[i] = k * a[i - 1] + a[i], in place: every load of a[i - 1] needs the store of the iteration before. With an integer
// argument and 16-bit elements. tests/circt_test.sh and running_sum.c run it.
func.func @running_sum(%a: memref<64xi16>, %k: i16) {
  affine.for %i = 1 to 64 {
    %p = affine.load %a[%i - 1] : memref<64xi16>
    %x = affine.load %a[%i] : memref<64xi16>
    %m = arith.muli %p, %k : i16
    %s = arith.addi %m, %x : i16
    affine.store %s, %a[%i] : memref<64xi16>
  }
  return
}
