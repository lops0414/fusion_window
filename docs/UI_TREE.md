# UI_TREE — `include/` 目录归属与 include 规范（R54）

本文件是源码目录的**唯一归属表**。新增/移动文件必须先在这里登记，再提交代码。

## 1. 目录树（2026-11-15 重组后）

```
include/
├─ fusion/                 ← 只允许 ui/
│  └─ ui/
│     ├─ api/              公开 facade：App / Container / Theme / FontSpec / 窗口 chrome
│     ├─ core/             组件基类、属性、场景图、宿主、动画、并发
│     ├─ components/
│     │  ├─ data/          Card / Table / TreeView / ScrollBar / ListBox …
│     │  ├─ inputs/        TextInput / Select / DatePicker / ColorPicker / SpinButton
│     │  ├─ overlays/      Dialog / Popover / Tooltip / MenuBar / Toast
│     │  ├─ primitives/    Button / Badge / Checkbox / Slider / ProgressBar …
│     │  └─ text/          TextBlock
│     ├─ detail/           非公开实现（字体注册、动画后端、弹层、测试钩子）
│     ├─ gfx/              Canvas / ColorF / Font
│     └─ theme/            主题 token、Theme 服务、theme_color_map
├─ platform/               窗口 / DWM / 图标 / TSF 文本服务
├─ gallery/                控件画廊场景与分类目录
├─ demo/                   演示场景（demo_scene.hpp 含实现）
├─ export/                 4 个模块单元：fusion / :base / :core / fusion.testing
└─ prelude/                win32_prelude（唯一一支；std 走 import std，R0）
deps/utils/                 aver.hpp / console.hpp（第三方风格工具层）
```

**硬规则**：`include/fusion/` 下除了 `ui/` 不允许有任何东西。

## 2. include 规范

1. 搜索根只有两个：`include/` 与 `deps/`。
2. 引号 include 一律写**以 include/ 为根的规范路径**：
   - `#include "fusion/ui/core/host.hpp"`
   - `#include "platform/dwm.hpp"`
   - `#include "gallery/catalog.hpp"` / `#include "demo/demo_scene.hpp"`
   - `#include "prelude/win32_prelude.hpp"`
   - `#include "utils/console.hpp"`（走 `deps/`）
3. **禁止 `../` 相对爬升**（重组时已全部改写，`tools/check_includes.py` 可查）。
4. 消费端 TU 顺序固定：`#include "prelude/win32_prelude.hpp"` → `import fusion;`。
5. **禁止任何 std 文本包含**（R0）：std 一律 `import std;`（:base 已 `export import std;`）。

## 3. 一个概念一个文件（本次合并登记）

| 合并后唯一文件 | 吸收掉的旧文件 |
|---|---|
| `fusion/ui/api/layout.hpp` | 旧 `ui/core/layout.hpp`（LayoutBase / 三种栈布局） |
| `fusion/ui/core/events.hpp` | 旧 `ui/core/drag_event.hpp`（DragEvent / DragTarget） |
| `fusion/ui/detail/popup.hpp` | 旧 `ui/detail/popup_placement.hpp` + `popup_shadow.hpp` |
| `fusion/ui/theme/theme_color_map.hpp` | 旧 `ui/detail/theme_color_map.hpp`（搬家） |
| `demo/demo_scene.hpp` | 旧 `ui/detail/..` 不存在 + `src/demo_scene.cpp`（实现并入头） |

- `ContentRoot` 契约从 layout 下沉到 `ui/core/ui_component.hpp`（断开 layout → host 包含环）。
- `components/data/common.hpp` 改为只依赖 `ui/core/ui_component.hpp`（它本来就不需要 layout）。

## 4. 验收

```
ui_tree.txt:
  fusionOnlyUi=1 siblings={platform,gallery,demo,export,prelude}
  relativeIncludes=0 guards=113/113 build=1 gallery=pass pass=1
```

检查项：

- `Get-ChildItem include/fusion -Directory` 只输出 `ui`
- `tools/check_includes.py` 的 `unresolved` 只允许 `src/demo.cpp` 的 imgui 三行（`#if 0` 内）
- `git grep "#pragma once" -- include deps` 为空
- `git ls-files '*.ixx'`、`git ls-files | grep modules/` 为空
