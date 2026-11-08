# 终极验收目标 2：用本库拼"空当接龙"（FreeCell）

> 与 `MARKDOWN_ACCEPTANCE.md` 并列的**第二个终极验收**。同样只用公开 API，
> 不许在应用里 `detail::` 直连，不许自己写 D2D/DComp。做不到就改库。

## 1. 规则与形态（标准 FreeCell）

- 一副 52 张牌，**8 列 tableau**、**4 个 free cell**、**4 个 foundation**（按花色 A→K 收）；
- 发牌：可指定 seed（默认随机），同 seed 发牌一致（可复现，测试要用）；
- 可移动：单张、以及**按规则可整段搬运的多张**（FreeCell 公式 `(1+free)*(1+empty+1)`，标准版按 4 空列/4 空格算）；
- 操作：单击选中、**拖拽移动**、双击自动送到 foundation、按 `Ctrl+Z` 撤销、`F2` 新局、`Esc` 取消当前拖拽；
- 胜利判定：四个 foundation 收满 52 张 → 弹层提示 + 计数。

## 2. 需要库提供的能力（缺哪个就补哪个）

| 能力 | 用在哪 | 现在 |
| --- | --- | --- |
| **拖拽事件**（`OnDragStart/OnDrag/OnDragEnd` + 指针捕获） | 拖牌、整段搬运 | **缺**（见 `EVENTS.md` §2.5，本次补） |
| 绝对定位/自由布局（`Canvas` 之外） | 牌堆按坐标排、拖拽时浮在最上层 | **缺**：现在只有 Column/Row 流式；需要 `ui::Overlay`/`Absolute` 或 z-order 提升 |
| 命中测试与层级（hover 高亮、拖拽置顶） | 判断落点、牌叠顺序 | 有基础，需暴露 `HitTest(point)` / `BringToFront()` |
| 卡片外观（圆角、阴影、花色字形） | 牌面 | `SurfaceStyle` + `TextBlock` 够用；阴影需 `Shadow` 属性 |
| 动画（移动补间、发牌） | 手感 | 有 `AnimateSlot`，需暴露给控件属性 |
| 撤销栈（应用级） | Ctrl+Z | 库不需要提供，应用自己实现（用 `Property` + 事件） |
| 定时/帧回调 | 动画、计时 | `OnFrame`（`EVENTS.md`） |
| 高分屏/DPI | 牌面缩放 | 已有 |

**结论**：必须补 **拖拽事件（带指针捕获）** 与 **自由布局/Overlay + z-order**，这两个是"能不能做出来"的关键。

## 3. 验收（缺一不算通过）

1. `src/freecell.cpp` 只用 `ui::App` + facade，`grep -n "detail::" src/freecell.cpp` 为空；
2. 固定 seed 的 30 步脚本回放（`--replay seed:steps`）能稳定到达同一局面（截图比对）；
3. 拖拽全程 60fps：拖动中 `peakMs` ≤ 基线 +0.4ms、`over=0`（Release 与 Debug 各一次）；
4. 双击自动送 foundation、`Ctrl+Z` 连续撤销 20 步、`F2` 新局、`Esc` 取消拖拽都正常；
5. 一局可解牌（固定 seed 的已解序列）能走到"52 张全收"并弹胜利；
6. 关窗 <2s；
7. 截图：初始局面、拖拽中（牌跟随指针并置顶）、胜利弹层。

## 4. 实现约束

- 牌面绘制用 `Canvas`（`CanvasMode::Composited` 就行）或组合 `SurfaceStyle` + `TextBlock`；
  **不许**在 `freecell.cpp` 里碰 ID2D1；
- 拖拽必须用库的指针捕获语义（`EVENTS.md` §2.5），不许自己 `SetCapture`；
- 牌堆数据用 `std::vector` + `Property`，任意线程可改（比如后台求解器线程），
  UI 只读快照；求解器（可选）跑在 worker 线程，用 `ui::Post` 回传结果——这也是 R27 的实战验收；
- 所有断言走 `aver::verify`；日志走 `utils::console`。