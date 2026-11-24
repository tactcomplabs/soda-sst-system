#!/usr/bin/env python3
"""The size, rounded up to a page, of the memory a kernel needs reserved in a Vanadis program
(sw/link.ld KHEAP_SIZE): the end of its memory in <element_dir>/kernel_memory.json less its base.

    scripts/kheap_size.py <element_dir>        prints 0x61000 (gemm), 0x62000 (trmm), ...
"""
import json
import sys

d = json.load(open(sys.argv[1] + "/kernel_memory.json"))
print("0x%X" % (((d["end"] - d["base"]) + 0xFFF) & ~0xFFF))
