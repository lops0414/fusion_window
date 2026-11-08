import os

p = r'D:\contribute\fusion_window\docs\API_DESIGN.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

anchor = '## 7. 终审判定（决定性结论）'
assert t.count(anchor) == 1
section = """### 6.1 「hello 那种写法」必须真的出现在 demo 与 gallery 里（可见验收）

用户明确要求：**最终必须看到** demo 与 gallery 的页面代码就是
`app.Root().Add<...>` 这种形式，而不是"入口换成 App、页面还是老写法"。
所以本项拆成两个可验收的里程碑，写死在计划里：

**M1（第 5 步结束时）—— demo 全量重写**
- `src/demo.cpp` 里**所有**控件创建都改成 `App` + facade：
  `auto& form = app.Root(ui::Column{...}); auto& btn = form.Add<ui::Button>({...});`
- `demo.cpp` 里**不许**再出现 `std::make_unique<ui_detail::Xxx>` / `detail::Xxx` 直接构造
  （TSF 绑定、标题栏、调试面板内部实现除外，且必须限定在 platform/detail 层）。
- 验收：`Select-String -Path src\demo.cpp -Pattern 'ui_detail::|detail::[A-Z]\w+>'` 为空
  （允许 `platform::detail`、`gallery::detail` 这类非控件构造）；
  截图 demo 主界面，行为与迁移前一致（控件数量/文案/交互）。

**M2（第 6 步结束时）—— gallery 页面走 catalog + facade**
- `catalog.hpp` 的 `make` 里不再直接 `std::make_unique<ui_detail::...>`，
  改成 `RowSpec` 描述 + `App` 侧工厂：`rows = { { ui::Button{}, {.text=L"…"} }, … }`，
  由 `App` 按 `RowSpec` 创建（facade 的 `Add` 复用同一套构造路径，不出现两套）。
- `gallery.catalog` 保留为"页面数据"，`gallery_scene` 只做 `App` 的装配消费。
- 验收：`src/gallery.cpp` 与 `include/gallery/gallery_scene.hpp` 里不出现控件构造；
  17 页自检 `pages=17 failures=0 over=0` 且 pixel-diff 与 v1 对齐（除有意变更）；
  截图 page 0 / page 13 证明外观一致。

**共同验收（M1/M2 都要）**：
- `grep -rn "RunUiWindow\\|UiWindowHooks\\|GalleryHost" src/ include/gallery/`
  只允许命中 `detail::` 内部（`ui/app.hpp`、`platform/ui_window.hpp`）；
- `hello_app.cpp` 与新 demo 的写法同构（同一套 `App`/`Add`/属性/事件），
  不允许 demo 有"只有它自己能用的后门 API"。

**顺序**：第 3 步只做"入口统一"（现在这一步）；**M1 在第 5 步**做；**M2 在第 6 步**做。
第 3 步交付时我会明确说明"M1/M2 尚未完成"，不会拿入口统一冒充页面迁移。

"""
t = t.replace(anchor, section + anchor)
out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('M1/M2 milestones added to API_DESIGN')