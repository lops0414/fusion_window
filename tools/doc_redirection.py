import pathlib
p = pathlib.Path("docs/TEMPLATE_CAPTION_CANVAS.md")
t = p.read_text(encoding="utf-8") if p.exists() else ""
add = """
## 重定向位图（用户 2026-11-12 明确纠正）
- **只有 demo（`fusion_window`）**因为有原生 Win32 子控件，才需要 `config.noRedirectionBitmap = false`。
- **其它所有用例 / 模板 / 新程序一律 `config.noRedirectionBitmap = true`（即"不要重定向位图"）**，
  这样不需要黑色 hack，DWM 直接合成，三键与客户区关系更干净。
- 模板 `examples/caption_canvas_window.cpp` 必须用 `true`；文档里不要把 demo 的 `false` 当通用做法抄。
"""
if "## 重定向位图" not in t:
    t = t.rstrip("\n") + "\n" + add
    p.write_text(t, encoding="utf-8", newline="\n")
    print("doc updated")
