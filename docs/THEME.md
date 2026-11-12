# 主题 facade（R18 / R19）

> 代码：`include/ui/theme.hpp`（token / 值类型 / 注册表）、
> `include/ui/theme_service.hpp`（运行期切换管线）。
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
#include "ui/theme_service.hpp"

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

### 阶段 2 待办

- [ ] a) demo/gallery 运行中 Light→Dark→brand：三张截图，按钮/输入/卡片/菜单/弹层/
      滚动条全部变色。
- [ ] b) 切换耗时（点击→全部生效）<100ms；切换帧 `over=0`；纯颜色切换 `rebuilds` 不增
      （`ApplyPendingTheme()` 返回 true 但 `ChangedTokensAreGeometryOnly()` 为 true 时
      不请求 layout）。
- [ ] c) 对比度脚本化（沿用 `ui_theme_test` 的 WCAG 计算），窗口版打印同样数值。
- [ ] d) 半帧混色检测：切换当帧抓图，不出现旧底新字 / 新底旧字。
- [ ] e) 子树作用域：暗色侧栏嵌亮色窗口，切换只影响子树。
- [ ] f) `grep` 组件源码无硬编码 `#RRGGBB`（theme.hpp / 测试 / `SHADCN_COVERAGE.md`
      登记项除外）。
- [ ] g) 双配置构建 exit=0、关窗 <2s、无泄漏。

## 7. 文件与目标

| 文件 | 作用 |
| --- | --- |
| `include/ui/theme.hpp` | `ThemeTokens` / `ThemeColor` / `ThemeOverrides` / `Theme` / `ThemeColors` / `ThemeRegistry` / `ThemeMode` |
| `include/ui/theme_service.hpp` | `ThemeService`（Property<Theme>/Property<ThemeMode>、帧边界、帧尾派发、System reader） |
| `src/ui_theme_test.cpp` | headless 验收（CMake target `ui_theme_test`） |
| `artifacts/selftest/ui_theme_accept.txt` | 验收输出（文本） |

构建/运行：

```powershell
cmake --build build --config Release --target ui_theme_test
.\build\Release\ui_theme_test.exe   # exit=0，输出 + artifacts/selftest/ui_theme_accept.txt
```