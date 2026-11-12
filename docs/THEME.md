# 主题 facade（R18 / R19）

> 代码：`include/ui/theme/theme.hpp`（token / 值类型 / 注册表）、
> `include/ui/theme/theme_service.hpp`（运行期切换管线）。
> 规范：`docs/SHADCN_DESIGN.md`（token 与几何的唯一设计源）。
> 验收：`ui_theme_test`（headless）→ `artifacts/selftest/ui_theme_accept.txt`。

## 1. 设计约束

- **唯一颜色来源**：`ui::ThemeTokens`。组件源码禁止 `#RRGGBB`（R18）；阶段 2 起
  `WidgetContext.theme.tokens` 是控件取色的唯一入口。
- **主题是不可变值类型**：`Theme::With(overrides)` 返回**新**主题，不改原对象、不改全局。
- **切换只在帧边界生效**：写 `theme`/`mode` 只是 pending，渲染线程帧首
  `ApplyPendingTheme()` 一次切换 —— 同一帧内所有控件看到同一主题，禁止半帧混色（R19.4）。
- **帧尾派发**：`OnThemeChanged` 只在 `DispatchThemeChanged()`（EndDraw 之后）触发，
  同一帧多次切换只派发一次末值（与 R4/R16 的 Property 帧尾语义一致）。

## 2. Token（light / dark）

值逐字节对齐 `docs/SHADCN_DESIGN.md` §2 与 R18：

| token | light | dark |
| --- | --- | --- |
| background | `#FFFFFF` | `#09090B` |
| foreground | `#09090B` | `#FAFAFA` |
| card / popover | `#FFFFFF` | `#09090B` |
| primary | `#18181B` | `#FAFAFA` |
| primaryForeground | `#FAFAFA` | `#18181B` |
| secondary / muted / accent | `#F4F4F5` | `#27272A` |
| mutedForeground | `#71717A` | `#A1A1AA` |
| destructive | `#EF4444` | `#7F1D1D` |
| destructiveForeground | `#FAFAFA` | `#FAFAFA` |
| border / input | `#E4E4E7` | `#27272A` |
| ring | `#A1A1AA` | `#D4D4D8` |
| selection | `= primary` | `= primary` |

`selection` 是 R18 表外派生项：shadcn 的 `::selection` 使用 `bg-primary`，所以
`selection = primary`（`With(.primary=…)` 时自动跟随，除非显式覆盖 `selection`）。

几何 / 间距 / 字号 / 阴影（两套主题共用，light 默认值）：

- 圆角：`sm 4 / md 6 / lg 8 / xl 12`（控件默认 `md`，卡片 `xl`）；
- 控件：`controlHeight 36 / controlPaddingX 12 / cardPadding 24`；
- 间距：`space1 4 / space2 8 / space3 12 / space4 16 / space6 24`；
- 字号：`xs 12 / sm 14 / base 16 / lg 18 / xl 20 / 2xl 24 / 3xl 30`；
- 阴影 alpha：`sm 0.05 / md 0.10`。

`Theme::HighContrast()` 不写死颜色：background/foreground/border/ring/primary 全部走
`GetSysColor(COLOR_WINDOW / COLOR_WINDOWTEXT / COLOR_HIGHLIGHT …)`，随系统高对比主题
（黑底黄字 / 白底黑字）自动正确。

## 3. API 示例

### 3.1 内置主题 + 定制（R19.6）

```cpp
#include "ui/theme/theme_service.hpp"

ui::Theme theme = ui::Theme::Dark();

// 只改 primary / 圆角，其余 token 原样；原 theme 不被修改
ui::Theme brand = ui::Theme::Light().With({
    .primary = 0x7C3AED,     // 也可写 ui::rgb(0x7C3AED)
    .radiusMd = 10.0f,
    .controlHeight = 40.0f,
});

std::wstring name = brand.name;   // "light-custom"（可观测，R19.7）
```

### 3.2 注册表（`ThemeRegistry`，App 拥有）

```cpp
ui::ThemeRegistry themes;                      // 自动注册 light / dark / high-contrast
themes.Register(L"brand", brand);              // 同名返回 false，不覆盖已有项
std::optional<ui::Theme> found = themes.Find(L"brand");
if (!found.has_value()) { /* 未知名字 → nullopt */ }

themes.SetCurrent(L"brand");
ui::Theme current = themes.Current();          // 任意线程可读（seqlock）
```

