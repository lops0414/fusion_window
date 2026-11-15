import os, subprocess, glob, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
INC = os.path.join(ROOT, "include", "fusion")
DEPS = os.path.join(ROOT, "deps")
headers = sorted(glob.glob(os.path.join(INC, "**", "*.hpp"), recursive=True))
tmp = os.path.join(ROOT, "build", "sc")
os.makedirs(tmp, exist_ok=True)
ok = 0; fails = []
for h in headers:
    rel = os.path.relpath(h, INC).replace("\\", "/")
    tu = os.path.join(tmp, "tu.cpp")
    open(tu, "w", encoding="utf-8").write(f'#include "{rel}"\nint main(){{return 0;}}\n')
    r = subprocess.run(["cl", "/c", "/TP", "/std:c++20", "/EHsc", "/MD", "/nologo", "/utf-8", "/DUNICODE", "/D_UNICODE", "/I", INC, "/I", DEPS, tu, "/Fo:" + os.path.join(tmp, "tu.obj")],
                       capture_output=True, text=True, encoding="utf-8", errors="replace")
    if r.returncode == 0: ok += 1
    else: fails.append((rel, r.stdout + r.stderr))
print(f"OK {ok}/{len(headers)}")
for rel, out in fails:
    first = [l for l in out.split("\n") if " error " in l][:2]
    print("FAIL", rel, "|", first[0].strip() if first else "?")
