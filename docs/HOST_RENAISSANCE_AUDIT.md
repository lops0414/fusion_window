# HOST_RENAISSANCE_DRAFT 审计（HEAD `98670b6`）

> 审计对象：`docs/HOST_RENAISSANCE_DRAFT.md`（1009 行，当前未被 git 跟踪）。
> 审计方式：只读源码/文档；未改任何源码，未跑构建或测试。
> 文中 `artifacts/...` 引用的是仓库里**既有**的证据文件，不是本次重跑结果。
> 判定口径：`符合` = 代码现状与初稿断言一致；`部分` = 方向存在但范围/机制不符；`不符` = 代码里不是这样；`未验证` = 仓库内没有可核对的代码或证据，不猜。
>
> 核对结果：45 行断言中 **符合 6 / 部分 12 / 不符 23 / 未验证 4**。

---

## 一、八个必答问题（直接结论）

### 1. 宿主是否仍认识“卡片”？

是，而且在 **host 层**，不只是 gallery 层。

- `include/ui/core/host.hpp:3337-3338`：`CardSurface* leftCard_` / `rightCard_` 是 `UiHost` 成员。
- `include/ui/core/host.hpp:2653`：`ArrangeCard(...)` 仍在；`host.hpp:2734` `TryApplyFastSizeLayout(...)` 也仍在。
- `include/ui/core/host.hpp:2823`：`Arrange()` 第一句就是 `if (!leftCard_ || !rightCard_) return;`——**没有两张卡，宿主不布局**。
- 卡片几何写死在 `host.hpp:2827-2840`：`gap=24`、`inset=24`、双栏阈值 `420`、`kCardWidth=344`（`include/ui/components/data/common.hpp:13`）。
- 宿主还有卡片专用输入旁路：`cardScrollTarget` / `cardAtPoint`（`host.hpp:175-199`）、卡片 hover 状态 `hoveredCard_`（`host.hpp:204-228`、`3321-3323`）、卡片滚轮兜底（`host.hpp:452-459`）。
- gallery 自己也有同名字段：`include/gallery/gallery_scene.hpp:2395-2396`，并在 `gallery_scene.hpp:1570-1576` 调 `SetCardSurfaces/SetContentLayout/SetCardLayout`。
- `App` 的内置 `ShadowHost` 也主动建两张卡：`include/ui/api/app.hpp:306-318`，且注释明确“两张卡片都必须存在”（`app.hpp:203-204`）。

**结论：卡片不是 gallery 遗留，是当前宿主布局/滚动/裁剪/输入的共同前提。**

### 2. `ScrollArea` 是否仍是独立类型？`overflow` 是否已存在于 `Container`？`ScrollBar::Bind` 与 `ScrollArea` 的关系？

- `ScrollArea` 仍是独立类型，而且有**两份**：
  - 组件本体 `fusion::ui::detail::ScrollArea`，`include/ui/components/data/scroll_area.hpp:18`；
  - 公开 facade `ui::ScrollArea`，`include/ui/api/facades.hpp:526`。
- `host.hpp` 还保留别名 `using ScrollArea = detail::ScrollArea;` 与 `using CardSurface = detail::ScrollArea;`（`host.hpp:651`、`2349-2350`）。
- `Container` **没有** `Overflow` 能力：全仓没有 `enum class Overflow`，`api/layout.hpp` 的 `Container` 只有 `scrollOffset` 属性（`include/ui/api/layout.hpp:202-204`），且只有 `ScrollView` 有 `scrollRaw_`；其它 kind 写 `scrollOffset` 是 no-op（`include/ui/api/app.hpp:1461-1468`）。
- `ScrollBar::Bind` 的关系：`detail::ScrollBar`（别名 `UnifiedScrollBar`，`include/ui/components/data/scroll_bar.hpp:70`、`534`）只认 `ScrollableContent` 接口（`scroll_bar.hpp:53-66`、`87-91`）；`detail::ScrollArea` 继承 `ScrollableContent` 并在构造时 `scrollbar_.Bind(this)`（`scroll_area.hpp:18`、`35`）。所以条**不知道** `ScrollArea` 类型，但 `ScrollArea` 是它当前的宿主之一。
- `ScrollBarLane` 已存在（`include/ui/components/data/scroll_lane.hpp:55`），但全仓只有 `src/scrollbar_controls_test.cpp:1531-1534` 使用；demo/gallery 都没有建 lane。

### 3. `componentClipOwners_` 是否仍每帧 O(N) 重建？当前裁剪怎么算？

- 映射表还在：`componentClipOwners_` 定义在 `host.hpp:1197`，值类型是 `CardSurface*`（即只能是 `ScrollArea`）。
- **不是每帧无条件重建**：`host.hpp:565-568` 只在 `clipOwnersDirty_` 或 `NeedsRenderOrderRefresh(host)` 为真时调 `RefreshComponentClipOwners`。初稿的“每帧 O(N) 重建”在当前 HEAD 上不准确。
- 但仍有每帧 O(N) 扫描：`NeedsRenderOrderRefresh` 对全部 `components_` 数可见数（`host.hpp:608-631`），`Render()` 每帧都会问它。
- 裁剪归属算法：`RefreshComponentClipOwners` 先 `AssignClipOwners(leftLayoutOrder_, leftCard_)`、`AssignClipOwners(rightLayoutOrder_, rightCard_)`，再遍历所有可见组件、`dynamic_cast<CardSurface*>(parent)`（`host.hpp:762-788`）。
- 绘制期：段/动态条目按 `ClipOwnerForComponent` 查表（`host.hpp:820-823`），`RenderEntryWithClip` 用 `clipOwner->ContentClipBounds()` 做 `PushAxisAlignedClip` 并按 DPI 取整（`host.hpp:825-885`）；静态段整段只推一次 clip，并把 clip 写进段 key（`host.hpp:1024-1031`、`1062-1066`）。
- 结论：**仍是“类型映射表 + ScrollArea 单裁剪框”模型**；初稿“每帧 O(N)”夸大了频率，但“O(N) 重建 + 类型绑定”这个病根成立。