### 3.3 运行期切换（`ThemeService`）

```cpp
ui::ThemeService themeService;

// 任意线程：赋值 = 请求切换；下一帧帧首统一生效
themeService.theme = ui::Theme::Dark();
themeService.theme = ui::Theme::Dark().With({ .primary = 0x7C3AED });

// Light / Dark / System
themeService.mode = ui::ThemeMode::System;     // 跟随 OS（AppsUseLightTheme）

// WM_SETTINGCHANGE 时（窗口线程）：
themeService.OnSystemSettingChanged();

// 帧首（userOnFrame 之后、CommitFrame 之前）：
if (themeService.ApplyPendingTheme()) {
    // 纯颜色切换：只重绘，不请求 layout（R19.4b）
}

// 帧尾（EndDraw 之后）：
themeService.DispatchThemeChanged();

// 订阅（帧尾派发，回调参数 = 已生效主题）
auto connection = themeService.OnThemeChanged([&](const ui::Theme& applied) {
    // 用 applied.tokens 更新缓存/自绘内容
});
```

App 门面（阶段 2，应用只需要这三行）：

```cpp
ui::App app(options);
app.themes.Register(L"brand", ui::Theme::Dark().With({ .primary = 0x7C3AED }));
app.theme = *app.themes.Find(L"brand");   // 赋值即请求切换，帧首生效
app.themeMode = ui::ThemeMode::System;    // Light / Dark / System
app.OnThemeChanged([](const ui::Theme& applied) { /* 帧尾，已生效 */ });

// 子树作用域（容器及其全部后代）：
sidebar.theme = ui::Theme::Dark();
sidebar.theme = std::nullopt;             // 恢复继承
```

System 模式的注册表读取可注入，便于 headless 测试：

```cpp
bool osPrefersLight = true;
themeService.SetSystemThemeReader([&] { return osPrefersLight; });
themeService.mode = ui::ThemeMode::System;
themeService.ApplyPendingTheme();
osPrefersLight = false;              // 模拟 AppsUseLightTheme 1 → 0
themeService.OnSystemSettingChanged();
themeService.ApplyPendingTheme();    // → Dark
```

默认 reader 是 `ui::ReadAppsUseLightTheme()`：
`HKCU\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize\AppsUseLightTheme`
（`1` = 浅色；读不到按浅色）。

### 3.4 子树作用域（阶段 2 规划，R19.5）

阶段 1 只提供**主题值**与切换管线；子树作用域在阶段 2 接到容器上：

```cpp
// 计划中的 facade（阶段 2）
sidebar.theme = ui::Theme::Dark();     // 暗色侧栏嵌在亮色窗口
sidebar.theme.reset();                 // 恢复继承父级（随控件销毁自动恢复）
```

实现约束（写进阶段 2 验收）：子树主题在帧首随 `ApplyPendingTheme()` 一起发布；
子控件只读**离自己最近的**作用域主题；切换只影响该子树，父/兄弟控件的 `rebuilds` 不增。

## 4. 线程契约（R4）

| 操作 | 允许线程 | 同步机制 | 最坏阻塞 |
| --- | --- | --- | --- |
| `theme = …` | 任意 | `WidgetCell<Theme>` seqlock 写令牌 | 一次 CAS + 一次拷贝 |
| `mode = …` | 任意 | `std::atomic<ThemeMode>` store | 一次原子写 |
| `ApplyPendingTheme()` | 渲染线程帧首 | WidgetCell Commit + seqlock 读 | 3 次读重试 |
| `DispatchThemeChanged()` | 渲染线程帧尾 | Signal 原子快照 + 每回调复查令牌 | 回调执行时间 |
| `OnThemeChanged` / Connection 析构 | 任意 | 原子槽 CAS / 原子 store | 一次 CAS |
| `ThemeRegistry::Register` | 任意 | 不可变快照 CAS（失败重试） | 一次 CAS + 一次拷贝 |
| `ThemeRegistry::Find/Size` | 任意 | 原子快照 load | 一次原子读 |
| `ThemeRegistry::SetCurrent` | 任意 | seqlock 双槽发布 | 一次 CAS |
| `ThemeRegistry::Current` / `ThemeService::Current` | 任意 | seqlock 读（≤3 次重试） | 3 次读重试 |
| `SetSystemThemeReader` | 初始化期（单写者） | 普通赋值 | 0 |
| `OnSystemSettingChanged` | 任意（通常窗口线程） | 原子 store + requestFrame | 一次原子写 |

