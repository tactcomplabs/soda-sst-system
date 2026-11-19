#!/usr/bin/env python3
# dot_fold.py: make the graph of `sst --output-dot` readable.
#
#   sst --run-mode init --dot-verbosity=4 --output-dot=raw.dot config.py -- args
#   scripts/dot_fold.py raw.dot folded.dot [title [LR|TB]]   (then: dot -Tsvg folded.dot -o folded.svg)
#
# SST draws every subcomponent as a node of its own, dotted to its parent; most are plumbing (the
# MemLink / MemNIC at the end of every link), and the graph is three times larger than it needs to
# be. This folds each subcomponent into the record of its component (as rows named by their path, such as
# rocc/model), ends each link at the row that owns it, drops the link plumbing, joins the links to the
# components that own them, and lays the graph out left to right (LR, the default) or top to bottom
# (TB, for a graph too wide to read at a page's width: GitHub scales an image down to fit). Needs --dot-verbosity of 4 or more
# (below that SST does not draw the subcomponents, and their links point at nothing).

import re
import sys

HIDE = re.compile(r"memHierarchy\.(MemLink|MemNIC)$")  # plumbing at the end of a link

if len(sys.argv) not in (3, 4, 5) or (len(sys.argv) == 5 and sys.argv[4] not in ("LR", "TB")):
    sys.exit(__doc__)
text = open(sys.argv[1]).read()

nodes = {}    # id -> [name, type, is_sub]
parent = {}   # subcomponent id -> parent id
links = []    # (a, b)

for line in text.splitlines():
    m = re.match(r'^(\d+)\s*\[(?:color=gray,)?label="\{<main> (.*?)\\n(.*?)(?: \|.*)?\}"\];', line)
    if m:
        nodes[int(m.group(1))] = [m.group(2), m.group(3), "color=gray" in line]
        continue
    m = re.match(r'^(\d+):"main" -- (\d+):"main" \[style=dotted\];', line)
    if m:
        parent[int(m.group(1))] = int(m.group(2))
        continue
    m = re.match(r'^(\d+)(?::"[^"]*")? -- (\d+)(?::"[^"]*")?;?$', line)
    if m:
        links.append((int(m.group(1)), int(m.group(2))))

if any(i not in nodes for ab in links for i in ab):
    sys.exit("dot_fold.py: the graph has links to nodes it does not draw (the subcomponents); run sst with --dot-verbosity=4 or more")


def root(i):
    while i in parent:
        i = parent[i]
    return i


def depth(i):
    d = 0
    while i in parent:
        i = parent[i]
        d += 1
    return d


def esc(s):
    return re.sub(r'([{}|<>"])', r"\\\1", s)


def path(j):                             # decoder/os_handler: the names from the component down
    names = []
    while j in parent:
        names.append(nodes[j][0])
        j = parent[j]
    return "/".join(reversed(names))


def port(j):                             # the row an edge to j should end at (None: the box)
    while j in parent and HIDE.search(nodes[j][1]):
        j = parent[j]
    return None if j not in parent else "s%d" % j


title = sys.argv[3] if len(sys.argv) >= 4 else ""
rankdir = sys.argv[4] if len(sys.argv) == 5 else "LR"
out = ["graph \"sst_simulation\" {",
       "rankdir=%s; nodesep=0.15; ranksep=0.5; splines=polyline; overlap=false;" % rankdir,
       "node [shape=record, fontsize=10, fontname=Helvetica];", "edge [color=gray30];"] + (["labelloc=t; fontname=Helvetica; fontsize=12; label=\"%s\";" % esc(title)] if title else [])
for i, (name, typ, sub) in sorted(nodes.items()):
    if sub:
        continue
    rows = [esc(name) + "\\n" + esc(typ)]

    def walk(p):                         # subcomponents of p, children right after their parent
        for j in sorted(k for k in nodes if parent.get(k) == p):
            if not HIDE.search(nodes[j][1]):
                rows.append("<s%d> %s: %s" % (j, esc(path(j)), esc(nodes[j][1])))
            walk(j)
    walk(i)
    label = " | ".join(rows)
    if rankdir == "TB":                  # keep the rows stacked: a record's fields run across the rank direction
        label = "{" + label + "}"
    out.append('%d [label="%s"];' % (i, label))
seen = set()
for a, b in links:
    ea = "%d%s" % (root(a), (":" + port(a)) if port(a) else "")
    eb = "%d%s" % (root(b), (":" + port(b)) if port(b) else "")
    if root(a) != root(b) and (ea, eb) not in seen and (eb, ea) not in seen:
        seen.add((ea, eb))
        out.append("%s -- %s;" % (ea, eb))
out.append("}")
open(sys.argv[2], "w").write("\n".join(out) + "\n")
