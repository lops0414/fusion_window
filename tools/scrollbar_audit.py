#!/usr/bin/env python3
"""R24 滚动条统一审计：找出仍在自绘/自算滚动条的控件。

扫描 include/ui/components 下的控件头文件：
  * 是否绑定标准 ScrollBar（出现 ScrollBar::Bind / UnifiedScrollBar / scrollbar_.Bind）
  * 是否出现自绘 thumb/track 的痕迹（thumb / track 绘制、自算比例）
输出每个控件一行，并给出总结。退出码 0=全过，1=有未统一控件。
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
COMP = ROOT / "include" / "ui" / "components"

# 需要审计的可滚动控件（R24 范围）
CONTROLS = [
    "scroll_area.hpp",
    "virtual_list_view.hpp",
    "list_box.hpp",
    "table.hpp",
    "tree_view_impl.hpp",
    "combo_box.hpp",
]

BIND_RE = re.compile(r"(ScrollBar::Bind|UnifiedScrollBar|UnifiedScrollBar::|scrollbar_\.Bind|ui::ScrollBar)")
SELF_RE = re.compile(
    r"(thumbRect|thumb_rect|DrawThumb|DrawTrack|drawThumb|drawTrack|scrollThumb|scrollTrack)"
)
PROPORTION_RE = re.compile(r"(viewport\s*/\s*content|content\s*/\s*viewport|thumbLen|thumbLength)")


def audit(path: pathlib.Path) -> tuple[bool, bool, bool]:
    text = path.read_text(encoding="utf-8-sig", errors="replace")
    bound = bool(BIND_RE.search(text))
    self_drawn = bool(SELF_RE.search(text))
    proportion = bool(PROPORTION_RE.search(text))
    return bound, self_drawn, proportion


def main() -> int:
    rows = []
    missing = []
    for name in CONTROLS:
        path = COMP / name
        if not path.exists():
            rows.append((name, "MISSING", "-", "-", "skip"))
            continue
        bound, self_drawn, proportion = audit(path)
        if not bound or self_drawn or proportion:
            missing.append(name)
        rows.append(
            (
                name,
                "yes" if bound else "NO",
                "yes" if self_drawn else "no",
                "yes" if proportion else "no",
                "PASS" if (bound and not self_drawn and not proportion) else "FAIL",
            )
        )

    out = ROOT / "artifacts" / "selftest" / "scrollbar_audit.txt"
    out.parent.mkdir(parents=True, exist_ok=True)
    lines = ["control bound selfDrawn selfProportion result"]
    for r in rows:
        lines.append(" ".join(r))
    passed = len(missing) == 0
    lines.append(f"scrollbar_audit controls={len(rows)} unbound={len(missing)} pass={1 if passed else 0}")
    text = "\n".join(lines) + "\n"
    out.write_text(text, encoding="utf-8")
    sys.stdout.write(text)
    return 0 if passed else 1


if __name__ == "__main__":
    raise SystemExit(main())