- 回调中**不持任何 GUI 锁**；回调里再写 `theme` 落到下一帧。
- `ThemeService` 是 App 成员、非可复制；`Register` 运行期调用是安全的（CAS 快照），
  但建议在 `Run()` 前注册，避免首帧多一次拷贝。

## 5. 阶段 1 兼容桥（阶段 2 删除）

`WidgetContext.theme` 在阶段 2 之前仍是旧 `ui::Theme`，控件读 `surfaceColor` /
`accentColor` / `outlineColor` / `textColor` / `bodyFontSize` / `fontFamily` 等旧字段。
阶段 1 的 `Theme` 保留这些字段，并在 `Light()/Dark()/With()/SyncLegacyColors()` 中从
token 同步：

| 旧字段 | token |
| --- | --- |
| surfaceColor | background |
| surfaceAltColor | muted |
| cardColor / cardOutlineColor | card / border |
| outlineColor / textColor | border / foreground |
| accentColor / primaryColor | primary / primary |
| mutedTextColor | mutedForeground |

`ThemeColors AsThemeColors()` 提供 4 色视图（surface/accent/outline/text）供旧代码迁移。
`operator==` 只比较 `name + tokens`，旧桥接字段不参与。

## 6. 验收清单（R19 a–g）

阶段 1（headless，`ui_theme_test`，本提交）：

- [x] **token**：Light/Dark 16 个颜色 token 与 R18 表逐字节相等（alpha=1），
      圆角/几何/间距/字号/阴影默认值逐项校验；逐行打印 token 表。
- [x] **With 不可变**：`With(.primary=0x7C3AED)` 只改 primary/selection，其余 14 色与
      几何/间距/字号不变；原 Theme 字段未被修改。
- [x] **Registry**：`Register`/`Find`/`Current`/`SetCurrent`；同名注册返回 false；
      未知名字 `Find` 返回 `nullopt`。
- [x] **System 模式**：注入 fake reader，模拟 `AppsUseLightTheme 1→0→1`，
      `mode=System` 下 `OnSystemSettingChanged()` + 帧首 Apply 跟随切换；
      非 System 模式忽略 `WM_SETTINGCHANGE`。
- [x] **帧边界**：同帧连续写 3 次 theme → Apply 前 `appliedCount` 不变、
      Apply 后只 +1，生效值是最后 1 次；空 Apply 返回 false 且不增计数。
- [x] **帧尾回调**：Apply 不派发；`DispatchThemeChanged()` 派发一次末值；
      同帧两次切换只派发一次。
- [x] **HighContrast**：background/foreground/ring 与 `GetSysColor` 相等。
- [x] **对比度**：Light/Dark 的 正文/背景、按钮文字/按钮底、次要文字/背景
      全部 ≥ 4.5:1（数值打印在验收表里；destructive 对按 R18 原值仅记录）。

### 阶段 2 实测记录（`v2(19b/10)`）

实现：

- **WidgetContext**：新增 `ThemeTokens tokens`（light 默认）；`WidgetContext.theme` 保留旧字段作迁移期镜像。
  `facades.hpp` / `widgets.hpp` 的控件颜色全部改从 `context.tokens.*` 取（primary/border/foreground/
  muted/card…），源码里不再有颜色字面量。
- **绘制期颜色角色**（`include/ui/detail/theme_color_map.hpp`）：控件构造时拿到的是 token 颜色，
  绘制时 `PrepareSharedBrush` / `DrawSurfaceBorder` / 富文本 run brush 把"源颜色"映射成当前
  生效主题的同角色 token（忽略 alpha、保留调用方 alpha）。因此运行期切换**不重建控件、不重排**。
  映射表按渲染线程 `thread_local` 隔离多窗口；gallery 自有调色板通过
  `RegisterThemeColorSource` 登记角色后同样参与切换。