### 4. 三条 Lane 现状：绘制顺序、命中顺序、Popup lane 特殊处理

- 当前是**四条** Lane，不是三条：`Lane { LeftCard, RightCard, Floating, Popup }`（`include/ui/core/scene_graph.hpp:1399-1404`）。**没有 `Lane::Default`**。
- Lane 主要只决定“进哪条布局序列”：`LaneOrder()` 返回 left/right/floating/popup 四条 vector（`scene_graph.hpp:1475-1487`、`1518-1521`）；`UiHost` 用 `LeftCard/RightCard` 两序做布局与裁剪（`host.hpp:2391-2394`、`764-765`）。
- **绘制顺序不是按 Lane 遍历**：
  1. `RenderEngine` 画 `sortedComponents_`（可见、非 popup、`HostLayer()==0`），按 `zIndex` 升序；带打开弹层的控件被强制排到最后（`host.hpp:790-810`）。
  2. 再画诊断 HUD（独立 pass，`host.hpp:2059-2061`、`2420-2482`）。
  3. 最后画 `IsPopupLayer()` 的组件，按 `PopupOrder` 升序（后开在上），画完调 `AcknowledgeCulledDraw()`（`host.hpp:2062-2097`）。
- **命中顺序**：先 `ResolveModalComponent`（打开的弹层/可外部捕获者），再 `hitIndex_.QueryTopHit`（四叉树 + `zIndex` 取最高，`host.hpp:3166-3171`、`scene_graph.hpp:952-1008`）；Lane 本身不参与命中。卡片壳 `z=0` 不进索引（`scene_graph.hpp:1060` 要求 `z>0`；`gallery_scene.hpp:1543/1553`、`app.hpp:308/314`），所以卡片滚动/滚轮由 host 旁路处理。
- Popup 特殊处理：`AddSceneComponent` 对 `Lane::Popup` 调 `SetPopupLayer(true)`（`host.hpp:1507-1509`）；`ZIndex()` 在打开态由全局打开序号派生（`ui_component.hpp:1400-1410`）；Popup 绕过 RenderEngine 直接 `Render`，再 `AcknowledgeCulledDraw` 清脏（`host.hpp:2092-2096`）。`AcknowledgeCulledDraw` 对不可缓存控件连 `cacheDirty_` 一起清（`ui_component.hpp:1712-1718`），这是 R48 静止零重绘能成立的一环。

### 5. 布局是否已是 policy-based？`core/layout.hpp` 与 `api/layout.hpp` 分工？

- 是“两套并存、由适配器桥接”：
  - `include/ui/core/layout.hpp:9-12` 定义 `LayoutBase::Arrange(items, bounds, dpi, scrollOffset)`；具体策略只有 `VerticalStackLayout`（`:15`）、`HorizontalStackLayout`（`:74`）、`AlignmentLayout`（`:127`）。**没有 `RowLayout` / `ColumnLayout` 这两个类名**。
  - `UiHost` 只持一个 `std::unique_ptr<LayoutBase> layout_`（`host.hpp:3301`），`ArrangeCard` 里调 `layout_->Arrange(...)`（`host.hpp:2680-2688`）。
  - `include/ui/api/layout.hpp` 是对用户的 facade 树：`Column/Row/ScrollView/Overlay` 四个 option 结构（`:46-71`）、`ContainerKind`（`:73`）、非 `UIComponent` 的 `class Container`（`:76`）。
  - facade 的布局是**硬编码分支**：`ArrangeInternal` 按 `kind_` switch（`app.hpp:1630-1656`），下面分别是 `ColumnArrange`（`app.hpp:1659`）、`RowArrange`（`app.hpp:1759`）、`ScrollArrange`（`app.hpp:1836`）、`OverlayArrange`（`app.hpp:1924`）。
  - 两边通过 `ContainerLayout` 适配：`app.hpp:186-199`，在 `App::ShadowHost::Build` 里 `SetRootLayout(std::make_unique<ContainerLayout>(root_))`（`app.hpp:326`）。
- 因此：core 是“宿主只认一个布局策略”的一半；api 是“用户容器树”的另一半，真正的 Column/Row 算法在 api 侧。初稿“换布局只换 `LayoutBase*`”只对 core 那一半成立。

### 6. 静态段归档 / `TakeArchivedSegment` / `renderCache_` 代数与“纯引擎”是否冲突？

不是逻辑上不可调和的冲突，但**与初稿的删除范围直接冲突**，而且初稿完全没提这套机制。

