import os

p = r'D:\contribute\fusion_window\docs\ARCHITECTURE_V2.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

entry = """
---

## 13. 决策：demo 的 scene 归属（2026-11-08，R14 裁定）

**背景（实施方报上来的阻塞）**：`src/demo.cpp` 里几乎没有控件，demo 的界面全在
`include/ui/core/default_host.hpp`（`DefaultUiHost`，约 17KB：Command Surface、多行编辑器、
列表、三层 canvas、原生面板、TSF 宿主接线）。所以"把 demo.cpp 改成 `Add<...>`"这个说法本身是错的——
**demo 的 scene 不在 demo.cpp 里**。同时 `ui::App` 现在只支持"外部 config + hooks"或"内置 Column 场景"
二选一，`Root()` 在 hooks 模式下直接断言。

**裁定：走组合模式，但把职责切干净（不是让 App 变成又一个 host）**

1. **App 永远拥有场景**：`App` 内部就是 `SceneHost`；`Root()` **在两种模式下都可用**。
   `hooks` 只允许承载**平台胶水**：TSF/输入、原生子面板（HWND child）、额外的平台层、
   以及"每帧提交前的回调"。`hooks.buildHost` 这种"用户自带一个 host"的模式**要退场**。
2. **DefaultUiHost 要被拆掉**：它的内容按功能迁到 `src/demo_scene.cpp`（用 facade 重建），
   `default_host.hpp` 在 M1 完成后删除。在此之前它保留，但**不许**再加新东西。
3. **先补布局原语再接 demo**：`Row`、`ScrollView`、`Spacer`（含 stretch 权重）必须先有，
   否则 demo 的"左列表 + 右内容 + 顶部工具条"无法等价重建。
   `Overlay`/`z-order` 仍按第 8 步，但 `Row/ScrollView` 提前到 5c。
4. **等价性口径**：M1 不要求像素级一致，要求**功能可达性一致**——
   同样的命令入口、同样的列表数据、同样的编辑器、同样的面板开关；
   差异必须在提交里列出并配截图（例如"工具条从两行变一行"）。
5. **TSF 接线**：demo 现在自己 `AttachTextServiceHost` + `manageTextService=false`。
   M1 之后这条由 `App` 负责（`AppOptions::manageTextService` 或 `app.textService`），
   demo 里不许再出现手工接线。

**顺序（替代原 5b）**：

| 子步 | 内容 | 判据 |
| --- | --- | --- |
| 5b-1 | 实时 `PreferredHeight`（已完成待验证）+ `OnFocus/OnBlur` + `items` 只读注释 | 提交、smoke 不再裁底部（先用 `ScrollView` 或两页拆） |
| 5c | `Row` / `ScrollView` / `Spacer` + stretch；`Overlay` 至少能"提到最上层"（拖拽/弹层要用） | 新布局能摆出"左列表+右内容+顶条" |
| 5d | App 组合模式：`Root()` 在 hooks 下可用，hooks 只做平台胶水；`manageTextService` 收进 App | demo 能在不自带 host 的情况下起窗 |
| 5e | **M1**：`src/demo_scene.cpp` 用 facade 重建 demo；删 `default_host.hpp` | 功能可达性一致 + 截图 + 三 target 双配置绿 |
| 5f | **M1b**：`MenuBar` 控件化 + 黑色 hack 收进 `ApplyFrameStyle` + `Frameless` 独立示例 | R30 的 5 条复核 |

> 这条决策同时解释了为什么第 5b 步"grep demo.cpp 找 detail::"会拿到空结果：
> 判据本身要改成"demo 的 scene 文件里没有 `detail::` 控件构造"，而不是看 `demo.cpp`。
"""

if '## 13. 决策：demo 的 scene 归属' not in t:
    t = t.rstrip('\n') + '\n' + entry
    out = t.replace('\n', '\r\n') if crlf else t
    open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
    print('decision §13 added')
else:
    print('already')