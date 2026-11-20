"""bambu's testbench image format (tb_init.mem, tb_expected.mem), the one Python reader of it.

As bambu's tb_shim_pkg.sv defines it, one record per line:

    w <run> <id> <element> <value>        argument P<id> (decimal run and id, hex the rest)
    m <run> <id> <addr> <bytes> <hex>     a memory region at <addr> (hex) of <bytes> (decimal) bytes; the hex
                                          string holds the bytes most significant first

src/BambuImage.cpp is the C++ reader of the same format, for the kernel components; keep the two in step.
Used by gen_driver.py, gen_kernel_api.py and kernel_memory.py.
"""


def load(path):
    """({argument id: value}, [(address, bytes in memory order)]) of an image file."""
    params, regions = {}, []
    for line in open(path):
        t = line.split()
        if not t:
            continue
        if t[0] == "w":
            params[int(t[2])] = int(t[4], 16)
        elif t[0] == "m":
            addr, size, hexs = int(t[3], 16), int(t[4]), t[5]
            assert len(hexs) == 2 * size, line[:60]
            regions.append((addr, bytes.fromhex(hexs)[::-1]))  # the hex string is most significant first
    return params, regions


def end(path):
    """The end of the highest memory region of an image file (0 if it has none)."""
    return max((addr + len(data) for addr, data in load(path)[1]), default=0)
