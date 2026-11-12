p = r'D:\contribute\fusion_window\AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
t = t.replace('\r\n', '\n')

r19 = """
## R19 — 主题必须**facade 管理、可切换、可定制**，且 1:1 对齐 shadcn token

- **现状**：`WidgetContext.theme` 只有 4 个色（surface/accent/outline/text），没有 theme 值类型、
  没有注册表、没有运行期切换、没有定制入口；组件里仍有写死色。
- **要求**：
  1. **`ui::ThemeTokens`**：R18 全表（background/foreground/card/popover/primary/secondary/muted/accent/
     destructive/border/input/ring + radius + spacing + typography + shadow），light/dark 两套；
     这是**唯一**颜色来源，组件禁止硬编码 `#RRGGBB`。
  2. **`ui::Theme`**（不可变值类型）：持有一组 tokens + `name`；`Theme::Light()` / `Theme::Dark()` /
     `Theme::HighContrast()` 内置；`With(Overrides)` 返回新主题（定制不改全局）；
  3. **`ui::ThemeRegistry`（App 拥有）**：`Register(name, Theme)`、`Find(name)`、`Current`；
     `app.theme` 是 `Property<Theme>`（赋值即切换）；`app.themeMode` 支持 `Light/Dark/System`，
     `System` 跟随 OS（`WM_SETTINGCHANGE`/注册表 AppsUseLightTheme）并在运行时自动切换；
  4. **运行期切换**：不重启、不重建控件；切换在**帧边界**生效（同一帧内所有控件用同一主题，禁止半帧混色）；
     只有几何类 token（radius/control height/ spacing）变化才允许重排，纯颜色切换**不得触发 layout**；
     切换耗时 <100ms、无闪烁（不许出现一帧旧底新字）；
  5. **子树作用域**：`container.theme = theme` 让子树使用独立主题（如暗色侧栏嵌在亮色窗口），
     切换只影响该子树；作用域随控件销毁自动恢复；
  6. **定制入口**：`app.theme = ui::Theme::Dark().With({ .primary = ui::rgb(0x7C3AED), .radius = 10.0f })`；
     `app.themes.Register("brand", custom); app.theme = app.themes.Find("brand")`；
  7. **可观测**：`app.theme.name`、`OnThemeChanged`（帧尾派发，R4/R16 语义一致）；
- **验收（真实窗口，逐条给证据）**：
  a) demo/gallery 运行中切 Light→Dark→自定义 brand：截图三张，所有控件（按钮/输入/卡片/菜单/弹层/滚动条）都变；
  b) 切换耗时（点击→新主题全部生效）<100ms；切换帧 `over=0`；无 layout 重排（`rebuilds` 不因纯颜色切换增加）；
  c) 对比度：正文/按钮文字对背景 ≥4.5:1，大字号 ≥3:1，脚本计算并打印；
  d) 半帧混色检测：切换当天帧抓图，不得出现"旧背景 + 新文字"或反之；
  e) 子树作用域：暗色侧栏嵌亮色窗口，切换只影响子树；
  f) `grep` 组件源码无硬编码 `#RRGGBB`（主题文件与测试除外）；
  g) 双配置 exit=0、关窗 <2s、无泄漏。
"""

if '## R19 —' not in t:
    t = t.rstrip('\n') + '\n' + r19
    out = (b'\xef\xbb\xbf' if bom else b'') + (t.replace('\n', '\r\n') if crlf else t).encode('utf-8')
    open(p, 'wb').write(out)
    print('R19 added, bytes =', len(out))