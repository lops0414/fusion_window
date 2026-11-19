# 布局引擎 v7 —— 架构重整 / Flex 柔性约束 / Flow / Grid / Anchors

> 契约：《UI 布局引擎重构升级 · 完整终极版契约》（下称“契约”）。本文件只写**本项目怎么落地**：
> 现有 API 与契约的差异、内部结构、算法与复杂度、每一条硬性禁止怎么被机械保证。
> 判据一律回到契约 §4（用例）与 §6（自检清单）。

## 1. 现有基线与契约的差异（差异即工作量）

调查结论（`include/fusion/ui/api/{layout,widgets,facades_primitives,app}.hpp`）：

| 现状 | 契约要求 | 处理 |
|---|---|---|
| `Container`（Row/Column/ScrollView/Overlay）能 `Add`，控件 facade 不能 | Panel/Button/TextInput/Grid 都能 Add；Leaf 编译期不能 | 新增 `ComponentFacade` / `LeafFacade` 两层；`Add` 只在 `ComponentFacade` 上 |
| 没有 `ui::Panel` / `ui::Icon` / `ui::Tag` | 契约 §2.1/§2.3/§4.5 直接使用 | 新增三个 facade（Panel=Component，Icon/Tag=Leaf） |
| 契约写 `ui::Label` | 本项目为 `ui::TextBlock`（`Label` 是 shadcn 变体） | 契约里的 `Label` 一律按 `TextBlock` 落地；`Label` 也保持 Leaf |
| `grow` 只有权重分配，没有 `min/max/ideal` | 三件套 + 两轮差额回流 | `DistributeFlexMainAxis` 升级；`idealWidth/idealHeight` 新增 |
| 无 Flow / Grid | 新增 | 新增 `ContainerKind::Flow/Grid` + `FlowLayout`/`GridLayout` 策略 |
| 无 anchors | 6 线 + baseline + fill/centerIn + 父哨兵 | 新增 `ui/core/anchors.hpp` + `WidgetFacade::anchors` + Container 端求解器 |
| 契约写 `ui::Size::Auto`、`ui::size::unset` | 本项目统一为**一个** `ui::Size` | 取值一律 `ui::Size::Unset/Auto/Inherit`（首字母大写）；不提供 `ui::size::*` 小写别名，见 `docs/FACADE_SIZE.md` §0 |
| 布局策略 `LayoutPolicy` 已经是可替换对象 | §7 要求容器与算法解耦 | 保持现状：容器只负责容纳/生命周期/调 `policy_->Arrange`；Flow/Grid 也走同一接口 |

`Add` 是唯一入口（禁止 `setParent/attach`）：父子关系只能由
`Container::Add<T>` / `ComponentFacade::Add<T>` 建立，两者最终都走
`App::AddWidget<T>(options, Container&)`。

## 2. 组件能力分层

```
WidgetFacade        // Node 层：bounds / anchors / parent / dependents / width-height；**没有** Add
├─ ComponentFacade  // Component 层：+ Add<T>  + 内嵌 Container（可自由定位或带布局策略）
│   ├─ Panel / Card / Button / TextInput / ScrollArea / Tabs / Dialog / Popover / ...
└─ LeafFacade       // Leaf 层：编译期没有 Add（Label / TextBlock / Icon / Tag / Badge / Separator / ...）
```

- `ComponentFacade::Add<T>` 返回 `T&`，内部把子项挂到**内嵌 Container**（`ContainerKind::Free`）上；
  该 Container 由 App 的 `containers_` 持有，facade 只留裸指针（避免 `unique_ptr<Container>` 的
  不完整类型析构问题，也符合“父子关系单一入口”）。
- 内嵌容器在父布局把 bounds 写进 facade 之后立刻递归 Arrange（`WidgetFacade::ArrangeInner`），
  所以“先定框、再排内”与容器的“先排流式、后解锚点”是同一条时序。
