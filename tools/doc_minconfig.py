import pathlib
p=pathlib.Path("docs/CHROME_WINDOW_SPEC.md"); t=p.read_text(encoding="utf-8")
add="""
## 7. 最小 config（默认值原则）

用户**只写真正定制的项**（通常只有 `title`）：

```cpp
ui::App app({ .title = L"ChromeWindow Demo", .size = { 960, 600 } }, hooks);
```

以下由默认值提供，不需要写：

| 字段 | 默认 |
| --- | --- |
| `resizable` / `manageTextService` / `noRedirectionBitmap` | `true` |
| `logicalWidth/Height` | `960×600` |
| `className` | 自动生成唯一类名 |
| `clearColor` | 主题 background（需要透明才显式设） |
| `frame.captionHeightLogical` | `StandardCaptionHeight(hwnd)`（DPI 感知） |
| `config.captionHeight` / `captionButtonsWidth` | 由上面自动派生 |

`frame` 相关**由装饰器要求并覆盖**：
- `| ui::ChromeWindow` → `frameless=false / extendIntoClientArea=true / customCaption=false` + 重新下发 frame style；
- `| ui::FramelessWindow` → `frameless=true / customCaption=true / extendIntoClientArea=true`；
- 若某属性（如 `noRedirectionBitmap`）必须在 CreateWindow 前确定，靠**默认 true** 解决，不要求用户写。
"""
if "## 7. 最小 config" not in t:
    p.write_text(t.rstrip("\n")+"\n"+add,encoding="utf-8",newline="\n"); print("doc ok")
