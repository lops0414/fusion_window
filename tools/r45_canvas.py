import pathlib
p = pathlib.Path("AGENTS.md")
t = p.read_text(encoding="utf-8").replace("\r\n", "\n")
i = t.find("## R45 —")
j = t.find("## R46 —")
assert i != -1 and j != -1
blk = t[i:j]
n = blk.count("53")
blk2 = blk.replace("53", "54")
t = t[:i] + blk2 + t[j:]
p.write_text(t, encoding="utf-8", newline="\n")
print("R45 53->54 replaced:", n, "bytes =", p.stat().st_size)
