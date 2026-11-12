p = r'D:\contribute\fusion_window\AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
t = t.replace('\r\n', '\n')

r16 = """
## R16 — 字体必须**多字体 + facade 管理**（禁止把 `Segoe UI` 写死在渲染路径）

- **现状缺口**：`TextStyle` 只有 `fontFamily` 字段，实际格式由各处 `CreateTextFormat` 现建；
  host 里固定 5 个格式；没有字体注册表、没有 family 回退链、没有自定义字体加载、没有 run 级字体。
- **要求**：
  1. **`ui::FontSpec`**（值类型）：`families`（**回退链**，如 `{"Segoe UI","Microsoft YaHei","Segoe UI Emoji"}`）、
     `weight`、`style`（normal/italic/oblique）、`stretch`、`size`（DIP）、可选 `features`；
     `FontSpec` 是唯一字体描述，任何控件/富文本 run 都用它，不许再传裸 `L"Segoe UI"`。
  2. **`ui::FontRegistry`（App 拥有）**：`Resolve(FontSpec) -> FontHandle`，**按 spec 缓存 `IDWriteTextFormat`**；
     `LoadFontFile(path)` / `LoadFontCollection(files)` 支持自定义 ttf/otf；`DefaultFont` 可设；
     缓存 key = 完整 spec 哈希；**禁止每帧/每次排版新建 TextFormat**（给命中的 `cacheHits` 计数）。
  3. **回退**：缺字形时按 `families` 顺序 + `IDWriteFontFallback` 回退（CJK/emoji/符号）；给"拉丁+中文+emoji 混排"用例。
  4. **run 级字体**：富文本 run 可各自带 `FontSpec`（family/weight/size/color），同一段落内混排；
     `TextBlock`/`TextInput` 的 facade 暴露 `font`（`FontSpec` 属性）与 run 级设置入口。
  5. **facade 语法糖**：`textBlock.font = ui::FontSpec{ .families={"Microsoft YaHei"}, .size=16 }`；
     全局默认走 `app.fonts.DefaultFont`，改默认后**新**控件生效，已存在控件保持原 spec（文档写清）。
  6. **性能与线程**：`Resolve` 线程安全（任意线程可调用）、命中缓存时不分配；`LoadFontFile` 只允许初始化期调用。
- **验收**（真实窗口 + 像素/trace）：
  a) 同一行 `Hello 世界 🎯` 三种字形都正确渲染（截图 + 缺字形计数 0）；
  b) 同一段落两段不同 family（Segoe UI / 微软雅黑）与不同 weight/size，各自像素区域与 `FontSpec` 对应；
  c) 自定义 ttf 加载后显示并可通过 family 名引用；
  d) 200 个控件用 20 个不同 `FontSpec`：`cacheHits` 占主导、`over=0`、排版耗时数字；
  e) 删除某个 family 的文件后回退链仍然渲染（给回退命中日志）。
"""

if '## R16 —' not in t:
    t = t.rstrip('\n') + '\n' + r16
    out = (b'\xef\xbb\xbf' if bom else b'') + (t.replace('\n', '\r\n') if crlf else t).encode('utf-8')
    open(p, 'wb').write(out)
    print('R16 added, bytes =', len(out))