- `StaticSegment` 的 key 绑定 `CardSurface* clipOwner`、`recordedScroll`、`recordedClip`、每条目 `recordedCacheGenerations`（`host.hpp:679-694`）。
- 归档复用 `TakeArchivedSegment` 按 `RenderEntry{component, clipOwner}` 序列匹配，并校验当前 clip、缓存代数（`host.hpp:1089-1116`）。
- 段重建/复用判定用 `SegmentCacheGenerationsMatch`（`host.hpp:916-931`），代数来自 `UIComponent::RenderCacheGeneration()`（`ui_component.hpp:1755-1757`），在每次 `renderCache_->Close()` 后 `++`（`ui_component.hpp:2319-2325`）。这是 HEAD `98670b6` 刚加的“时钟回跳”修复。
- 这些事实意味着：删掉 `CardSurface`/`ScrollArea` 后，段 key 里的“裁剪者 + 滚动偏移”必须有新的通用抽象；否则要么编译不过（`clipOwner->ScrollOffset()` 只存在于 `ScrollArea`），要么语义退化成“整段永远重录/重放旧 clip”，直接打回 R27 和时钟回跳。
- 初稿 §7 只有一行“静态段滚动重放（内化到 Container） -60 行”（初稿 `653` 行），没有定义通用 clip/scroll 访问接口，也没有提归档代数。**这是初稿最大的设计空洞。**

### 7. 宿主当前还认识哪些具体控件/业务概念？（清单）

| 类别 | 具体内容 | 证据 |
|---|---|---|
| 具体控件别名 | `TextBlock/ExpandableNote/ScrollArea/CardSurface/Button/ImageFrame/ImageButton/Checkbox/RadioButton/Slider/ProgressBar/TextInput/ListBox/ChipStrip/ComboBox/ScrollBar/Knob` | `host.hpp:2347-2364` |
| 具体控件成员 | `preview_(ImageFrame)、statusText_(ExpandableNote)、progressBar_、singleInput_/multiInput_(TextInput)、listBox_、comboBox_、knob_、xyParentBadge_(TextBlock)` | `host.hpp:3340-3348` |
| TextInput/IME | 5 处 `dynamic_cast<detail::TextInput*>`；IME sink 绑定；TSF 状态同步/补授锁自定义消息 | `host.hpp:163/360/494/2930/2943/2952`、`49-57`、`1485`、`2946-2948` |
| 字体格式 | `titleFormat_/buttonFormat_/bodyFormat_/fieldFormat_/captionFormat_` 五个 `IDWriteTextFormat`，尺寸 20/13/13/13/12 | `host.hpp:3282-3286`、`2809-2813` |
| 诊断浮层 | 内置 `detail::DiagnosticsOverlay` 类、硬编码 470/16/100/12 等尺寸、HUD 文本布局缓存、诊断探针 API | `host.hpp:1216-1238`、`1440-1445`、`2420-2482`、`1743-1775` |
| 菜单 | `MenuBarHost` 抽象 + `SetMenuBar` + 宿主级 Alt/方向键路由 | `ui_component.hpp:262-273`、`host.hpp:1659`、`1986-1998` |
| 进度条演示 | `progressAnimation_` + `Render()` 里的三角波赋值 | `host.hpp:2000-2007`、`2037-2039`、`3329` |
| 卡片 | 两卡几何、`ArrangeCard`、快速尺寸布局、卡片滚轮/hover/滚动条命中 | `host.hpp:175-228`、`2653-2715`、`2822-2869` |
| 状态行 | `UpdateStatus` 直接写 `statusText_->body` | `host.hpp:3253-3257` |
| 业务回调 | `HostCallbacks{onGridChanged,onAimStyleChanged,onAimRadiusChanged,onResetCanvas}` 仅声明 | `ui_component.hpp:224-230`（全仓无调用点） |

补充：5 个字体格式里 `titleFormat_/buttonFormat_/bodyFormat_/fieldFormat_` 各只有“声明 + 初始化”两处引用，实际是死字段；`captionFormat_` 被诊断 HUD 使用（`host.hpp:2459-2464`）。9 个 demo 控件指针里 8 个是死声明，只有 `statusText_` 被 `UpdateStatus` 使用。

### 8. demo/gallery 当前依赖 host 的哪些私有行为？

| 依赖 | demo | gallery | 证据 |
|---|---|---|---|
| caption band（扩展帧 + 标题/菜单同带） | 是 | 否（普通窗口） | `src/demo.cpp:1554-1560`；`src/demo_scene.cpp:102-131`；gallery 配置只有 title/size（`src/gallery.cpp:1846-1849`） |
| 诊断浮层 | 是（`showDiagnostics=true`） | 是（`SetCacheDiagnostics(true)` + 自检读展开状态） | `demo.cpp:1566`；`gallery_scene.hpp:1577`；`gallery.cpp:1328-1366` |
| 左侧 Win32 原生面板 | 是（`PanelClass` + STATIC/BUTTON/COMBOBOX/TRACKBAR/PROGRESS） | 否 | `demo.cpp:798-819`、`1400`、`1418-1428` |
| host 两卡布局/视口 | 是（经 App 建卡，demo_scene 把 host 公式抄成 337.5/267.5） | 是（左 300 定宽 + 右铺满） | `app.hpp:203-204/306-318`；`demo_scene.cpp:95-97/141-143/161-163`；`gallery_scene.hpp:1570-1576` |
| MenuBar 宿主路由 | 是（场景里放 `ui::MenuBar`，host `SetMenuBar`） | 否（用 Popup lane 的 DropdownMenu） | `app.hpp:341-343`；`demo_scene.cpp:104-112`；`gallery_scene.hpp:1663-1672` |
| Popup lane / 打开序号 | 间接（ComboBox 内部弹层） | 是（主题菜单/Tooltip/弹层页） | `host.hpp:2062-2097`；`gallery_scene.hpp:1294-1340` |
| ScrollBar Lane | 否 | 否 | 全仓只有 `src/scrollbar_controls_test.cpp:1531-1534` 建 lane |