- **App facade**：`app.theme`（赋值进 pending）、`app.themeMode`（Light/Dark/System）、
  `app.themes`（`ThemeRegistry`）、`app.OnThemeChanged`（帧尾派发）；帧首 `ApplyThemeFrameBegin`
  一次发布 tokens + 作废一次渲染缓存，帧尾 `DispatchThemeChanged`。根背景走
  `UiWindowHooks::clearColor`（每帧读已生效主题的 background）。
- **子树作用域**：`Container::theme = Theme`（`std::optional<Theme>`，`nullopt` 恢复继承）；
  布局帧首下发到子树每个组件（`UIComponent::themeScope`），宿主绘制前用该作用域 tokens 解析颜色。
- **入口**：demo 菜单「主题(T)」Light/Dark/System/brand；gallery 导航区四个主题按钮 +
  F5 Light / F6 Dark / F7 System / F8 brand。

实测（Release，200% DPI）：

| 项目 | 结果 |
| --- | --- |
| 点击 → 生效 | dark `0.044ms`、brand `0.081ms`（Debug 0.12/0.09ms，均 <100ms） |
| 切换帧 over | `0`（cpuMs dark 0.737 / brand 0.712） |
| 布局重排 | `HitIndexRebuilds` 切换帧 delta = 0（纯颜色不重排） |
| 颜色命令重录 | 每帧 `cacheRebuilds=1`、`segmentRebuilds=0`（命令列表烘焙颜色，切换后必须重录一次；不是布局） |
| 像素 | light：root `#FFFFFF`、按钮 `#18181B`、侧栏 `#09090B`；dark：`#09090B`/`#FAFAFA`/`#09090B`；brand：`#FFFFFF`/`#7C3AED`/`#09090B` |
| 半帧混色 | 三张截图的 root/侧栏/按钮同属一套主题，无"旧底新字"组合 |
| 子树作用域 | 侧栏在 Light/Dark/brand 三次切换中都保持 `#09090B`，子树外 root 随全局变化 |
| 对比度 | Light 19.90 / 16.97；Dark 19.06 / 16.97（正文/背景、按钮文字/按钮底） |
| 关窗 | gallery 109ms、demo 115ms、window test 105–116ms，均 exit=0 |
| 去硬编码 | `grep -E '#[0-9A-Fa-f]{6}|Segoe UI' include/ui/components include/ui/api/facades.hpp include/ui/api/widgets.hpp` → 0 命中 |

证据：`artifacts/selftest/ui_theme_window_accept.txt`、`ui_theme_apps.txt`、
`ui_theme_window.txt`；截图 `artifacts/theme/{theme, gallery, demo}-{light,dark,brand}.png`（gitignore）。

### 阶段 1 实测记录（本提交）

- `ui_theme_test` Release / Debug：`checks=115 failures=0 result=PASS`、`exit=0`
  （输出 `artifacts/selftest/ui_theme_accept.txt`）。
- token：light/dark 各 16 色与 R18 表逐字节相等；几何/间距/字号/阴影默认值逐项相等。
- 对比度（WCAG）：light `正文/背景 19.90`、`按钮文字/按钮底 16.97`、`次要文字/背景 4.83`；
  dark `19.06 / 16.97 / 7.76`（均 ≥4.5；destructive 对为 R18 原值 3.61 / 9.60，仅记录）。
- 帧边界：同帧写 3 次 theme → `appliedCount 0→1`、`current=high-contrast`；
  Apply 前 `Current` 仍是旧主题。
- System：fake reader `1→0→1` 下 appliedCount 递增，`current` 跟随 Light↔Dark。
- 干净 HEAD（`e66382e`）+ 本提交文件：`fusion_window` / `ui_gallery` Release+Debug 构建绿，
  `ui_hello` / `ui_theme_test` 构建绿（证明主题头文件对旧控件代码向后兼容）。

### 阶段 2 验收（本提交 `v2(19b/10)`）

- [x] a) demo/gallery 运行中 Light→Dark→brand：gallery/demo 各三张截图（`artifacts/theme/`），
      受控窗口测试逐点取色证明按钮/输入/卡片/列表/进度条/滚动条都随主题变色。
