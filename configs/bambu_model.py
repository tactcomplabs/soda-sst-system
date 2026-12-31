#
# bambu_model.py
#
# The kernel's Verilator model, for every owner (BambuKernelHost, BambuKernelRoCC, BambuKernelRevCoProc, and Calyx's and CIRCT's):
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


# the generators whose kernels take arrays: the start of their components' names (<that>KernelHost, RoCC, RevCoProc) and
# the name of their models' clock
ARRAY_TOOLS = {"calyx": ("Calyx", "clk"), "circt": ("Circt", "clock")}


def array_kernel(element_dir):
    """What <element_dir>/kernel_arguments.json (scripts/build_calyx_kernel.sh and build_circt_kernel.sh write it) says
    of a kernel whose arguments are arrays: {"component", "clock_port", "arguments": [{"name", "width", "size"}]}. None if
    there is no such file: a bambu kernel."""
    try:
        with open(os.path.join(element_dir, "kernel_arguments.json")) as f:
            k = json.load(f)
    except FileNotFoundError:
        return None
    component, clock_port = ARRAY_TOOLS[k["tool"]]
    return {"component": component, "clock_port": clock_port, "arguments": k["arguments"]}


def argument_names(kernel):
    """The arguments parameter of the owners on a core, from array_kernel's result."""
    return ",".join(a["name"] for a in kernel["arguments"])


def add_model(owner, device, element_dir, clock, clock_port="clock"):
    """Make the kernel's model in the owner's "model" slot, owner and model both at clock; returns the model."""
    add_library(element_dir)
    owner.addParams({"clockFreq": clock})
    model = owner.setSubComponent("model", f"verilatorsst{device}Direct.VerilatorSST{device}Direct")
    model.addParams({"clockPort": clock_port, "clockFreq": clock, "useVPI": 1})
    return model
