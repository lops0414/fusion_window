#!/usr/bin/env python
"""全量构建计时 + 预算门禁（docs/TODO.md 第 16 条：Debug 全量 < 10 分钟）。

用法：
    python tools/build_time.py                              # Debug 全量（clean-first），预算 600 s
    python tools/build_time.py --config Release --budget 300
    python tools/build_time.py --no-clean                   # 只测当前增量（不删产物）

判据：
    * 墙钟 elapsed_s <= budget_s 且构建进程 exit=0 才算 pass；
    * 同时核对产物数量（默认 41 个 exe），少一个也判失败，防止"没编完就报达标"。

证据：artifacts/selftest/build_perf.txt（每个配置一行，重复运行覆盖同一行）
    build_perf config=Debug clean=1 elapsed_s=93 exes=41 budget_s=600 pass=1
"""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
ARTIFACT = ROOT / "artifacts" / "selftest" / "build_perf.txt"


def run_build(config: str, clean: bool) -> tuple[int, float]:
    cmd = ["cmake", "--build", str(BUILD), "--config", config, "--parallel"]
    if clean:
        cmd.append("--clean-first")
    env = dict(os.environ)
    # 代理环境变量会让 MSBuild 报 MSB6001，构建一律剥掉。
    for key in ("HTTPS_PROXY", "HTTP_PROXY", "https_proxy", "http_proxy"):
        env.pop(key, None)
    print("+ " + " ".join(cmd), flush=True)
    start = time.monotonic()
    proc = subprocess.run(cmd, cwd=str(ROOT), env=env, text=True,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    elapsed = time.monotonic() - start
    log = ROOT / "build" / f"build_time_{config}.log"
    log.write_text(proc.stdout, encoding="utf-8", errors="replace")
    if proc.returncode != 0:
        print(proc.stdout[-4000:])
        print(f"构建失败，完整日志 {log}")
    return proc.returncode, elapsed


def write_artifact(config: str, clean: bool, elapsed: float, exes: int, budget: int, ok: bool) -> None:
    ARTIFACT.parent.mkdir(parents=True, exist_ok=True)
    cores = os.cpu_count() or 0
    line = (f"build_perf config={config} clean={int(clean)} elapsed_s={elapsed:.0f} "
            f"exes={exes} cores={cores} budget_s={budget} pass={int(ok)}")
    kept: list[str] = []
    if ARTIFACT.exists():
        kept = [ln for ln in ARTIFACT.read_text(encoding="utf-8").splitlines()
                if ln.startswith("build_perf ") and f"config={config} " not in ln]
    kept.append(line)
    ARTIFACT.write_text("\n".join(kept) + "\n", encoding="utf-8")
    print(line)


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description="全量构建计时 + 预算门禁")
    ap.add_argument("--config", default="Debug", choices=["Debug", "Release"])
    ap.add_argument("--budget", type=int, default=None, help="预算秒数，默认 Debug=600 / Release=300")
    ap.add_argument("--no-clean", action="store_true", help="不 clean，只测增量")
    ap.add_argument("--expect-exes", type=int, default=41)
    args = ap.parse_args(argv)

    budget = args.budget if args.budget is not None else (600 if args.config == "Debug" else 300)
    rc, elapsed = run_build(args.config, clean=not args.no_clean)
    exes = len(list((BUILD / args.config).glob("*.exe")))
    ok = rc == 0 and elapsed <= budget and exes >= args.expect_exes
    print(f"config={args.config} rc={rc} elapsed={elapsed:.1f}s exes={exes} budget={budget}s")
    write_artifact(args.config, not args.no_clean, elapsed, exes, budget, ok)
    if rc != 0:
        print("失败原因：构建未通过")
    elif exes < args.expect_exes:
        print(f"失败原因：产物只有 {exes} 个，期望 {args.expect_exes}")
    elif elapsed > budget:
        print(f"失败原因：{elapsed:.1f}s 超出预算 {budget}s")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
