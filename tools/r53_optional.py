import pathlib
p=pathlib.Path("AGENTS.md"); t=p.read_text(encoding="utf-8").replace("\r\n","\n")
old="- **惰性建窗**：`ui::App` 构造不得立即 `CreateWindow`；`|` 装饰器先写 frame（System/Frameless、extend、caption）"
new=("- **装饰器可选、缺省不变**：不写 `|` 时 `ui::App app(config, hooks);` 行为与现状完全一致——\n"
     "  普通 System 窗口（原生 caption、客户区从 caption 下方开始）、无 band、不要求 `app.menus`；\n"
     "  惰性建窗对默认路径必须透明（`Root()/WindowHandle()/Run()` 任一首次需要时建窗），不得改变 gallery/demo/测试行为。\n"
     + old)
assert t.count(old)==1
p.write_text(t.replace(old,new),encoding="utf-8",newline="\n"); print(p.stat().st_size)
