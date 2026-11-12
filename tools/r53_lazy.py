import pathlib
p=pathlib.Path("AGENTS.md"); t=p.read_text(encoding="utf-8").replace("\r\n","\n")
old="- **config 最小化**：`resizable/manageTextService/noRedirectionBitmap` 默认 true、尺寸 960×600、`className` 自动、"
new=("- **惰性建窗**：`ui::App` 构造不得立即 `CreateWindow`；`|` 装饰器先写 frame（System/Frameless、extend、caption）\n"
     "  再 `EnsureWindow()` 创建，窗口首次显示前扩展帧必须已生效；**禁止**运行时补 `ApplyChrome` 留下原生 caption\n"
     "  （曾出现 DWM 原生标题 + 自绘 band = 双行，R52 判不合格）。用装饰器时在 `|` 前调 `WindowHandle()` 必须断言失败。\n"
     + old)
assert t.count(old)==1
p.write_text(t.replace(old,new),encoding="utf-8",newline="\n"); print(p.stat().st_size)
