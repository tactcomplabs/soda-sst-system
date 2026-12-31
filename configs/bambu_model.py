#
# bambu_model.py
#
# The kernel's Verilator model, for every owner (BambuKernelHost, BambuKernelRoCC, BambuKernelRevCoProc and Calyx's):
#
#   bambu_model.add_library(element_dir)                         # before the components are made
#   model = bambu_model.add_model(owner, device, element_dir, clock)
#
# The owner and its model must run at the same clock: the owner acts between two edges of the model (at
# twice its clock), so a model at another clock gives wrong timing and nothing in the C++ can see it.
# add_model sets both from one value. A configuration that makes the model by hand must do the same.
#

import json
import os

# The kernel parameters' defaults on the Python side, for every configuration and bambu_rev. The C++ components
# have the same values in src/BambuKernelEngine.h (BAMBU_KERNEL_DEFAULT_*); keep the two equal.
KERNEL_CLOCK = "1GHz"
MAX_CYCLES = 200000000
QUEUE_SIZE = 4


def add_library(element_dir):
    """Put the model's SST library (scripts/build_kernel.sh's <element_dir>/build) on SST_LIB_PATH."""
    md = os.path.abspath(element_dir)
    libs = [p for p in os.environ.get("SST_LIB_PATH", "").split(":") if p]
    for d in (os.path.join(md, "build"), os.path.join(md, "build", "verilator-sst-element")):
        if d not in libs:
            libs.append(d)
    os.environ["SST_LIB_PATH"] = ":".join(libs)


def calyx_memories(element_dir):
    """A Calyx kernel's memories, comma separated in the order of its arguments (the memories parameter of its
    owners), or None if the element is not a Calyx kernel's (scripts/build_calyx_kernel.sh writes the file)."""
    try:
        with open(os.path.join(element_dir, "kernel_memories.json")) as f:
            return ",".join(m["name"] for m in json.load(f))
    except FileNotFoundError:
        return None


def add_model(owner, device, element_dir, clock):
    """Make the kernel's model in the owner's "model" slot, owner and model both at clock; returns the model."""
    add_library(element_dir)
    owner.addParams({"clockFreq": clock})
    model = owner.setSubComponent("model", f"verilatorsst{device}Direct.VerilatorSST{device}Direct")
    model.addParams({"clockPort": "clock", "clockFreq": clock, "useVPI": 1})
    return model
