#!/usr/bin/env python3
"""R62：给所有 facade 的 Options 结构追加一等尺寸字段 width / height。

规则：
  · 只在 `class X final : public WidgetFacade` 之后、同一个类的 body 内、
    第一个 `struct Options {` 上动手（其余 struct 不碰）；
  · 在 Options 的收尾 `};`（缩进与 struct 行一致）之前插入两行；
  · 已存在 `Size width` 的跳过（幂等）。

用法：python tools/add_size_options.py [--dry]
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path("include/fusion/ui")
CLASS_RE = re.compile(r"^(\s*)class (\w+) final : public WidgetFacade")
STRUCT_RE = re.compile(r"^(\s*)struct Options\s*\{")

FIELDS = (
    "{indent}Size width{{}};    // R62 一等尺寸（docs/FACADE_SIZE.md）\n"
    "{indent}Size height{{}};\n"
)


def patch(path: Path, dry: bool) -> int:
    text = path.read_text(encoding="utf-8", errors="surrogateescape")
    lines = text.splitlines(keepends=True)
    out: list[str] = []
    pending_class = False
    inside_options = False
    struct_indent = ""
    struct_start = 0
    inserted = 0
    changed = False

    for line in lines:
        if not inside_options:
            if CLASS_RE.match(line):
                pending_class = True
            elif pending_class and STRUCT_RE.match(line):
                struct_indent = STRUCT_RE.match(line).group(1)
                inside_options = True
                struct_start = len(out)
                pending_class = False
            out.append(line)
            continue

        # 正在 Options 内部：找与 struct 行同缩进的收尾 `};`
        stripped = line.strip()
        if stripped.startswith("};") and line.startswith(struct_indent) and not line.startswith(struct_indent + "\t"):
            member = struct_indent + "\t"
            body = "".join(out[struct_start:])
            if "Size width" not in body:
                out.append(FIELDS.format(indent=member))
                inserted += 1
                changed = True
            inside_options = False
        out.append(line)

    if changed and not dry:
        path.write_text("".join(out), encoding="utf-8", errors="surrogateescape")
    return inserted


def main() -> int:
    dry = "--dry" in sys.argv
    total = 0
    for path in sorted(ROOT.rglob("*.hpp")):
        if "public WidgetFacade" not in path.read_text(encoding="utf-8", errors="replace"):
            continue
        count = patch(path, dry)
        if count:
            print(f"{path}: +{count}")
            total += count
    print(f"total inserted={total} dry={dry}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
