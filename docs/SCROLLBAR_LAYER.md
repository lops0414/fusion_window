# 滚动条独立 Layer（ScrollBar Lane）

> 规则 **R36**。ScrollBar 尺寸固定（8DIP 预留/8DIP 宽，hover 只改透明度——R41/R43），
> **提升到独立 Layer**，不和内容画在同一层——避免条的动画污染内容静态段/命令列表缓存，
> 也避免反复为条算裁剪。
>
> 实现：`include/ui/components/data/scroll_lane.hpp` 的 `ui::ScrollBarLane`
> （`ScrollBarLane(host, {.z=1,.vertical=true})` + `SetHostBounds/Attach/Detach`）。

## 1. 分层

```
z 高
┌─────────────────────────────┐
│ 诊断浮层（diagnostics）      │
│ Popup Lane（弹层/菜单）      │
│ ScrollBar Lane  ← 新增       │  只放滚动条组件
│ 内容 Layer 0                 │  行/文本/图片/卡片
└─────────────────────────────┘
z 低
```

- 每个窗口（或滚动宿主）一条 Lane；`z = 内容层 + 1`，Popup 在它之上；
- 内容不溢出、没有任何滚动条时**不创建**空 Lane；
- Lane 内只有 `ui::ScrollBar` 组件，不放业务控件。
- **已知边界**：Lane 是挂在窗口 root visual 上的 DComp visual，合成上位于内容 swapchain
  （含其内部的 Popup/诊断 pass）之上。要做到像素级"Popup/诊断压在 Lane 之上"，
  需要把 Popup/诊断提升为 `z = 内容+2` 的独立 Layer——本步未做（当前只保证 Layer 表里
  `lane.z = content+1`，且 Popup 打开时 Lane 不应遮挡弹层内容）。

## 2. 几何

- 预留带固定 **8DIP**（`ScrollBar::ReserveExtent()`，R35/R43）；内容层 `ContentRect = Bounds − 8DIP`；
- hover **不改宽**（8→8）：只把 thumb 不透明度从 0.62 过渡到 0.74（R41/R43），
  **不影响内容 ContentRect**，不触发内容重排/重折行；
- 双条：右下 **8×8** 空白，横竖条各占自己的带（`ScrollbarState::TrackBounds` 有 2DIP edgePadding +
  10DIP inset，天然不覆盖右下角）。

## 3. 命中

1. 指针在预留带（连同条的外扩命中，track 8 + edgePadding 2 + 外扩 2 = **12DIP**）内 →
   **先命中 ScrollBar Lane**（R24/R33 光标：`SizeWE/SizeNS`，可拖、滚轮、翻页）；
2. 带外（含带外 1px）→ 内容层命中（R15）；
3. 拖动 thumb 期间捕获属于 bar；内容层的 hover 不应因指针经过条而闪烁；
4. 条 opacity≈0（R38 闲置隐藏）时 Lane 不参与命中：滚轮/点击都归内容。

## 4. 绘制与缓存

- 条 hover/press/thumb 动画 → **只重绘 ScrollBar Lane**；
- 内容层 `rebuilds` / `staticSegments` 在"仅条动画"期间必须为 0（滚动导致 scrollY 变化除外）；
- Lane 独立计时上报：`draw=bar.ms`，与内容层分开，便于 R1 归因；
- Lane 的 Present 与内容层同一帧序（`userOnFrame → CommitFrame → LayerHost::Sync/Render`，R9）。

## 5. 生命周期

```
visible=false → scrollbar lane detach → layer release → swapchain release → 销毁 bar 控件 → 内容控件 → 窗口
日志：scrollbar lane detach → layer release → swapchain release
```

- 宿主销毁前必须先摘 bar；窗口不可见时 Lane 不 Present；
- 无条（宿主不溢出）不建 Lane：`Attach` 返回 false，`LayerHost` 不分配记录；
- 关闭顺序错误会留下孤儿 visual（R9 销毁顺序）。

## 6. 验收

| 项 | 判据 |
| --- | --- |
| Lane 存在 | 有滚动条时 Layer 列表出现 `scrollbar lane`，`z=内容+1` |
| hover 不污染 | 条 hover 5s：内容 `rebuilds=0`、静态段数量不变、`over=0` |
| 拖动 | 内容层只随 scrollY 变化重绘，bar 独立计时 |
| 命中 | 带内命中 bar（`SizeWE/NS`），带外 1px 命中内容行（给 row id） |
| 双条 | 右下 8×8 空白；hover 仍 8DIP（只改透明度） |
| 生命周期 | `scrollbar lane detach → layer release → swapchain release` 日志完整、exit=0、关窗 <2s |
| 记录 | `artifacts/selftest/scrollbar_layer.txt`：`scrollbar_layer lane=1 z=content+1 hoverRebuilds=0 thumbDragRebuilds=.. over=0 pass=1` |
| 日志 | `artifacts/selftest/scrollbar_layer_log.txt`（`FUSION_LAYER_TRACE`）：attach/detach/release 行 |

## 7. 实现清单

1. `ScrollBarLane`（`include/ui/components/data/scroll_lane.hpp`）：运行期 `LayerHost` 记录（swapchain +
   DComp visual）、`z=content+1`、`Attach/Detach/SetHostBounds/SetHostVisible`；
2. 条绑定：`ScrollBar::BindLane/UnbindLane`；绑定后内容层 `Render` 直接返回（`RenderInLane` 只给 Lane 用）；
   `ScrollBar::WantsHostFrameTick()` 在绑定后返回 false，宿主不再为条动画重录内容（R36）；
3. 命中路由：`ScrollBarLane::HitTest/CursorAt/OnPointer*`，预留带 → Lane 优先；
4. 关闭顺序 + 日志（R9）：`scrollbar lane detach → layer release → swapchain release`；
5. 每个可滚动控件出 `scrollbar_layer.txt` 与截图（本仓库的验收宿主是
   `ui_scrollbar_controls_test` 第 6 行 ListBox + 独立 Lane）。