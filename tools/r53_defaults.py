import pathlib
p=pathlib.Path("AGENTS.md"); t=p.read_text(encoding="utf-8").replace("\r\n","\n")
old="- 验收 `chrome_facade.txt`：`chrome=1 frameless=1 pipeOp=1 appFirst=1 configFreedom=1 menusViaApp=1 titleViaConfig=1"
new=("- **config 最小化**：`resizable/manageTextService/noRedirectionBitmap` 默认 true、尺寸 960×600、`className` 自动、\n"
     "  `clearColor` 默认主题背景、caption 高度/按钮宽度自动派生；frame/extend/caption 由 `|` 装饰器**要求并覆盖**，\n"
     "  用户只为真正定制写 config（demo 的 config ≤5 行）。\n"
     + old)
assert t.count(old)==1
p.write_text(t.replace(old,new),encoding="utf-8",newline="\n"); print("bytes=",p.stat().st_size)
