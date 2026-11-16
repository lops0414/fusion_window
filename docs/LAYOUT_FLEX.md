# 布局主轴分配 = 标准 Flexbox

`Column` / `Row` 的主轴（Column 纵向、Row 横向）分配语义与 CSS Flexbox 一致：
**固定项保持自然尺寸，拉伸项按 `grow` 比例瓜分剩余**。本文只讲主轴这一条线，
交叉轴（Column 的宽、Row 的高）与滚动容器口径见 `docs/ARCHITECTURE_V2.md` §13。

实现落点：

| 位置 | 职责 |
|---|---|
| `include/fusion/ui/api/layout.hpp` `ui::detail::FlexItem` / `DistributeFlexMainAxis` | 唯一一份分配算法（Row/Column 共用） |
| `include/fusion/ui/api/app.hpp` `ColumnLayout::Arrange` / `RowLayout::Arrange` | 采集每项的 grow / natural / min / max，再调上面的算法排 rect |
| `include/fusion/ui/api/app.hpp` `Container::Add<T>` | 容器创建的唯一入口（`grow` → `stretch` 透传） |

## 1. 算法（一次分配，无二次回填）

对某个容器的所有可见子项：

```
fixedSpace = Σ(grow==0 的 natural) + (n-1)*gap
remaining  = innerExtent - fixedSpace
growTotal  = Σgrow
finalExtent(拉伸项) = remaining * grow / growTotal
```

四项硬性约定：

1. **固定项（`grow == 0`）**：`extent = natural`（自然测量尺寸），永不参与瓜分。
2. **拉伸项（`grow > 0`）**：`extent` **只有** `remaining × grow / Σgrow` 一项，
   **不再叠加**初始测量宽/高。旧实现是「`minExtent` 打底 + 剩余按 stretch 分」，
   嵌套中间容器因此永远吃不到那块空间（实测嵌套 Row 只剩 44px 高）。
3. **`remaining` 只由固定项与 gap 扣减**，padding 已经在 `innerRect` 里扣过一次，
   不重复计算。
4. **递归向下**：父容器给子容器 `ArrangeChild(rect)`，子容器拿到的是**已经算好的
   主轴尺寸**，再对它的子项跑同一套算法。

## 2. `grow` 推断（智能默认）

容器节点（Row/Column/ScrollView/Overlay）不写 `grow` 时**可能**自动吃剩余；
叶子（Button / TextBlock / TextInput 等 facade）永远保持内容尺寸。收敛成下表：

| 容器 | 子项类型 | 主轴可滚动 | 不写 grow 的结果 |
|---|---|---|---|
| `Row` | 容器（Column/Row/ScrollView/Overlay） | 否 | **推断吃剩余**（见下方权重规则） |
| `Row` | 容器 | 是（`overflowX` 滚动） | 保持自然宽（剩余宽度不存在） |
| `Row` | 容器且显式 `preferredWidth > 0` | 任意 | 保持显式宽 |
| `Row` | 叶子 facade | 任意 | 保持内容宽（`ContentWidth()` 兜底） |
| `Column` | 任意 | 任意 | 保持自然高（**纵向不推断**） |

**纵向为什么不推断**：Column 的高度决定整页内容高度。给「没写 grow 的容器」自动
吃满剩余高度，会把一行 20px 的标签拉成整屏，也会把上层的 `Empty`/`Card` 内部几何
挤出 bounds（实测「Empty 按钮」被推到屏幕外，点不到）。要占剩余高度请显式写
`.grow`（等于迁移前的 `stretch` 语义）。

**推断项的权重**：显式 `grow` 已占掉 `1.0` 的一部分时，容器只吃剩下的那一份，
平均分给所有推断项：

```
inferred = (Σ显式grow > 0) ? max(0, (1 - Σ显式grow) / 推断项数) : 1.0
```

这样 `Spacer(0.25) + 容器 + Spacer(0.25)` 得到 25% / 50% / 25%，
而不是「容器吃满 + 两个 Spacer 各 25% 溢出 50%」。

## 3. 边界防呆

| 情况 | 行为 |
|---|---|
| `remaining < 0`（固定项已写满/写超） | 固定项按 natural 排布，拉伸项退到 `max(minExtent, 1)`，**允许溢出**，不把控件压成 0 宽 0 高 |
| 全部无 grow，且没有可推断容器 | 全部按 natural 靠左（Row）/ 靠顶（Column）排，不撑满 |
| `Σgrow > 1` | 不报错、不静默：按 `Σgrow` 归一化（比例不变），并在 `FUSION_LAYOUT_TRACE` 指定的文件里一次性告警 `[layout] grow 总和 > 1（Σ=…, inner=…）` |
| `maxExtent` 打到上限 | 该帧按上限裁剪，**不做二次重分配**（多出来的空间留在行尾，下一帧不抖动） |

## 4. API