- `LeafFacade` 是**能力声明**：把类从 `WidgetFacade` 改成 `LeafFacade` 不会删除任何 API，
  但一旦有人给基类加 `Add` 也只会加在 `ComponentFacade` 上，Leaf 自然编译失败。

## 3. Flexbox（v7）

`detail::DistributeFlexMainAxis` 的分步：

1. `grow == 0` 且无 `min/max`：自然尺寸进 `fixedSpace`。
2. `grow == 0` 但有 `min/max`：自然尺寸裁剪到 `[min,max]` 后进 `fixedSpace`（契约 §3.1 第二条）。
3. `remaining = innerExtent − fixedSpace`（含 gap）。
4. 按 `grow` 权重分给 `grow > 0` 的项 → `initial_i`。
5. 裁剪 `clamp(initial_i, min, max)`；被裁剪项的差额 `Σ(initial−clamped)` 回流，**第二轮**只分给
   未被裁剪的项；第二轮再裁剪后**不再回流**（“最多两轮”，避免迭代发散）。
6. `remaining < 0`：拉伸项按 `minWidth`（没有则 1px 可辨尺寸），Debug warning。

向后兼容：未设 `min/max` 时 `initial == clamped`，第二轮差额为 0，结果与 v6 逐字一致
（`ui_layout_grow_test` 的 7 条断言即回归门禁）。

`idealWidth/idealHeight`：`Unset` = 按 Measure；写数字时作为 grow==0 项的**首选尺寸**
（等价于 `preferredWidth`，但优先级低于显式 `width`）。

尺寸取值优先级（`ChildMeasureWidth/Height`，契约 §2.5）：
**显式 `width`/`height`（R62 一等尺寸）> `ideal` > `preferred` > 内容测量**。
漏掉第一档会出问题：`.width = 120` 的 `Tag` 会按内容宽（~46）参与 Flow 折行，行数算错。
同理，`min/max` 是**协商约束**，对"撑满列宽"的容器/控件同样生效（`ColumnLayout` 交叉轴、
`ColumnLayout` 测量宽度都会先夹紧再量高），否则 Flow/Grid 会"宽 500 却按 964 折行"。

## 4. Flow

`FlowLayout::Arrange`：

1. 剥离锚定子项（§7），只对剩下的流式项折行。
2. `x` 游标从 `padding` 起，`x + childWidth > available − padding` 换行（`y += rowHeight + gapY`）。
3. 每行先量各子项（`ChildMeasureWidth/Height`），行高 = 该行最大子项高。
4. `crossAlign` 修正行内子项的 `y`（Start/Center/End/Stretch）。
5. `mainAlign` 修正**未排满行**的整体 `x` 偏移（Start/Center/End）。
6. 返回 `Σ行高 + (行数−1)×gapY + 2×padding`；Arrange 用**实际宽度**重算，覆盖 Measure 的理想值
   （契约 §3.2.3；Measure 只用假想宽 W 给父级一个参考高）。

## 5. Grid

- `GridTrack{Fixed(px) / Fr(k) / Auto() / MinContent() / MaxContent()}`。
- `GridSpan{start,end}`（**1-based、左闭右开**）；`= 1` 等价 `{1,2}`；`= {2,4}` 跨两格。
- 子项没写 `gridColumn/gridRow` → 自动排布：按 Add 顺序从左上往右下扫第一个能放下的空位。
- 两阶段测量：
  1. 内容轨道（Auto/MinContent/MaxContent）：取该轨道上子项的最大内容尺寸；
     跨轨道子项**按占用轨道等分**计入（规则写死在这里，契约允许自定但要求文档化）。
  2. `frRemaining = 可用尺寸 − Fixed − 内容轨道 − gap`，按 `Fr` 比例分配；
     `frRemaining < 0` → Fr 轨道 0 + Debug warning。Fr 结果再按子项 `min/max` 裁剪一次、差额回流。
