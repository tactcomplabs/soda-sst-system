#!/usr/bin/env python3
"""Check that every relative link in the repository's Markdown resolves: the file exists and, for a link
to a section (file.md#anchor), the section does, by GitHub's anchor rule.

    scripts/check_doc_links.py          (from anywhere in the repository)

Exit status 1 and one line per broken link if any does not resolve. Links to http(s) are not checked.
"""
import pathlib
import re
import subprocess
import sys

root = pathlib.Path(__file__).resolve().parent.parent
files = [root / p for p in subprocess.check_output(["git", "-C", str(root), "ls-files", "--cached", "--others", "--exclude-standard", "*.md"], text=True).split()]


def anchors(path):
    """GitHub's anchors of a file's headings: lower case, punctuation dropped, spaces to hyphens."""
    out = set()
    for line in path.read_text().splitlines():
        m = re.match(r"#+\s+(.*)", line)
        if m:
            out.add(re.sub(r"[^\w\- ]", "", m.group(1).lower()).replace(" ", "-"))
    return out


bad = []
for f in files:
    for target in re.findall(r"\]\(([^)\s]+)\)", f.read_text()):
        if re.match(r"[a-z]+:", target):
            continue
        path, _, anchor = target.partition("#")
        dest = (f.parent / path) if path else f
        if not dest.exists():
            bad.append("%s: %s (no such file)" % (f.relative_to(root), target))
        elif anchor and dest.suffix == ".md" and anchor not in anchors(dest):
            bad.append("%s: %s (no such section)" % (f.relative_to(root), target))
print("\n".join(bad) if bad else "all %d Markdown files: every relative link resolves" % len(files))
sys.exit(1 if bad else 0)