**演示一致性结论：demo 对 host 的依赖比 gallery 更深（caption band + 原生面板 + 菜单路由 + 两卡公式）；gallery 依赖两卡几何、诊断和 popup。**

---

## 二、断言核对表

### 2.1 病根与五法则

| 初稿断言 | 现状 | 证据 file:line | 说明 |
|---|---|---|---|
| 宿主认识“卡片”：`leftCard_/rightCard_/ArrangeCard()` | 符合 | `include/ui/core/host.hpp:3337-3338`、`2653`、`2823` | 在 host 层；没有两卡 `Arrange()` 直接返回，且输入/裁剪都走卡片旁路 |
| 把能力固化成类型：`ScrollArea`/`CardSurface` | 符合 | `components/data/scroll_area.hpp:18`、`api/facades.hpp:526`、`host.hpp:651` | 组件本体 + 公开 facade 两份，host 还保留两个别名 |
| 裁剪靠 `componentClipOwners_` 每帧 O(N) 重建 | 部分 | `host.hpp:565-568`、`608-631`、`762-788`、`1197` | 表还在且值类型只能是 `CardSurface*`；但重建是条件触发，非每帧；每帧仍有 O(N) 可见性扫描 |
| 法则 1：UiHost 只认识 `UIComponent/Container/Overflow/Lane{Default,Floating,Popup}` | 不符 | `host.hpp:2347-2364`、`3282-3286`、`3337-3348` | 没有 `Overflow` 枚举、没有 `Lane::Default`，且认识大量具体控件/字体/诊断/菜单概念 |
| 法则 2：布局是策略，`LayoutBase/RowLayout/ColumnLayout`，宿主只 `layout_->Arrange` | 部分 | `core/layout.hpp:9-185`、`host.hpp:3301`、`app.hpp:1630-1960` | `LayoutBase` 只有 Vertical/Horizontal/Alignment 三种，无 `RowLayout/ColumnLayout`；facade 的 Column/Row 是硬编码分支 |
| 法则 3：滚动是能力；每个 Container 都有 `overflowX/Y` | 不符 | `api/layout.hpp:202-204`、`app.hpp:1461-1468` | 没有 `Overflow` 枚举/属性；只有 `ScrollView` 有 `scrollRaw_`，其余 kind 写 `scrollOffset` 是 no-op |
| 没有 `ScrollArea` 类型 | 不符 | `scroll_area.hpp:18`、`facades.hpp:526`、`host.hpp:651/2349-2350` | 组件与公开 facade 都存在，host/gallery/测试都在用 |
| 法则 4：裁剪由 `Parent()` 链推导，O(depth)，不再有映射表 | 不符 | `host.hpp:762-823`、`app.hpp:1741/1823/1910/1938`、`host.hpp:2668` | 仍是映射表；且 `Parent()` 被布局改写成“裁剪者”而非真实父节点（见 §三 H1） |
| 法则 5：三条 Lane `Default/Floating/Popup` | 不符 | `scene_graph.hpp:1399-1404` | 实际四条 `LeftCard/RightCard/Floating/Popup`，无 `Default` |
| Floating 不参与布局、不被裁剪 | 部分 | `scene_graph.hpp:1475-1487`、`host.hpp:762-788` | 事实上顶层 Floating 不进卡片布局序、也不被裁；但这是“没进 left/right 序”的副作用，映射表的 `parent` 分支并不看 lane |
| Popup 有打开序号、模态捕获、永远最后画 | 符合 | `ui_component.hpp:1400-1438`、`host.hpp:2062-2097`、`3166-3171` | 绘制在诊断之后、按打开序号排序；模态先于 `Pick` 路由 |
| Container 是抽象基类，Row/Column/View 是具体实现 | 不符 | `api/layout.hpp:73-76`、`app.hpp:1459-1469` | `ui::Container` 是 facade 值类型、不继承 `UIComponent`；没有 `View`（也没有 `Box`） |
| 换布局 = 换 `LayoutBase*`，不改宿主一行 | 部分 | `host.hpp:2680-2688`、`2822-2840` | 卡片内容布局可换；卡片几何、双卡结构、裁剪/滚动/输入仍在 host 写死 |
| 宿主 = 树 + 布局策略 + 渲染队列 + 命中索引 + 事件路由 | 部分 | `host.hpp:3290-3311` | 有扁平组件表、单 `layout_`、渲染引擎、四叉树、事件派发；没有组件树（树在 facade 的 `Container` 里） |

### 2.2 骨架、API、删除契约