- Arrange 用实际可用尺寸**重算两阶段**（契约 §3.3.3），再按网格线坐标放子项。
- Grid 自身被 `MinContent/MaxContent` 询问时递归问最内层子项；空 Grid 返回 `2×padding`。
- **排布解算只有一份**：`detail::ResolveGridPlacements(columnSpans, rowSpans, columnCount, rowCount)`
  （显式项先占位 → 按 Add 序找第一个空位 → 满则压最后一格），Measure（`PreferredWidth/Height`）
  与 Arrange 必须共用。**踩过的坑**：两边各写一套、测量那套用"只自增不回绕"的游标，
  `rows={Auto,Auto}` + 3 个自动子项时 `rowHeights[2]` 越界（Debug 断言 `vector subscript out of
  range`，Release 静默踩内存——所以只跑 Release 是发现不了的）。
- 轨道列表为空时由 `detail::NormalizeGridTracks` 补隐式轨道：列 `Fr(1)`、行 `Auto()`
  （`Add<ui::Grid>({})` 不会去索引空的 `spec.columns/rows`）。

## 6. Anchors

### 6.1 类型

```cpp
namespace ui::anchors {
    inline constexpr ParentAnchorSentinel parent;   // 父哨兵：不能隐式转组件指针
    inline constexpr AnchorUnsetTag      unset;     // 解绑
}
```

- 整体落在 `::ui::anchors`（facade 层命名空间；组件层是 `::fusion::ui`）。
- 左值 `node.anchors.left` 是 `AnchorLine`（可写）；右值 `other.anchors.left` 通过
  `operator AnchorSource()` 给出**这个节点自己的那条边**（`+/-` 可带偏移）。
  注意不能实现成"读对方绑到了谁"——`btn.anchors.left = root.anchors.left + 10` 里
  `root.anchors.left` 指的是 root 的左边缘。
- 由此 `AnchorLine` 需要知道"我是谁"：`Set::Attach(owner)` 在宿主构造时把 owner 写进
  七条锚线（`WidgetFacade` 的构造函数里调用）。
- `AnchorLine` 的**拷贝赋值**被显式定义为"绑定到对方那条边"：
  `a.anchors.baseline = b.anchors.baseline` 走的是用户提供的 `operator=(const AnchorLine&)`，
  否则编译器会优先选隐式拷贝赋值，把槽指针拷过去（看起来成功、其实没建边）。
- `fill` / `centerIn` 的右值是 `AnchorNodeRef`（只能从 `WidgetFacade&` / `Container&` /
  `ParentAnchorSentinel` 构造），所以 `fill = root.anchors.left`（`AnchorSource`）**编译失败**，
  `Panel* p = anchors::parent` 也编译失败。
- 别名：`hCenter` = `horizontalCenter`、`vCenter` = `verticalCenter`（契约里两种写法都出现）。
- **容器也有 `anchors`**（`root.anchors.left` 要能写）：容器只作**锚定目标**被读边，
  自身由父策略布局，不参与 `SplitAnchoredChildren`。实现是"懒分配的 `Set` + 引用成员"
  （`ui::anchors::Set& anchors`），因为 MSVC 在导出模块时对"类体内实例化嵌套命名空间的
  成员类型"会报 C2079——引用成员的声明不要求完整类型，绕开该限制。

### 6.2 依赖图

- 注册阶段（`AnchorLine::operator=`）把绑定写进目标的 `AnchorBinding`，并登记**依赖边**
  （`target → owner`）；`fill` 展开 4 条、`centerIn` 展开 2 条，**求解期不再展开**。
