#!/usr/bin/env python3
"""Read a model directory's model.json (docs/ModelFormat.md): the one place this repository reads it.

    scripts/model.py <model_dir>      check the model and print a line about it; exit status 1 if refused

From Python: `from model import load; m = load(model_dir)`. load() refuses (SystemExit, with the
reason) a model this repository cannot run: no model.json, a format version it does not read, no
reference or one that did not pass, an interface kind other than bambu-native, or a file the
description lists that is missing.
"""
import json
import os
import sys

FORMATS = (1,)              # the versions of the format this repository reads
INTERFACE_KINDS = ("bambu-native",)
C_TYPES = {"float32": "float", "float64": "double", "int32": "int"}


def refuse(model_dir, why):
    raise SystemExit(f"model {model_dir}: {why} (docs/ModelFormat.md)")


def load(model_dir):
    path = os.path.join(model_dir, "model.json")
    if not os.path.isfile(path):
        refuse(model_dir, "no model.json")
    m = json.load(open(path))
    if m.get("format") not in FORMATS:
        refuse(model_dir, f"format {m.get('format')!r}; this repository reads {list(FORMATS)}")
    ref = m.get("reference")
    if not ref:
        refuse(model_dir, "no reference: the model source has not checked it against the framework")
    if ref.get("passed") is not True:
        refuse(model_dir, f"its {ref.get('kind')} reference did not pass (largest error {ref.get('largest_error')}, "
                          f"tolerance {ref.get('tolerance')})")
    itf = m.get("interface", {})
    if itf.get("kind") not in INTERFACE_KINDS:
        refuse(model_dir, f"interface kind {itf.get('kind')!r}; this repository runs {list(INTERFACE_KINDS)}")
    tb = itf.get("bambu", {}).get("testbench", {})
    for f in itf.get("verilog", []) + [tb.get("init"), tb.get("expected"), tb.get("cycles")]:
        if not f or not os.path.isfile(os.path.join(model_dir, f)):
            refuse(model_dir, f"{f} is missing")
    bambu = itf["bambu"]
    if bambu.get("channels") != 2 or bambu.get("memory_policy") != "NO_BRAM":
        refuse(model_dir, f"bambu ran with {bambu.get('channels')} channels and {bambu.get('memory_policy')}; "
                          "the engine needs 2 and NO_BRAM")
    for p in m["parameters"]:
        if p["type"] not in C_TYPES:
            refuse(model_dir, f"parameter {p['name']} has type {p['type']}; supported: {list(C_TYPES)}")
    return m


def elements(param):
    n = 1
    for d in param["shape"]:
        n *= d
    return n


def shape_text(param):
    return "x".join(str(d) for d in param["shape"]) or "scalar"


def main():
    model_dir = sys.argv[1]
    m = load(model_dir)
    ref = m["reference"]
    absolute = (f", or {ref['tolerance_abs']:g} absolute; largest absolute {ref['largest_abs_error']:.3g}"
                if ref.get("tolerance_abs") else "")
    print(f"model {m['name']}: {len(m['parameters'])} parameters; {ref['kind']} reference passed, "
          f"largest error {ref['largest_error']:.3g} (tolerance {ref['tolerance']:g}{absolute})")


if __name__ == "__main__":
    main()
