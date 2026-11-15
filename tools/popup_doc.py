import pathlib
p = pathlib.Path("docs/POPUP_SHADOW.md")
t = p.read_text(encoding="utf-8")
add = """
## 统一（2026-11-12 追加）
- 唯一弹层表面入口：`detail::DrawPopupSurface`（内部调用本文件的阴影参数）。Select/Combobox 已是该路径。
- Popover / DropdownMenu / ContextMenu / Command / Tooltip / DatePicker / ColorPicker 必须改用同一入口，
  禁止各自再画多层实心/粗描边冒充阴影。
- 层级：弹层同属 Popup lane，按**打开序号**置顶（后开的在最上）；主题菜单与页面弹层不得互相压错。
"""
if "## 统一" not in t:
    p.write_text(t.rstrip("\n") + "\n" + add, encoding="utf-8", newline="\n")
    print("docs updated")