| 初稿断言 | 现状 | 证据 file:line | 说明 |
|---|---|---|---|
| UiHost 成员 `root_/sceneGraph_/hitIndex_/layout_` | 部分 | `host.hpp:3297/3301/3307` | `sceneGraph_/hitIndex_/layout_` 有；没有 `root_`，场景是 `components_` 扁平表 |
| `App::Root(...)` 由用户决定场景根 | 部分 | `api/layout.hpp:76-145`、`app.hpp:403`、`1023-1033` | 返回 facade `Container&`，但实际签名是 `Root(Column options)`，根只能是 `Column`，不是初稿的任意 `Root(T::Options)` |
| `App::Add<T>(Lane, opts)` | 不符 | `app.hpp:357-360`、`host.hpp:1502` | 宿主层 `AddSceneComponent(id, component, lane, focusable)` 存在（`host.hpp:1502`），但 `App` 没有 `Add<T>(Lane, opts)`；lane 在 `App::Build` 按 `popupLane/floatingLane` 标志决定 |
| `UiHost::Arrange()` 三层递归（Default/Floating/Popup） | 不符 | `host.hpp:2822-2887` | 只有两卡 + `layout_->Arrange` + 命中索引；Floating/Popup 不参与递归布局 |
| `Render()` 调三次 `RenderLane(Default/Floating/Popup)` | 不符 | `host.hpp:2057-2097` | 没有 `RenderLane`；是 z 排序列表 → 诊断 pass → Popup 循环 |
| `ClipOwnerForComponent` 沿 `Parent()` 走 | 不符 | `host.hpp:820-823` | 直接查 `componentClipOwners_` 哈希表 |
| 1000 控件从 100μs 降到 5μs（快 20 倍） | 未验证 | 初稿 `487` 行 | 仓库内没有该基准；且现状不是每帧重建，前提数字无法对照 |
| 删 `host.hpp` 卡片成员/API/函数（-800） | 不符 | `host.hpp:1676-1705`、`2653`、`2734`、`3337-3338` | 全部仍在 |
| 删 5 个字体格式（-50） | 部分 | `host.hpp:3282-3286`、`2809-2813`、`2459-2464` | 5 个都在；4 个是死字段，`captionFormat_` 仍被诊断 HUD 使用，不能整删 |
| 删 9 个 demo 控件指针（-30） | 部分 | `host.hpp:3340-3348` | 9 个都在；8 个是死声明，`statusText_` 仍被 `UpdateStatus` 使用（`3253-3257`） |
| 删 `HostCallbacks` demo 回调（-5） | 部分 | `ui_component.hpp:224-230` | 字段存在但全仓无调用点，删除安全；位置不在 `host.hpp`（初稿写错文件） |
| 删 `EventDispatcher` 卡片分支（-120） | 不符 | `host.hpp:175-228`、`340-459` | 分支仍在，且承担滚轮/hover/滚动条命中 |
| 删 `componentClipOwners_`（-65） | 不符 | `host.hpp:1197` | 表仍在并被段/动态绘制共同使用 |
| 重写 `Arrange/ArrangeRecursive`（-120） | 不符 | `host.hpp:2822` | 仍是 `Arrange()` + `ArrangeCard()`；不存在 `ArrangeRecursive` |
| 静态段滚动重放内化到 Container（-60） | 不符 | `host.hpp:679-694`、`1089-1116` | 仍在 RenderEngine；且初稿未处理段 key/归档代数 |
| 删 `ui/components/scroll_area.hpp` 整个类（-200） | 不符 | `components/data/scroll_area.hpp:18`、`facades.hpp:526` | 实际路径是 `data/scroll_area.hpp`（初稿路径已过时）；组件 + facade 两份 |
| 删 `scene_graph` 的 `LeftCard/RightCard` Lane（-25） | 不符 | `scene_graph.hpp:1399-1404` | 两条 lane 仍在，且是布局序/裁剪归属的来源 |
| 新增 `ui/components/view.hpp`，定义 `class View : public Container` | 不符 | 全仓无 `class View`/`box.hpp` | 未实现；且裸文件放 `components/` 根违反 R54（`AGENTS.md:762` 起） |
| 8.1 `host.hpp` 不得出现旧字符串 | 不符 | `host.hpp:651/2349-2350/2653/2822` 等 | `ScrollArea/CardSurface/ArrangeCard/TryApplyFastSizeLayout/leftCard_/rightCard_` 全在 |
| 8.2 `host.hpp` 必须保留 `Lane::Default/RenderLane/ArrangeTopLevel` | 不符 | `scene_graph.hpp:1399-1404`、`host.hpp` 全文 | 这三个符号当前都不存在，“必须保留”无从谈起 |
| 8.7 `ScrollArea` 字符串在代码库彻底消失 | 不符 | `scroll_area.hpp`、`facades.hpp:526`、`host.hpp`、`gallery_scene.hpp`、`src/*_test.cpp` | 多处引用 |
| 净减 1115 行 | 未验证 | 初稿 `642-664` 行 | 是估算表，不是实测 diff；且没有算入新增的通用 clip/scroll 抽象 |

### 2.3 “原 demo 完美运行”承诺

