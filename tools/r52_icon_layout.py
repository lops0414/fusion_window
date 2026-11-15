import pathlib
p = pathlib.Path("AGENTS.md")
t = p.read_text(encoding="utf-8").replace("\r\n", "\n")
old = "  **禁止**系统 caption 行 + 自绘 band 行叠成两行（曾因未处理 NCCALCSIZE/未清窗口文本被判不合格）。"
new = ("  **禁止**系统 caption 行 + 自绘 band 行叠成两行（曾因未处理 NCCALCSIZE/未清窗口文本被判不合格）。\n"
       "- band 左端顺序固定：**应用图标(16DIP) → 标题 → 菜单**（间距 8/16DIP），整体贴左，不许把菜单甩到中间；\n"
       "  图标命中 `HTSYSMENU`（单击系统菜单、双击关闭），窗口默认尺寸为内容的 **0.75 倍**（DPI 感知、居中、不最大化）。")
assert t.count(old) == 1
p.write_text(t.replace(old, new), encoding="utf-8", newline="\n")
print("bytes =", p.stat().st_size)