- [x] b) 切换耗时 `0.09ms`（<100ms）；切换帧 `over=0`；纯颜色切换 `HitIndexRebuilds` delta=0。
      命令列表缓存里烘焙了颜色，切换后 `cacheRebuilds=1` 的一次性重录不能算布局重排。
- [x] c) 对比度脚本化（`ui_theme_test` + window test 同一 WCAG 公式）：正文/按钮 ≥4.5:1。
- [x] d) 半帧混色检测：切换后当帧截图 root/侧栏/按钮取色同属一套主题。
- [x] e) 子树作用域：暗色侧栏嵌亮色窗口，三次切换侧栏像素恒为 `#09090B`，子树外随全局变化。
- [x] f) `grep` 组件源码无硬编码 `#RRGGBB` / `Segoe UI`（0 命中）。
- [x] g) Release/Debug 构建绿；gallery/demo/window test 关窗 105–118ms（<2s）、exit=0、无泄漏。

已知限制：命令列表缓存烘焙颜色，切换后必须重录一次（`cacheRebuilds` 每切换帧 1 次），
这是颜色生效的必要成本，不改变布局/命中索引。

## 6.1 R27 裁剪修复（`v2(19c/10)`）

事故：gallery 连续切主题几次后内容越出 ScrollArea 视口。根因与修法：

1. **clip 归属被清空却没重建**：主题切换调用 `RenderEngine::InvalidateStaticCaches()`，
   其中 `componentClipOwners_.clear()` 只是防悬垂；原来只有 `NeedsRenderOrderRefresh(host)`
   为真才重建 clip 归属。纯颜色切换可见集合没变 → 重烘的命令列表拿到空 clip（不裁剪）。
   修法：新增 `clipOwnersDirty_`，清空后下一帧**无条件** `RefreshComponentClipOwners`。
2. **归档段带旧主题颜色/旧 clip**：`archivedSegments_` 原样保留，切页时
   `TakeArchivedSegment` 会把旧段拿回来。修法：主题失效时清空归档段；段 key 增加
   `recordedClip/hasRecordedClip`，`TakeArchivedSegment` 与 `SegmentNeedsRebuild` 都比较
   当前 clip，视口变了必须重录。
3. **高 DPI clip 取整**：`PushAxisAlignedClip` 前新增 `SnapClipRect`（按 DC DPI floor/ceil
   到设备像素），避免 200% 下边缘多 1px；段录制与动态绘制共用。
4. **几何 token 变更**：`ApplyThemeFrameBegin` 比较 `ChangedTokensAreGeometryOnly`，
   半径/控件高/间距/字号变才 `RequestLayout()`；纯颜色不重排。
5. **回归**：`ui_theme_window_test` 驱动 20 次主题（Dark/Light/System/Brand）× 25%/50%/100%
   滚动，逐帧 PrintWindow 取色检查视口外 8px 环；`ui_gallery` 同样 20×3，检查右卡外
   4px 边带。结果：
   - `ui_theme_window_test`: `theme_clipping toggles=20 scroll=3 outOfViewportPixels=0 over=0 hitMismatch=0 pass=1`
   - `ui_gallery`: `theme_clipping gallery toggles=20 scroll=3 outOfViewportPixels=0 checked=2541600 pass=1`
   - 脚本：`tools/probes/theme_clip_regression.ps1`、`tools/probes/theme_gallery_clip.ps1`;
     证据：`artifacts/selftest/theme_clip_regression.txt`、`theme_clip_gallery.txt`。

## 7. 文件与目标

| 文件 | 作用 |
| --- | --- |
| `include/ui/theme/theme.hpp` | `ThemeTokens` / `ThemeColor` / `ThemeOverrides` / `Theme` / `ThemeColors` / `ThemeRegistry` / `ThemeMode` |
| `include/ui/theme/theme_service.hpp` | `ThemeService`（Property<Theme>/Property<ThemeMode>、帧边界、帧尾派发、System reader） |
| `src/ui_theme_test.cpp` | headless 验收（CMake target `ui_theme_test`） |
| `artifacts/selftest/ui_theme_accept.txt` | 验收输出（文本） |

构建/运行：

```powershell
cmake --build build --config Release --target ui_theme_test
.\build\Release\ui_theme_test.exe   # exit=0，输出 + artifacts/selftest/ui_theme_accept.txt
```