| 初稿断言 | 现状 | 证据 file:line | 说明 |
|---|---|---|---|
| demo/gallery 旧写法是 `app.Add<ScrollArea>()` + `app.SetCardSurfaces(&left,&right)` | 不符 | `src/demo_scene.cpp:97-146`、`gallery_scene.hpp:1570-1576` | `App` 没有 `SetCardSurfaces`；demo 已迁到 facade 的 `Row/ScrollView`，gallery 调的是 `host_.SetCardSurfaces` |
| demo 约 200 行、约 30 行需改 | 未验证 | `src/demo_scene.cpp`（307 行） | 旧代码不在仓库里，无法对照；demo 已迁移过一轮 |
| 行为/视觉/性能完全一致，逐像素 0 | 未验证 | 初稿 `869-923` 行 | 没有“旧代码 vs 新代码”的可执行基线；R33 只承诺了 M1 相对 v1 的像素一致，不等于初稿方案 |
| demo 依赖 caption band | 符合 | `demo.cpp:1554-1560`、`demo_scene.cpp:102-131` | 扩展帧 + 28 逻辑像素带 + 绝对 bounds 的菜单/标题 |
| demo/gallery 依赖诊断浮层 | 符合 | `demo.cpp:1566`、`gallery_scene.hpp:1577`、`gallery.cpp:1328-1366` | 两边都读/用 host 的诊断 API |
| demo 依赖左侧 Win32 原生面板 | 符合 | `demo.cpp:798-819`、`1400`、`1418-1428` | host 视口从 panel 右侧开始 |
| demo/gallery 依赖 ScrollBar Lane | 不符 | 仅 `src/scrollbar_controls_test.cpp:1531-1534` | 两者都没建 lane；条还在 `ScrollArea` 内容层 |
| demo 依赖菜单宿主路由 | 部分 | `app.hpp:341-343`、`host.hpp:1659/1986-1998`、`demo_scene.cpp:104-112` | demo 用 `ui::MenuBar` 走宿主；gallery 用 Popup lane 的 DropdownMenu，不走宿主菜单 |
| 11 种场景全部用户原语表达、零框架改动 | 部分 | `api/layout.hpp:46-94`、`host.hpp:2822-2869` | Row/Column/ScrollView/Overlay 已能表达多数布局；两卡壳、诊断、Popup 顺序、滚动裁剪仍需 host |

---

## 三、初稿没提到的隐性问题（12 条）

**H1〔裁剪/布局〕`Parent()` 不是树，单裁剪者模型也不支持嵌套。**
`UIComponent::Parent()` 只是一个裸指针（`ui_component.hpp:1368-1370`），布局时被写成“裁剪容器”：`host.hpp:2668` 写 `item->parent = card`，`app.hpp:1741/1823/1910/1938` 写 `component->parent = clipOwner`。facade 的 `Container` 根本不是 `UIComponent`（`api/layout.hpp:76`），所以 host 手里**没有真实父子树**。初稿法则 4 的“沿 parent 走找最近 overflow”在当前数据结构上无法实现；就算实现了，映射表/`RenderEntry` 也只存一个 `clipOwner`（`host.hpp:655`、`863-869`），嵌套 ScrollView 的外层 clip 会丢。初稿场景 5“内外两层各滚各的”没有对应实现路径。

**H2〔命中索引〕两张卡片 `z=0`，被排除在命中索引之外。**
`IsHittable` 要求 `ZIndex() > 0`（`scene_graph.hpp:1060`），而两张卡都设 `zIndex=0`（`gallery_scene.hpp:1543/1553`、`app.hpp:308/314`），所以卡的滚动条命中/滚轮只能靠 host 的 `cardScrollTarget/cardAtPoint` 旁路（`host.hpp:175-199`、`452-459`）。App 场景的 ScrollView 容器则是 `z=1`、子控件 `z=2`（`app.hpp:347`），能进命中索引；这跟卡片的 `z=0` 是两套语义。初稿把 `ScrollArea` 换成“任意 Container + overflow”后，滚动容器必须自己进命中索引，且与内部控件的 z 关系、滚轮冒泡顺序都要重新定义；否则滚动要么被内容控件截走，要么完全失效。

**H3〔输入捕获〕滚动条拖动捕获寄生在卡片旁路里。**
host 的左键 `captured_` 是单指针（`host.hpp:3325`），另有 3 槽 `pointerDrags_`（`3327`）。卡片滚动条按下走 `cardScrollTarget` → `cardTarget->OnPointerDown`（`host.hpp:340-350`），`ScrollArea` 内部再 `CapturePointer`（`scroll_area.hpp:162-166`），命中前还要让诊断浮层优先吃掉右上角点击（`host.hpp:178-181`）。卡片一删，这条“host 分流 + 控件内捕获 + 诊断优先”的链要整体重做；`hoveredCard_`（`host.hpp:3321-3323`）同理。

**H4〔缓存/动画〕静态段与 `renderCache_` 代数把 host 和具体控件绑在一起。**
段 key 是 `CardSurface*`，段里还记 `recordedScroll`/`recordedClip`/`recordedCacheGenerations`（`host.hpp:679-694`）；归档匹配和重建判定都依赖它们（`host.hpp:916-931`、`1089-1116`）。HEAD `98670b6` 刚把 `RenderCacheGeneration()` 加进 key（`ui_component.hpp:1755-1757`），说明这条机制还在**加强**，不是待删的遗留。初稿的“纯引擎”若不同步定义通用 clip/scroll 接口，会先打断时钟修复。

**H5〔主题〕主题失效路径与裁剪表/段归档强耦合。**
`InvalidateStaticCaches()` 同时清 `staticSegments_`、`archivedSegments_`、`componentClipOwners_`，并置 `clipOwnersDirty_`（`host.hpp:638-647`）；段重建还比较“当前 clip vs 录制 clip”（`host.hpp:955-963`、`1095-1104`）。Container 子树主题还会 `ClearRenderCache()`（`app.hpp:1489-1514`），即递增代数。初稿没有提这条路径；改裁剪归属算法若漏掉主题清账，R27 的 20 次主题切换回归会直接红。

