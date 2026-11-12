# 滚动条独立 Layer（ScrollBar Lane）

> 规则 **R36**。ScrollBar 尺寸固定（10DIP 预留，hover 视觉 12DIP），**提升到独立 Layer**，
> 不和内容画在同一层——避免条的动画污染内容静态段/命令列表缓存，也避免反复为条算裁剪。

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

## 2. 几何

- 预留带固定 **10DIP**（`ScrollBar::ReserveExtent()`）；内容层 `ContentRect = Bounds − 10DIP`（R35）；
- hover 视觉宽 **12DIP**：只在自己的 Lane 内向外扩 1DIP（两侧）——**不影响内容 ContentRect**，
  不触发内容重排/重折行；
- 双条：右下 10×10 空白，横竖条各占自己的带；hover 外扩仍不越出 Lane。

## 3. 命中

1. 指针在预留带内 → **先命中 ScrollBar Lane**（R24/R33 光标：`SizeWE/SizeNS`，可拖、滚轮、翻页）；
2. 带外（含 1px 边界）→ 内容层命中（R15）；
3. 拖动 thumb 期间捕获属于 bar；内容层的 hover 不应因指针经过条而闪烁。

## 4. 绘制与缓存

- 条 hover/press/thumb 动画 → **只重绘 ScrollBar Lane**；
- 内容层 `rebuilds` / `staticSegments` 在"仅条动画"期间必须为 0（滚动导致 scrollY 变化除外）；
- Lane 独立计时上报：`draw=bar.ms`，与内容层分开，便于 R1 归因；
- Lane 的 Present 与内容层同一帧序（`userOnFrame → CommitFrame → LayerHost::Sync/Render`，R9）。

## 5. 生命周期

```
visible=false → detach bar visual → release lane swapchain → 销毁 bar 控件 → 内容控件 → 窗口
日志：scrollbar lane detach → layer release
```

- 宿主销毁前必须先摘 bar；窗口不可见时 Lane 不 Present；
- 关闭顺序错误会留下孤儿 visual（R9 销毁顺序）。

## 6. 验收

| 项 | 判据 |
| --- | --- |
| Lane 存在 | 有滚动条时 Layer 列表出现 `scrollbar`，`z=内容+1` |
| hover 不污染 | 条 hover 5s：内容 `rebuilds=0`、静态段数量不变、`over=0` |
| 拖动 | 内容层只随 scrollY 变化重绘，bar 独立计时 |
| 命中 | 带内命中 bar（`SizeWE/NS`），带外 1px 命中内容行 |
| 双条 | 右下 10×10 空白；hover 12DIP 不外溢到内容文字 |
| 生命周期 | `scrollbar lane detach → layer release` 日志完整、exit=0、关窗 <2s |
| 记录 | `artifacts/selftest/scrollbar_layer.txt`：`scrollbar_layer lane=1 z=content+1 hoverRebuilds=0 thumbDragRebuilds=.. over=0 pass=1` |

## 7. 实现清单

1. `ScrollBarLane`（或复用 `Layer`）：创建/销毁、`z`、attaches bar visual；
2. 滚动宿主把 `ScrollBar` 注册到 Lane（`SetScrollBarLane(lane)`），bar 几何用宿主 bounds 的预留带；
3. 内容层不再绘制 bar、不再为 bar 算 clip；
4. 命中路由：预留带 → Lane 优先；
5. 关闭顺序 + 日志断言（R9）；
6. 每个可滚动控件出 `scrollbar_layer.txt` 与截图。