```cpp
// 容器：grow 直接写在 spec 里（透传 Container::Stretch()）
auto& area = scope.Add<ui::Column>({ .gap = 30, .padding = 0, .grow = 1.0f });

// 容器创建只有一条路径：模板 + ContainerSpec concept，禁止 Add(ui::Column{...})
auto& row = area.Add<ui::Row>({ .gap = 12, .padding = 0 });
row.Add<ui::Spacer>({ .grow = 1.0f });   // 吃掉 Row 里所有剩余宽
row.Add<ui::Button>({ .text = L"确定" }); // 56px 内容宽，不会被拉伸
```

- `ui::Column` / `ui::Row` / `ui::ScrollView` / `ui::Overlay` 各有 `float grow = 0.0f`；
  `grow > 0` 时 `Container::Add` 把它写进子容器的 `stretch`，与旧字段同一份存储
  （不是第二套权重）。
- `ContainerSpec` concept 只覆盖这四个容器；`Add` 是模板特化 → `ContainerKind`
  走同一条创建路径。**禁止**把 `Column/Row/ScrollView/Overlay` 改造成 `Component`。
- 验收口径：`git grep -n "Add(ui::\(Column\|Row\|ScrollView\|Overlay\){"` 无源码命中
  （仅剩 `docs/TODO.md` 的规格原文与头文件里"禁止这样写"的注释）。

## 5. 与旧语义的差异（迁移时必须知道的坑）

1. **拉伸项不再叠加自然尺寸**。旧口径「`minHeight` 打底 + 剩余按 `stretch` 分」在
   新口径下等价于 `grow` 语义变化：同样是 `stretch = 0.30`，旧结果 0.30×(总−下限)+下限，
   新结果是严格的 0.30×总。`SplitView` 的弹性栏因此改成**直接下发显式尺寸**
   （`preferredWidth/Height = extent`，`stretch = 0`，见
   `include/fusion/ui/components/data/split_view_facade.hpp::ApplyPaneProps`），
   否则实测拖拽比例从 0.30 掉到 0.24。
2. **纵向不推断**：把「上层容器自动吃满」当默认的代码会塌，必须补 `.grow`。
3. **Row 里的容器默认变宽**：以前需要手写 `stretch = 1` 才铺满的行内面板，
   现在不写也铺满；要贴边保留自然宽，写显式 `preferredWidth`。

## 6. 验收

Target：`ui_layout_grow_test`（真实窗口、真实帧边界）。`--auto` 跑三例，
`FUSION_LAYOUT_CASE=1|2|3` 可单跑；证据 `artifacts/selftest/layout_grow.txt`，
截图 `artifacts/record/layout_case{1,2,3}.png`。

| criterion | 场景 | 实测 |
|---|---|---|
| `grow_ratio` | 验收代码原样：`Spacer(0.25) + Column + Spacer(0.25)` | `scope=964.00 area=482.00 ratio=0.5000`（期望 0.5） |
| `fill_children` | `area` 内 hint / name 是否撑满 | `area=482.00 hint=482.00 name=482.00` |
| `leaf_protected` | 叶子不被拉伸，右侧 Spacer 吃掉剩余 | `buttons=482.00 ok=56.00 quit=56.00 spacerTakesRest=1` |
| `nested_no_collapse` | Row 里嵌套 Column 不塌成细条 | `area=(482.00x182.48) buttons=(482.00x44.00)` |
| `grow_split_03_07` | Column 内 0.3 / 0.7 两块 | `left=289.20 right=674.80 ratio=(0.3000,0.7000)` |
| `recursive_halves` | 内层 Row（grow=1）两块 0.5 递归 | `inner=289.20 half1=144.60 half2=144.60` |
| `normalize` | `grow=1` 与 `grow=2`（Σ=3） | `grow1=321.33 grow2=642.67 ratio=(0.3333,0.6667)` |

全部 `pass=1`，进程 `exit=0`，关窗 `closeMs` 20–27ms；文件末尾另有一行与验收口径逐字
对齐的汇总：`grow_ratio=1 nestedNoCollapse=1 leafProtected=1 normalize=1 pass=1`。

回归口径（结构性改动必须对拍）：

- `ui_step8_test` / `ui_widgets_smoke` / `ui_layout_repro` / `ui_app_scene` /
  `ui_menu_test` / `ui_frameless` / `ui_hello` / `ui_canvas_test` / `ui_gallery`：
  `tools/probes/step8_smoke.ps1` 10/10 起窗成功、关窗 54–132ms（<2s 门槛）；
- `ui_gallery` 迁移前后逐页像素对拍：`p0/p1/p3 diffPx=0`，`p7 diffPx=710` 全部落在
  spinner 动画弧（x∈1436..1507, y∈268..339），属动画相位差，非布局变化；
- R48 静止零重绘、R1 帧预算：`ui_primitives_test` 输出 `over=0 peak=1.60ms`。