**H6〔动画/多窗口〕`AnimationRuntime` 是进程级单例，`Bind` 会清空所有宿主状态。**
`host.hpp:1418-1419` 每个宿主构造都 `AnimationRuntime::Instance().Bind(&animationSystem_)`；`animation_backend.hpp:687-720` 的 `Bind` 会 `tracks_.clear()`、`active_=0`、逐槽换代并作废旧句柄。也就是说同进程第二个宿主一构造，第一个宿主的动画全部失效。初稿的“纯引擎 + 任意 Lane”没有处理这个全局依赖，R31（多 App/多窗口）会先坏。

**H7〔Lane/Layer〕Lane 与 Layer 是两套正交机制，初稿只覆盖 Lane，且 Popup 绘制少了 HostLayer 过滤。**
普通绘制列表用 `HostLayer()==0` 过滤（`host.hpp:613-617`、`797`），非 0 层由 `LayerHost` 画（`app.hpp:241-256`、`include/ui/core/layer.hpp`）；但 Popup lane 的绘制循环只查 `IsPopupLayer()`，没有 `HostLayer()` 判断（`host.hpp:2069-2072`）。也就是说，一个 Popup lane 组件被运行期迁到 layer>0 后仍会被主层 `Render()` 画一遍（R9 允许 `widget.layer` 运行期改）。初稿只讨论三条 lane，完全没有提 R9 的 Layer/DComp/逐层预算。

**H8〔多窗口/测试〕诊断 HUD 用函数静态缓存，跨宿主共享文本与刷新节流。**
`RenderCacheDiagnostics` 的 `cachedSummary/cachedDetail/cachedRebuilds/cachedRendered/lastRefresh` 都是函数静态（`host.hpp:2432-2436`）；每个宿主的 `diagnosticsLayout_` 是成员（`3373-3374`），但“上次文本 + 上次刷新时间”是进程级的。多宿主同时开 HUD 时，后刷新的窗口会覆盖前者，另一个窗口最多显示 150ms 前的文本（`host.hpp:2441-2442`）。另有 `HostInputTraceStream`/`TraceStream` 的函数静态 `ofstream`（`host.hpp:31-39`、`2533-2543`）。初稿要求“宿主不认识诊断”，但没提这些静态状态怎么收口。

**H9〔布局/视口〕App 的唯一内容视口就是右卡；根 Container 自己没有视口/裁剪/滚动。**
`ShadowHost::Build` 建左右两卡后 `SetContentLayout(true, 0.0f)`（`app.hpp:318-323`），`ContainerLayout::Arrange` 把根容器直接排进 `rightCard_` 的 bounds（`app.hpp:186-199`、`host.hpp:2680`）。facade 的 `Container` 只在 `ScrollView` 分支持有内部 `ScrollArea`（`app.hpp:1962-1973`），根容器本身没有视口/裁剪/滚动。删掉卡片后，“根容器铺满哪里、由谁裁、滚动条挂哪”在初稿里没有答案；`UiHost::Arrange` 还会因为 `!leftCard_` 直接返回（`host.hpp:2823`）。

**H10〔测试兼容〕多个测试直接 `dynamic_cast`/实例化 `ScrollArea`。**
`src/ui_theme_window_test.cpp:229` 用 `dynamic_cast<const detail::ScrollArea*>` 取 `ContentClipBounds()` 验证主题裁剪；`src/scrollbar_controls_test.cpp:1478/1482/1518` 把 facade `ui::ScrollArea` 作为“五控件”之一，`:1588-1605` 还拿它当 gallery 滚动条的像素基准；`src/widgets_smoke.cpp:47` 也用 `ui::ScrollArea`。删类型不是改一处 include，而是这三条验收的参照物消失。

**H11〔规范/API〕删类型与现行硬规则/公开 API 冲突。**
R24 把 `ScrollArea` 列为必须 `ScrollBar::Bind` 的可滚动控件之一（`AGENTS.md:308` 起）；R39 要求控件条与 gallery 条像素一致（`AGENTS.md:564` 起）；`ui::ScrollArea` 是公开 facade（`facades.hpp:526`）。初稿的“ScrollArea 字符串彻底消失”必然要改规则、改测试参照、改公开 API，不是纯内部重构。另：初稿建议的 `ui/components/view.hpp` 裸文件路径违反 R54（`AGENTS.md:762` 起）。

**H12〔demo/回归〕demo 的 caption band、原生面板、菜单路由都是 host 私有行为。**
`demo.cpp:1554-1560` 扩展帧/28 逻辑像素带；`demo.cpp:798-819/1400` 建原生 Win32 控件面板；`demo.cpp:1418-1428` 把 host 视口从面板右侧开始；`demo_scene.cpp:102-131` 把菜单/标题绝对定位在 y=0 并设 `floatingLane`；`app.hpp:341-343` 通过 `dynamic_cast<MenuBarHost*>` 把菜单交给宿主。初稿 §9 只说“30 行迁移”，没有列这些依赖；R49 还规定 demo 左面板和三键不可消失。

---

## 四、若照初稿改，最可能坏的 10 个地方（按风险排序）

