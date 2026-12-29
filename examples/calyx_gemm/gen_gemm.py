#!/usr/bin/env python3
"""Write an integer GEMM for the Calyx compiler, with its data and the expected result.

    examples/calyx_gemm/gen_gemm.py <out_dir> [--ni 20 --nj 25 --nk 30]

out = alpha * A x B + beta * C on 32-bit integers (wrapping), with the sizes of PolyBench MINI's gemm by
default. Writes gemm.futil, gemm.futil.data and gemm.expect, what scripts/build_calyx_kernel.sh and
configs/calyx_kernel.py take. The expected result is computed here, in Python, not by Calyx.

The memories are flat (row-major), since CalyxKernelHost takes one-dimensional memories only. alpha and
beta are constants of the kernel. A and B are read at the same time; otherwise one step follows another.
"""
import argparse
import json
import pathlib
import random

ALPHA, BETA = 3, 2

KERNEL = """\
import "primitives/core.futil";
import "primitives/binary_operators.futil";
import "primitives/memories/seq.futil";

// out[i][j] = {alpha} * sum_k A[i][k] * B[k][j] + {beta} * C[i][j];  {ni} x {nj} x {nk}
component main() -> () {{
  cells {{
    @external A = seq_mem_d1(32, {na}, {wa});
    @external B = seq_mem_d1(32, {nb}, {wb});
    @external C = seq_mem_d1(32, {nc}, {wc});
    @external out = seq_mem_d1(32, {nc}, {wc});

    i = std_reg({wi}); j = std_reg({wj}); k = std_reg({wk});
    i_add = std_add({wi}); j_add = std_add({wj}); k_add = std_add({wk});
    i_lt = std_lt({wi}); j_lt = std_lt({wj}); k_lt = std_lt({wk});

    a_row = std_reg({wa}); a_idx = std_reg({wa});   // i * nk, and + k
    a_row_add = std_add({wa}); a_add = std_add({wa});
    b_idx = std_reg({wb}); b_add = std_add({wb});   // k * nj + j
    j_pad = std_pad({wj}, {wb});
    c_idx = std_reg({wc}); c_add = std_add({wc});   // i * nj + j

    mult = std_mult_pipe(32);
    acc = std_reg(32); acc_add = std_add(32);
    scaled = std_reg(32); out_add = std_add(32);
  }}
  wires {{
    comb group i_cond {{ i_lt.left = i.out; i_lt.right = {wi}'d{ni}; }}
    comb group j_cond {{ j_lt.left = j.out; j_lt.right = {wj}'d{nj}; }}
    comb group k_cond {{ k_lt.left = k.out; k_lt.right = {wk}'d{nk}; }}

    group i_init {{ i.in = {wi}'d0; i.write_en = 1'd1; i_init[done] = i.done; }}
    group j_init {{ j.in = {wj}'d0; j.write_en = 1'd1; j_init[done] = j.done; }}
    group k_init {{ k.in = {wk}'d0; k.write_en = 1'd1; k_init[done] = k.done; }}
    group i_next {{ i_add.left = i.out; i_add.right = {wi}'d1; i.in = i_add.out; i.write_en = 1'd1; i_next[done] = i.done; }}
    group j_next {{ j_add.left = j.out; j_add.right = {wj}'d1; j.in = j_add.out; j.write_en = 1'd1; j_next[done] = j.done; }}
    group k_next {{ k_add.left = k.out; k_add.right = {wk}'d1; k.in = k_add.out; k.write_en = 1'd1; k_next[done] = k.done; }}

    group a_row_init {{ a_row.in = {wa}'d0; a_row.write_en = 1'd1; a_row_init[done] = a_row.done; }}
    group a_row_next {{ a_row_add.left = a_row.out; a_row_add.right = {wa}'d{nk}; a_row.in = a_row_add.out; a_row.write_en = 1'd1; a_row_next[done] = a_row.done; }}
    group a_init {{ a_idx.in = a_row.out; a_idx.write_en = 1'd1; a_init[done] = a_idx.done; }}
    group a_next {{ a_add.left = a_idx.out; a_add.right = {wa}'d1; a_idx.in = a_add.out; a_idx.write_en = 1'd1; a_next[done] = a_idx.done; }}
    group b_init {{ j_pad.in = j.out; b_idx.in = j_pad.out; b_idx.write_en = 1'd1; b_init[done] = b_idx.done; }}
    group b_next {{ b_add.left = b_idx.out; b_add.right = {wb}'d{nj}; b_idx.in = b_add.out; b_idx.write_en = 1'd1; b_next[done] = b_idx.done; }}
    group c_init {{ c_idx.in = {wc}'d0; c_idx.write_en = 1'd1; c_init[done] = c_idx.done; }}
    group c_next {{ c_add.left = c_idx.out; c_add.right = {wc}'d1; c_idx.in = c_add.out; c_idx.write_en = 1'd1; c_next[done] = c_idx.done; }}

    group read_a {{ A.addr0 = a_idx.out; A.content_en = 1'd1; read_a[done] = A.done; }}
    group read_b {{ B.addr0 = b_idx.out; B.content_en = 1'd1; read_b[done] = B.done; }}
    group read_c {{ C.addr0 = c_idx.out; C.content_en = 1'd1; read_c[done] = C.done; }}

    group acc_init {{ acc.in = 32'd0; acc.write_en = 1'd1; acc_init[done] = acc.done; }}
    group accumulate {{ acc_add.left = acc.out; acc_add.right = mult.out; acc.in = acc_add.out; acc.write_en = 1'd1; accumulate[done] = acc.done; }}
    group save_scaled {{ scaled.in = mult.out; scaled.write_en = 1'd1; save_scaled[done] = scaled.done; }}
    group write_out {{
      out_add.left = scaled.out; out_add.right = mult.out;
      out.addr0 = c_idx.out; out.write_data = out_add.out;
      out.content_en = 1'd1; out.write_en = 1'd1;
      write_out[done] = out.done;
    }}
  }}
  control {{
    seq {{
      par {{ i_init; a_row_init; c_init; }}
      while i_lt.out with i_cond {{
        seq {{
          j_init;
          while j_lt.out with j_cond {{
            seq {{
              par {{ k_init; a_init; b_init; acc_init; }}
              while k_lt.out with k_cond {{
                seq {{
                  par {{ read_a; read_b; }}
                  invoke mult(left = A.read_data, right = B.read_data)();
                  par {{ accumulate; a_next; b_next; k_next; }}
                }}
              }}
              par {{ read_c; invoke mult(left = acc.out, right = 32'd{alpha})(); }}
              save_scaled;
              invoke mult(left = C.read_data, right = 32'd{beta})();
              write_out;
              par {{ c_next; j_next; }}
            }}
          }}
          par {{ i_next; a_row_next; }}
        }}
      }}
    }}
  }}
}}
"""