- 解绑（`= unset`）或目标销毁（`OnHostDestroyed`）时把绑定清空 → 边随之消失（不残留）。
- 每次容器 Arrange：
  1. 收集本轮锚定子项的边，`Kahn` 拓扑排序（O(V+E)），队列空但仍有未出队节点 ⇒ 剩余节点构成环；
  2. 环内节点**全部 unset** 绑定，本轮按流式参与布局（Debug/Release 同语义，不崩）；
     完整环路径（`A → B → C → A`）由 `Container::ValidateAnchors()` 报出：
     Debug 直接 `throw std::runtime_error`、Release 返回违规列表（不抛）；
  3. 按拓扑序求解：目标先解、依赖者后解；目标已销毁 → 跳过并 unset；
  4. 求解结果写 `PlaceChild`（`SetLayoutManagedBounds`）；NaN/Inf **逐轴**兜底成当前几何
     （一个坏偏移不吞掉另一条正确锚边）。

### 6.3 融合与 Z 序

每个策略 Arrange 统一三步：`SplitAnchored()`（剥离）→ 排流式 → `SolveAnchored()`（后解锚点）。
锚定节点的 `zIndex` 抬到流式节点之上（同组内按 Add 顺序，后加入者更高）。

### 6.4 过约束

| 冲突 | 处理 |
|---|---|
| 显式 `width` + `left/right` 对拉 | `width` 优先，忽略对拉 + warning |
| `fill` + 显式 `width/height` | Debug error（`aver::verify` 失败） |
| `centerIn` + 水平/垂直锚线 | `centerIn` 优先 + Debug error |
| 显式 `width` + `min/max` | 裁剪到区间 + warning |
| 单侧锚定 | 用 Measure 自然尺寸 |
| 左右/上下对拉、无显式尺寸 | 拉伸 |

## 7. 复杂度记账

| 步骤 | 复杂度 |
|---|---|
| 拓扑排序（Kahn） | O(V+E)，V=本轮锚定节点数，E=展开后的边数（fill=4、centerIn=2） |
| 环检测 | 与拓扑排序同一次扫描（Kahn 未出队集合），不再单跑一遍 |
| Flow 折行 | O(n) 单遍 + 每行一次对齐修正 |
| Grid | O(n·跨格数) 测量 + O(轨道数) 分配 |
| Flex | O(n) + 两轮裁剪 |

禁止项由代码结构保证：没有“while 扫到无变化”的循环；边只在 `operator=` / 解绑时增删。

## 8. 第二阶段预留（Layout Protocol）

- 容器（`Container`）只做：容纳子项、生命周期、`policy_->Arrange` 调度。
- 布局算法全部是 `LayoutPolicy` 的实现（Row/Column/Scroll/Overlay/Flow/Grid），**不硬编码在容器里**。
- 策略能拿到：`ContentClipRect()`、流式子项 span、每个子项的 Measure 结果；
  能返回：内容高度/宽度与每个子项的放置 Rect。
- 本阶段**不**暴露用户自定义策略 API（`Container` 构造函数仍是 App 内部使用），
  第二阶段把 `MakeLayoutPolicy` 换成可注入即可，零侵入。

## 9. 验收映射

| 契约 | 落地位置 | 证据 |
|---|---|---|
| §4.1 主场景 | `src/tests/layout_v7_test.cpp` `SceneMain` | `layout_v7.txt` |
| §4.2 架构层 | 同上 `SceneArch`（Panel/Button/TextInput 能 Add；TextBlock 编译期不能） | 同上 |
| §4.3 Flex 专项 A–F | 同上 `SceneFlex` | 同上 |
| §4.4 Flow 专项 A–D | 同上 `SceneFlow` | 同上 |
| §4.5 Grid 专项 A–E | 同上 `SceneGrid` | 同上 |
| §4.6 Anchors 10 项 | 同上 `SceneAnchors` | 同上 |
| §4.7 依赖图 5 项 | 同上 `SceneGraph`（含 5000 节点长链计时） | 同上 |
| §4.8 边界 4 项 | 同上 `SceneEdge` | 同上 |

编译期反例（`label.Add<...>()`、`fill = anchors.left`、`Panel* = anchors::parent`）用
`src/tests/layout_v7_negative.cpp`（**不参与构建**）+ `tools/negative_compile.py` 证明：
脚本按契约原文逐条编译，期望每条都失败、且失败原因命中预期错误码。