1. **静态段归档 / 时钟不跳变（最高风险）**：段 key 变成通用容器后，`recordedClip/recordedScroll/recordedCacheGenerations` 的语义必须重建；否则重放旧 clip/旧字形。现有证据：`host.hpp:679-694/916-931/1089-1116`，`ui_component.hpp:1755-1757`，`artifacts/selftest/clock_flip.txt`（`effective_verdict=PASS`，strict FAIL 仅因 59→00 进位时 3 位数字总宽 >60px，不是旧值回放）。
2. **R27 主题裁剪**：`InvalidateStaticCaches` 同时清 map/archive（`host.hpp:638-647`），段重建比较 clip（`955-963/1095-1104`）。改裁剪算法若漏掉主题清账，`artifacts/selftest/theme_clip_regression.txt`（20 次切换 `outOfViewportPixels=0`）和 `src/ui_theme_window_test.cpp:229` 会红。
3. **gallery 双卡几何/滚动/命中**：`UiHost::Arrange` 的 24/420/344 公式（`host.hpp:2827-2840`）和 `SetCardSurfaces/SetCardLayout/SetContentLayout`（`1676-1705`）是 gallery 全部几何的来源；`gallery_auto_release_final.txt` 记录 `card=24..671 viewport=26..669`、`split rightBorder=0` 等断言，删卡会成片失败。
4. **ScrollBar 唯一实现与像素对拍**：`ui_scrollbar_controls_test` 以 `ScrollArea` 作为 gallery 基准（`src/scrollbar_controls_test.cpp:1588-1605`），证据 `artifacts/selftest/scrollbar_single_source.txt`、`scrollbar_visual.txt`、`scrollbar_color.txt`；把条从 `ScrollArea` 内容层搬走会改变取色/裁剪/时序基准。
5. **滚轮/滚动条点击/拖拽捕获**：卡片 `z=0` 不进命中索引（`scene_graph.hpp:1060`），滚动完全依赖 host 旁路（`host.hpp:175-199/452-459`）和 `ScrollArea` 内捕获（`scroll_area.hpp:162-166`）；删卡后滚轮要么落到内容控件，要么完全不动。
6. **demo 的 caption band + 原生面板 + 菜单**：R49 是红线（`AGENTS.md:682` 起）；证据 `src/demo.cpp:798-819/1400/1418-1428/1554-1560`、`app.hpp:341-343`、`artifacts/selftest/demo_regress.txt`。把 host 改成纯引擎时，最容易先把 `hostViewport`/`overlayViewport` 和 `MenuBarHost` 路由弄丢。
7. **Popup lane 顺序与脏账本**：Popup 绕过 RenderEngine 直接画、画完 `AcknowledgeCulledDraw`（`host.hpp:2062-2097`）；顺序按全局 `PopupOrder`（`ui_component.hpp:1400-1438`）。改成“三 lane 统一渲染”会同时破坏“弹层压诊断”和 R48 静止零重绘（`artifacts/selftest/idle_redraw.txt`）。
8. **`AnimationRuntime` 单例下的多 App/多窗口**：`Bind` 清空全局 tracks（`animation_backend.hpp:687-720`）。初稿若新增第二宿主/第二窗口的 lane/布局测试，动画会互相踩；R31（`AGENTS.md`）和 R26 的 5000 并发动效验收会先暴露。
9. **嵌套滚动/单裁剪框**：映射表值只有一个 `CardSurface*`（`host.hpp:1197`），`RenderEntry` 只有一个 `clipOwner`（`655`）。初稿场景 5“内外两层各滚各的”在裁剪上只有内层生效；一旦内层越出外层，就会画出视口外像素（R27 同类事故）。
10. **API/测试面**：`ui::ScrollArea` 是公开 facade（`facades.hpp:526`），`ui_theme_window_test`/`scrollbar_controls_test`/`widgets_smoke` 都在用（`ui_theme_window_test.cpp:229`、`scrollbar_controls_test.cpp:1478/1518`、`widgets_smoke.cpp:47`）；同时初稿的 `View` 路径会撞 R54。删类型前必须先给出替代 API + 迁移这三条测试。

---

## 五、结论（≤10 行）

- **方向成立一半**：“宿主不该懂业务卡片/具体控件”是真的，但初稿把“卡片”当成可顺手删掉的遗留；实际上卡片同时是布局驱动（`host.hpp:2823`）、视口/裁剪来源（`762-788`）、滚动/输入旁路（`175-228/452-459`）。“删卡片”等于重写布局+滚动+裁剪+输入，不是清理。
- **病根 3 表述过时**：映射表不是每帧重建（`565-568`），但仍是类型绑定 + 条件 O(N) 重建；不能拿“100μs→5μs”当已证事实。
- **法则 5 写错模型**：当前是四条 lane、无 `Default`，绘制不是按 lane 遍历（`scene_graph.hpp:1399-1404`、`host.hpp:2057-2097`）；任何新 lane 方案必须保留“gallery 卡片在 Floating、子项在 LeftCard/RightCard”和 Popup 最后画。
- **必须先修正**：①`Parent()` 不是树、单裁剪者不支持嵌套（H1）；②静态段/归档 key 与 `renderCache_` 代数不能丢（H4）；③主题失效路径必须随裁剪算法一起改（H5）；④先把 `ScrollArea` 的公开 facade、R24/R39 测试参照和 R54 路径冲突处理掉（H10/H11）；⑤补上多窗口单例（H6/H7）和 demo 私有行为清单（H12）。
- **建议的第一步**：先定义与类型无关的 `ClipViewport{ContentClipBounds,ScrollOffset}` 抽象和它的段 key/主题失效语义，再谈删 `ScrollArea`；否则最先坏的是时钟、主题裁剪和 gallery 几何，而不是“净减 1115 行”。