def signed32(v):
    v &= 0xFFFFFFFF
    return v - (1 << 32) if v >> 31 else v


p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
p.add_argument("out_dir", type=pathlib.Path)
p.add_argument("--ni", type=int, default=20)
p.add_argument("--nj", type=int, default=25)
p.add_argument("--nk", type=int, default=30)
a = p.parse_args()
ni, nj, nk = a.ni, a.nj, a.nk

rng = random.Random(1)
A = [rng.randint(-1000, 1000) for _ in range(ni * nk)]
B = [rng.randint(-1000, 1000) for _ in range(nk * nj)]
C = [rng.randint(-1000, 1000) for _ in range(ni * nj)]
out = [signed32(ALPHA * sum(A[i * nk + k] * B[k * nj + j] for k in range(nk)) + BETA * C[i * nj + j])
       for i in range(ni) for j in range(nj)]

# wide enough for every index and for the step past the last one, so that none wraps
kernel = KERNEL.format(
    alpha=ALPHA, beta=BETA, ni=ni, nj=nj, nk=nk, na=ni * nk, nb=nk * nj, nc=ni * nj,
    wi=ni.bit_length(), wj=nj.bit_length(), wk=nk.bit_length(),
    wa=(ni * nk + nk).bit_length(), wb=(nk * nj + nj).bit_length(), wc=(ni * nj).bit_length())
fmt = {"numeric_type": "bitnum", "is_signed": True, "width": 32}
data = {n: {"data": v, "format": fmt} for n, v in (("A", A), ("B", B), ("C", C), ("out", [0] * (ni * nj)))}

a.out_dir.mkdir(parents=True, exist_ok=True)
(a.out_dir / "gemm.futil").write_text(kernel)
(a.out_dir / "gemm.futil.data").write_text(json.dumps(data) + "\n")
(a.out_dir / "gemm.expect").write_text(json.dumps({"A": A, "B": B, "C": C, "out": out}) + "\n")
print("%s: gemm %dx%dx%d" % (a.out_dir, ni, nj, nk))
