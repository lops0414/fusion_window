import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
INC = os.path.join(ROOT, "include")
DEPS = os.path.join(ROOT, "deps")
TESTS = os.path.join(ROOT, "tests")
ROOTS = [INC, DEPS, TESTS]
RX = re.compile(r'^\s*#\s*include\s+"([^"]+)"')

bad = []
for base in ["include", "deps", "src", "examples", "tests"]:
    for dirpath, _, files in os.walk(os.path.join(ROOT, base)):
        for name in files:
            if not name.endswith((".hpp", ".cppm", ".cpp")):
                continue
            path = os.path.join(dirpath, name)
            for line in open(path, encoding="utf-8", errors="replace"):
                m = RX.match(line)
                if not m:
                    continue
                spec = m.group(1)
                cands = [os.path.normpath(os.path.join(os.path.dirname(path), spec))]
                cands += [os.path.normpath(os.path.join(r, spec)) for r in ROOTS]
                if not any(os.path.isfile(c) for c in cands):
                    bad.append((os.path.relpath(path, ROOT).replace("\\", "/"), spec))

print("unresolved:", len(bad))
for rel, spec in bad[:60]:
    print(" ", rel, "->", spec)
