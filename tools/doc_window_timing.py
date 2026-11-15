import pathlib
p=pathlib.Path("docs/CHROME_WINDOW_SPEC.md"); t=p.read_text(encoding="utf-8")
add="""
## 8. 建窗时机（必须精确）

```
ui::App app(config, hooks);                       // 不建窗
auto& form = app.Root(ui::Column{...})            // 只建场景容器
             | ui::ChromeWindow;                  // ★ 表达式求值时：写 frame → EnsureWindow() → 包 band
form.Add<ui::TextBlock>({...});
return app.Run();                                 // 仅消息循环，不再建窗
```

- `operator|` 内顺序固定：`verify(!WindowCreated)` → `ApplyChromeFrame(mode)` → `EnsureWindow()` → `WrapWithChrome(content)`；
- **`Run()` 不负责建窗**；没有装饰器时才由 `Root()/WindowHandle()/Run()` 首次需要时建窗（老行为）；
- `WindowHandle()` 在装饰器之前调用 → 窗口已按默认原生 caption 建好，之后 `|` 必须 `aver::verify` 失败并说明双行原因。
"""
if "## 8. 建窗时机" not in t:
    p.write_text(t.rstrip("\n")+"\n"+add,encoding="utf-8",newline="\n")
    print("ok")
