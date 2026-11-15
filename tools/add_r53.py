import pathlib
p = pathlib.Path("AGENTS.md")
t = p.read_text(encoding="utf-8").replace("\r\n", "\n")

def repl(start, end, new):
    global t
    i = t.find(start); j = t.find(end)
    assert i != -1 and j != -1, (start, end)
    t = t[:i] + new + t[j:]

r19 = """## R19 — 主题 facade 管理、可切换、可定制

- `ui::ThemeTokens`（light/dark 全表）是唯一颜色来源，组件禁硬编码 `#RRGGBB`。
- `ui::Theme` 不可变值类型；`Theme::Light()/Dark()/HighContrast()/With(overrides)`。
- `ui::ThemeRegistry` 由 App 拥有：`Register/Find/Current`；`app.theme` 是 `Property<Theme>`；
  `app.themeMode` 支持 Light/Dark/System 并跟随 OS。
- 运行期切换在帧边界生效；纯颜色切换不得触发布局；<100ms、无半帧混色。
- 子树作用域：`container.theme = theme`；可观测 `app.theme.name`/`OnThemeChanged`。
- 验收：Light→Dark→Brand 三张截图、切换 <100ms、`rebuilds` 不增、对比度 ≥4.5:1、双配置 exit=0。

"""
repl("## R19 —", "## R20 —", r19)

r20 = """## R20 — 以 shadcn PDF 设计稿为像素基准（27 页）

- 基准 `docs/shadcn ui/pdf/...pdf`，LibreOffice Kit 144dpi 渲染到 `artifacts/shadcn_ref/`。
- 每页同结构（大标题+描述+View docs+分隔线+演示区），逻辑画布 1056×736；`ui_gallery` parity 页同构。
- 逐页验收：`page=NN component=.. bbox_delta=0 color_delta=0 radius_delta=0 text_baseline_delta=0 diff_px=0 pass=1`；
  任一页 `diff_px>0` 即整体失败。工具 `tools/shadcn_parity.py`；状态写 `docs/SHADCN_PARITY_PAGES.md`。

"""
repl("## R20 —", "## R21 —", r20)

r45 = """## R45 — `ui_gallery` 左侧必须是分类树（WinUI Gallery 形态）

- 9 分类 + 54 叶子；分类行 chevron 只展开/折叠（右页不变），叶子行才切页。
- 选中行整行 `accent`（跨满宽、圆角 6）；未选中 hover 50%；行高 40DIP、左 padding 12；
  叶子 Badge 高 20/圆角 4/`ring` 描边；展开态与选中项持久化到 `HKCU\\Software\\FusionWindow\\Gallery`。
- 左栏 TreeView + 统一 ScrollBar（8DIP 预留）；**左右两栏都无边框/圆角卡片/阴影/焦点环**，
  只一根 1px `border` 竖线（左右各 16DIP 留白）。
- 主题切换按钮在右页标题行右上（32×32 ghost），DropdownMenu 选 Light/Dark/System/Brand。
- 键盘 ↑↓/←→/Enter/Home/End；54 条目全可达。
- 验收 `gallery_nav.txt`：`categories=9 leaves=54 chevron=1 rowH=40 badge=3 selectedFullRow=1 categoryNoSwitch=1 leafSwitch=54/54 persist=1 scrollbar=1 pass=1`。

"""
repl("## R45 —", "## R46 —", r45)

r46 = """## R46 — 弹层按可用空间自适应方向（禁止固定向下）

- 统一 `PlacePopup(anchor, preferredSize, workArea)`：下方不够 → 上方（底边贴 anchor 顶）；
  右缘越界 → 翻左；四向都不够取空间大的一侧并限高（可用空间 − 8DIP）。
- 超出限高走内部 ScrollBar（R24/R35）；翻转立即生效，resize 后重算。
- 适用 Select/Combobox/DropdownMenu/ContextMenu/Popover/DatePicker/Command/Tooltip。
- 验收 `popup_placement.txt`：`below=1 above=1 flipX=1 maxHeight=1 resizeReclip=1 pass=1`。

"""
repl("## R46 —", "## R47 —", r46)

r53 = """
## R53 — 窗口 chrome 必须是 `App` 上的可选装饰器（pipe），不许另起构造参数

- **App 必须先写**（`ui::App app(config, hooks);`），config/hooks 自由度不得被 facade 收走。
- 标题来自 `config.title`；**菜单来自 `app.menus`**（`Property<std::vector<MenuBar::Item>>`，
  运行期赋值在帧边界重建 band；空则 band 只显示图标+标题）。禁止 `ChromeWindow({ .title=..., .menus=... })`。
- facade 是**空 tag**：`ui::ChromeWindow` / `ui::FramelessWindow`，只用 pipe：
  ```cpp
  auto& form = app.Root(ui::Column{ .gap = 12, .padding = 20 }) | ui::ChromeWindow;
  form.Add<ui::TextBlock>({ .text = L"Hello" });
  ```
  `operator|` 返回 content 容器引用（可继续 `.Add<T>()`）；band 在 content 上方、不继承用户 padding。
- `ChromeWindow`：System + 扩展帧 + **DWM 三键**（R14/R51）+ 真实 HICON + 左边界对齐原生
  + band 双态（仅菜单区激活，R35–R47）+ `noRedirectionBitmap=true`（仅 demo 例外）。
- `FramelessWindow`：自绘三键（R13：E921/E922/E923、hover 100–150ms、关闭 `#C42B1C`/按下 `#B22A1D`），
  其余行为同 ChromeWindow。
- core 允许的最小支撑：`Container::WrapWith(bandSpec)`（仅 `Root(spec)` 后 children 为空时，`aver::verify`）
  与 `App::AddWindowProcHook/AddFrameCallback`（attach-before-Run），空 vector 快路径；不改 platform/components。
- 验收 `chrome_facade.txt`：`chrome=1 frameless=1 pipeOp=1 appFirst=1 configFreedom=1 menusViaApp=1 titleViaConfig=1
  noOptionsArg=1 contentCustom=1 dualState=1 dwmButtons=1 customButtons=1 close=0 pass=1`
  + 两个 demo 截图 + 「原 `app.Root` 写法 vs 加 pipe」对照；默认路径回归（demo/gallery）双配置绿。
"""
if "## R53 —" not in t:
    t = t.rstrip("\n") + "\n" + r53
p.write_text(t, encoding="utf-8", newline="\n")
print("bytes =", p.stat().st_size)
