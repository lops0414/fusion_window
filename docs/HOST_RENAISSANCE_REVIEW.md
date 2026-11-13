# HOST_RENAISSANCE_DRAFT 独立评审

| 项 | 值 |
|---|---|
| 评审对象 | `docs/HOST_RENAISSANCE_DRAFT.md`（1009 行） |
| 仓库 / HEAD | `D:\contribute\fusion_window` / `98670b6` |
| 评审方式 | 只读代码与文档；**未跑构建/未跑测试**；结论来自源码阅读 + `artifacts/selftest/` 既有记录 |
| 证据口径 | 行号均针对 HEAD `98670b6`；文中 `DRAFT:n` = 草案行号，`file:line` = 仓库行号 |
| 注意 | `git status` 显示 20+ 个 `artifacts/selftest/*.txt` 在工作区被改过，**下述 pass 数字来自工作区而非 HEAD**，凡引用处均已注明 |

---

## 结论先行

1. **总体结论：有条件接受方向，不接受本稿作为落地方案。**"UiHost 收口到原语 + 滚动能力化 + 裁剪去映射表"这条主线与仓库既有分层一致；但本稿的关键机制有三处硬伤（parent 语义、滚动条归属、popup/floating 树外化）。
2. **方向正确**：把 `ScrollArea` 的"能力"从"类型"里拆出来，正是 `layout.hpp:5-7` 已经写下的目标（host 只认一份扁平列表 + 一个 `LayoutBase`，布局差异全在 `ui::Container`）。
3. **P0-1（否决项）**：`ClipOwnerForComponent` 假设 `UIComponent::Parent()` 是逻辑父链；实际它是"**最近裁剪面**"，由 arrange 写死（`app.hpp:1741/1823/1910/1938`、`host.hpp:2668`），且对弹层开着的控件故意不赋值（`host.hpp:783`）。照稿实现会让弹层被卡片裁掉、gallery 全部卡片控件要么失去裁剪要么裁错。
4. **P0-2（否决项）**：把滚动条做成 `Container` 的 `children_` 成员并新增 `DefaultScrollBar`，直接违反 R36/R39/R40/R41–R43；且自相矛盾——条是 child、父的 `ContentClipBounds()` 恰好把条带排除，条会被父裁掉（DRAFT:276-297 vs DRAFT:300-333）。
5. **P0-3（否决项）**：`app.Add<T>(Lane::Popup/Floating)` 把弹层/悬浮件移出容器树，会打断 `popupLane`（`widgets.hpp:358`）、主题作用域、可见性继承与 R55 打开序号（`ui_component.hpp:1400-1438`、`host.hpp:2062-2097`）。
6. **性能论证是错的**：`componentClipOwners_` 早已不是每帧 O(N) 重建（`host.hpp:559-568`），而 `dynamic_cast` 进热路径正是当年被移出每帧的写法（`host.hpp:559-561` 记录 Debug 半毫秒）。
7. **迁移量被严重低估**：DRAFT §9.3 的旧代码（`app.Add<ScrollArea>()` / `SetCardSurfaces`）在仓库中不存在；demo 早已用 `app.Root(ui::Column)`（`demo_scene.cpp:97`，307 行），真正难的是 gallery（`gallery_scene.hpp` **2408 行**、卡片 + `VerticalStackLayout` + 4 处 lane 调用）。
8. **建议阶段数：5 个**（基线冻结 → 能力下沉 → 裁剪去表 → 滚动条/ScrollArea 收口 → lane 收口与硬契约），每阶段单 commit 可回退，见 §4.2。
9. **与并行审计对账**：认同 15 / 部分认同 7 / 不认同 1（审计 #23 不是初稿断言）；"23 条不符"里真·事实错误只有 5 条，其余是目标态待办；审计 H2/H3/H6/H8 已补为 P2-10，详见「与审计结论的对账」。

---

## 一、优点

- **A1 收口方向与既有架构文档一致。**`ui/api/layout.hpp:5-7` 明写"嵌套容器归 facade 树，host 只认一份扁平的绘制列表与一个 LayoutBase"；`app.hpp:183-199` 的 `ContainerLayout` 就是这个分界。草案把"布局策略 / 能力"继续往 `Container` 压，方向不冲突。
- **A2 "滚动是能力"确有事实基础。**`ScrollView` 只是一个 kind（`layout.hpp:73`），其行为 90% 是"Column 排列 + 外框裁剪 + 滚动条"（`app.hpp:1836-1922`）；把 `overflowX/Y + scrollOffset` 提到容器上是合理抽象，不是为抽象而抽象。
- **A3 三条 lane 里的两条已经有原型。**`Floating` 已是 facade 布尔（`widgets.hpp:356`、`app.hpp:351-352`），`Popup` 已是"独立绘制 pass + z=2000 + 打开序号"（`app.hpp:350-359`、`host.hpp:2062-2097`）。草案的问题不是"凭空发明"，而是把已有的"属性 + pass"误改成"树外成员"。
- **A4 删除 demo 专用 API 是真实技术债。**`Arrange()` 里硬编码 24 inset、卡宽、`singleColumn_`、`fixedLeftWidth_`（`host.hpp:2822-2887`），`ArrangeCard`/`TryApplyFastSizeLayout` 全是卡片假设（`host.hpp:2633-2760`）。这些确实该退出 UiHost。
- **A5 死代码可直接删（但要数准）。**`host.hpp:3340-3348` 共 9 个 demo 控件成员，其中 8 个只有声明、无任何使用（`preview_/progressBar_/singleInput_/multiInput_/listBox_/comboBox_/knob_/xyParentBadge_`），只有 `statusText_` 还在用（`host.hpp:3254-3255`）。DRAFT §7 的 "-30 行" 金额没错，但它治不了"host 认识具体控件"（`TextInput` 的 IME 分支仍在，见 P2-8）。
- **A6 裁剪 O(depth) 的目标形态是对的。**动态推导若能同时满足 R27（每帧真值 clip）会简化现在的 `clipOwnersDirty_` 两套状态（`host.hpp:559-568`、`1197-1200`）。问题只在"从哪拿 depth 信息"，不在"要不要 O(depth)"。

---

## 二、问题（按严重度）

### P0-1 `Parent()` 不是逻辑父链，O(depth) 裁剪会裁错/裁丢（要求 2）

依据：

- `UIComponent::parent` 是 `Property<UIComponent*>`（`ui_component.hpp:2168`），写入口只有 arrange：
  `app.hpp:1741`（Column）、`1823`（Row）、`1910`（ScrollView）、`1938`（Overlay）都写 `component->parent = clipOwner;`，`host.hpp:2668` 写 `item->parent = card`。
- 也就是说：**在卡片里 → parent 是卡片；在 ScrollView 里 → parent 是那个 ScrollView 的 ScrollArea；两者都不在 → parent 是 nullptr。**
- `RefreshComponentClipOwners` 正是因此才需要两遍：先用 lane 列表兜底（`host.hpp:764-765, 778-788`），再用 parent 覆盖（`host.hpp:766-775`）。**映射表不是冗余记账，它是"没有 parent 链"时的唯一裁剪来源。**
- 另外两处消费 `Parent()` 的语义都会被改掉：`host.hpp:3193-3203`（`ComponentPaintsInViewport` 用 `parent == leftCard_` / `dynamic_cast<const CardSurface*>(parent)`）、`ui_component.hpp:1461-1473`（`VisibleInHierarchy` 走祖先链，R48 帧驱动判定）。

影响：

1. 照 DRAFT:472-484 实现，gallery 卡片内的控件（所有 nav/page 控件都经 `AddNav`/`AddPage` 以 `Lane::LeftCard/RightCard` 加入：`gallery_scene.hpp:1722, 2204`，另有 `1603, 1647` 两处直连）在 parent 被写成 card 后只能拿到 `ScrollArea*`；`dynamic_cast<Container*>` 找不到 → 返回 null → **整页内容不再裁剪**，直接违反 R27（主题切换后内容越出视口，`theme_clip_gallery.txt` 会红）。
2. 若为了让它命中而把 `ScrollArea` 也变成 `Container`，那 DRAFT §8.7"ScrollArea 字符串彻底消失"就与"卡片表面"需求冲突（见 §4.3 冲突点 1）。
3. **弹层反例**：现状对 `HasOpenPopup()` 的控件**故意不给 clip owner**（`host.hpp:783`，注释"有弹层的控件永远不裁"，配套 `host.hpp:3182-3186`）。DRAFT:472-483 没有这个例外 → 卡片里的 `ComboBox` 下拉会被父容器裁掉，所有 `popupLane` 控件视觉回归。
4. **跨 Lane / 跨 Layer 没有规则**：`Lane` 顶层组件的 parent 为 nullptr（`app.Add<T>(Lane::Popup)` 无父）；Layer 内组件的 bounds 由 `LayerHost` 在帧首换算成窗口坐标（`layer.hpp:17-18`），Container 树完全不知道层。草案对这两类只字未提。
5. **"最近裁剪边界"单值不够**：嵌套滚动（卡片里的 ScrollView）需要两层 clip 相交。现有引擎明确假设"一整段共用一个裁剪框"（`host.hpp:943-963, 1017-1031`），单值 `clipOwner` 是它的前提；改成真树后必须改成 clip 栈 + 段 key 含栈，否则内层滚动的内容会跑出外层卡片。

### P0-2 滚动条归属错误：Container 子组件 + 新 `DefaultScrollBar` 违反 R36/R39/R40/R41–R43（要求 3）

依据：

- 现状唯一实现是 `detail::ScrollBar`（`scroll_bar.hpp:70`），外观只认 `RenderStandardScrollbar`（R41/R42），几何常量 8 / inset 10 / edgePadding 2 / minThumb 24（`scroll_bar.hpp:44-50`）。
- 独立 lane 是硬要求：`ScrollBarLane` 用 `LayerHost` 分配独立 Layer，`z=content+1`，并把条 `Attach` 成层内组件（`scroll_lane.hpp:81-116`），验收要求"条动画只重绘 Lane、内容层 rebuilds 0"（`scroll_lane.hpp:12-13`；`artifacts/selftest/scrollbar_layer.txt` 最后一行 `lifecycle=scrollbar lane attach>...`）。
- 草案却给出 `std::unique_ptr<UIComponent> verticalScrollBar_`（DRAFT:331-333）、`SetScrollBar(ScrollBarSide, unique_ptr<UIComponent>)`（DRAFT:300）、`DefaultScrollBar` 新实现（DRAFT:657），并让它成为 `children_` 的一员。

影响 / 自相矛盾：

1. 条变成内容层 child → 条的 hover/press 动画必然让内容层重录，R36 的 `hoverRebuilds=0` 不可达。
2. **条会被自己父的裁剪裁掉**：`ContentClipBounds()` 在右/下扣掉条带（DRAFT:280-284），而这个 clip 会作用于所有 children（DRAFT:318 起）→ 条画在 clip 之外，永远不可见。要修只能给"条"开特例 → Container 又"认识滚动条这个具体概念"，与法则 1 冲突。
3. `DefaultScrollBar` 是第二份实现，直接撞 R39"全库只能有一套"、R40"唯一文件 `scroll_bar.hpp`"、R42"禁止自画 thumb/track"。
4. R38 要求"默认 opacity=0、150/800/200 淡入出、不可见时不参与命中"；草案的 `Scroll` 语义是"一直显示滚动条"（DRAFT:79），`Auto` 只解决"要不要"，没有 reveal/opacity/命中排除三态。`ScrollArea` 现有实现专门处理这些（`scroll_area.hpp:133-186`），删掉类型后这些逻辑必须有明确新家。

### P0-3 Popup / Floating 树外化，打断既有两类"属性 + pass"机制（要求 1）

依据：

- `popupLane` 是 **facade 属性**，弹层仍留在 Container 树里（`widgets.hpp:358`、`app.hpp:350-359, 1942-1946`），宿主只把它排进第二 pass 并把 z 提到 2000（`host.hpp:2062-2097`）。
- gallery 的做法更直接："gallery 的页面不是 App 容器，`facade.popupLane` 在这里没有落点"，于是场景自己等价实现（`catalog.hpp:98, 858`）。
- demo 的 caption band 是 `Overlay` 容器 + `menu.floatingLane/title.floatingLane = true` + 显式 bounds（`demo_scene.cpp:102-133`），**仍然在树里**。
- R55 的"后开在上"由 `popupOrder_` 保证（`ui_component.hpp:1400-1438`），不是 lane 顺序。

影响：草案 `app.Add<ui::Menu>(Lane::Popup)`（DRAFT:633）要求弹层脱离 owner。后果是：主题子树作用域丢失（`app.hpp:210-222, 1630-1634`）、`SetOwnerHidden` 页级隐藏失效（`gallery_scene.hpp:2199-2201`）、控件销毁时的生命周期（R9）与 `visible` 继承要重写；ComboBox/Select/DatePicker/ColorPicker/Tooltip/Popover/Dropdown 的内部弹层全部要改（它们是控件内部状态 + 内部列表，如 `combobox.hpp:169`）。这不是"30 行 demo 迁移"。

### P1-4 `Overflow{Visible,Hidden,Scroll,Auto}` 四值不够（要求 3）

| 规则 | 现状承载 | 四值能否表达 | 缺口 |
|---|---|---|---|
| R35 预留 8 DIP | `ScrollBar::ReserveExtent()=8`（`scroll_bar.hpp:50`），内容内缩 2（`scroll_area.hpp:99-105, 246-249`） | 部分 | 草案 `kScrollBarWidth/kScrollBarHeight` **从未定义**（DRAFT:280-284）；若按 R35/R43 取 8，有条时右边界应为 `bounds.right-2-8`，草案写 `-8`（丢 2px 内缩）→ 内容可多画 2px，和 R27 的视口外像素红线冲突；取 10 又会与"宽 8"不符 |
| R36 独立 lane | `ScrollBarLane`/`HostLayer` | **不能** | 草案把条放内容层（见 P0-2） |
| R38 自动隐藏 | `opacity` 三段时间 + 不可见不命中（`scroll_area.hpp:142-186`） | **不能** | 没有 reveal 状态/`alwaysVisible`/"透明时不参与命中" |
| R43 外观唯一 | `kScrollbar*` 常量 + `ScrollbarState` | **不能** | 草案自定义 `kScrollBarWidth` 常量与第二套绘制 |
| 横向滚动 | 无（现状只有纵向） | 名义上有 | `LayoutBase::Arrange` 只收 `scrollOffsetY`（DRAFT:318），横向 offset 无法传导（见 P1-5） |
| 弹层例外 | `HasOpenPopup()` → 不裁（`host.hpp:783`） | **不能** | 没有"局部不裁"的表达 |

结论：四个值方向对，但**必须补三件事**：(a) 预留带与内容内缩分离（2 + 8）；(b) 滚动条不是 Container 的 child，而是可绑定的 lane 对象（`ScrollableContent + ScrollBar::Bind + ScrollBarLane`）；(c) `alwaysVisible` / `overlay` 两个例外位。否则 R35/R36/R38/R43 会被"能力化"破坏，不是被满足。

### P1-5 布局 policy 缺测量协议，`Row/Column/View` 与现有 `Container` 关系没定义（要求 4）

依据：

- 现有 `LayoutBase`（`layout.hpp:9-13`）只接收 `span<UIComponent*> + bounds + dpiScale + scrollOffset`，**不携带** per-child 的 preferred/stretch/min/max/align；这些度量在 `WidgetFacade`/`ui::Container` 上（`facades.hpp:12`、`layout.hpp:180-200`），而 `UIComponent` 只有 `ContentSize/MeasureHint`（`ui_component.hpp:1904-1913`）。
- 现有 Column/Row/Scroll 的排布是 300+ 行手写：padding/gap/stretch 权重/`minHeight/maxHeight`/`Align::{Left,Center,Right,Stretch}`（`app.hpp:1659-1757`）、Row 同构（`1759-1834`）、`ScrollArrange` 还要 **两遍 measure** 决定要不要预留条、并支持 `paddingX/paddingY`（`1836-1922`）。
- 草案的 `Row/Column/View`（DRAFT:351-372）每个只有 3 行、全部委托 `ArrangeChildrenInternal(layout)`，而 `layout.Arrange(children_, contentBounds, dpiScale_, scrollOffsetY)`（DRAFT:318）既没有测量协议，也只传纵向偏移。
- `Row/Column/ScrollView/Overlay` 已经是公开的 options struct（`layout.hpp:46-73`），用户写 `ui::Column{ .gap = 0, .padding = 0 }`（`demo_scene.cpp:97`）。草案把它们改成 `class Row : public Container`，同时要求 `app.Root(ui::Row{.gap=24})`（DRAFT:179），聚合初始化语义与现有 `Add(Column options)` 不同 → 这是 API 破坏，不是"新增原语"。
- `View` ≈ 现有 `Overlay`（`layout.hpp:66-71` 已有 z 契约、`BringToFront/SendToBack/HitTest`，`app.hpp:1924-1960` 已有绝对定位执行）。所以 DRAFT §3 的 "Box→View" 实为 **Overlay+ScrollArea 改名**，并未解决"通用容器"缺什么。

影响：草案无法回答"子控件多高、要不要撑满、stretch 怎么分、要不要第二遍量"。真按 DRAFT:313-329 单遍实现，首帧必然出现"先按不留条排一遍、再按留条重排"的抖动——现有代码专门用上帧判断 + 两遍 measure 规避，并注释了后果（`host.hpp:2675-2690`："每个控件都经历了一次 bounds 变化，缓存整片作废"）。这会直接打穿 R1（<3ms）与 R48（静止零重绘）。

### P1-6 裁剪成本与段缓存契约被忽略（要求 1「静态段缓存、renderCache 代数」）

依据：

- 段重放的三件套：`clipOwner + recordedScroll`（`host.hpp:683-688`）、`recordedClip`（R27，`host.hpp:685-688, 955-963`）、`recordedCacheGenerations`（时钟回跳根因修复，`host.hpp:689-693, 940-941`）。
- 性能：整段共用裁剪框时只 push 一次；"以前每个条目各 push/pop 一次，滚动时整段重录 30 多次裁剪切换（实测 3.18ms/帧，超预算）"（`host.hpp:1014-1031`）。
- 弹层绕过引擎直接 `Render` 后必须 `AcknowledgeCulledDraw()` 清账，否则 R48 静止帧空转（`host.hpp:2089-2097`）。

影响：草案的 Render（DRAFT:447-465）只保留"3 个 lane 各画一遍"，没有段、没有脏账、没有 `AcknowledgeCulledDraw`、没有 `FramePhaseTimes`（`host.hpp:2099-2117`）。按 P0-1 的"逐组件推导 clip"落地，裁剪切换次数会从"每段 1 次"退化成"每控件 1 次"，撞上已被实测判死的 3.18ms 路径。这是**必须写进设计**的约束，不是实现细节。

### P2-7 删除清单与"病根"与 HEAD 不符（要求 1「方向是否覆盖」、要求 5）

- DRAFT:23 断言"`componentClipOwners_` 每帧 O(N) 重建"—— 假。`clipOwnersDirty_||NeedsRenderOrderRefresh` 才重建（`host.hpp:559-568`），并专门有注释说以前每帧重建在 Debug 吃半毫秒。
- DRAFT:487 "快 20 倍（100μs→5μs）"—— 无出处、未验证，且方向可疑：新写法把 `dynamic_cast` 放进 per-component 热路径（DRAFT:419/433/472）；动态 cast 比哈希查找贵一个数量级，Debug 下更甚。
- DRAFT §7 的 `knob_/comboBox_` 确实还在 `host.hpp:3346-3347`，但只是**未使用的成员声明**（连同 `preview_/progressBar_/singleInput_/multiInput_/listBox_/xyParentBadge_` 一起，`host.hpp:3340-3348`；9 个里只有 `statusText_` 还被 `host.hpp:3254-3255` 使用）→ 删它们只减行、不减"host 认识具体控件"；`onGridChanged` 在 `ui_component.hpp:224-230`（`HostCallbacks`），不在 host.hpp，DRAFT §8.1 把它列进"host.hpp 必须删除的字符串"是**找错了文件**，grep 门禁会假通过。
- `titleFormat_` 在 host 只剩 `captionFormat_` 一个（`host.hpp:2813, 3286`），-50 行高估；gallery 自己的 `titleFormat_`（`gallery_scene.hpp:2336`）不会因删 host 而消失。真正占行数的是 `Arrange()`/`ArrangeCard`/`AssignClipOwners`/`RenderEngine`，不是这些指针。
- DRAFT §9.3 的旧代码 `app.Add<ui::ScrollArea>({...})` / `app.SetCardSurfaces(&left,&right)` / `left.Add<ui::ListBox>` **在仓库中不存在**：gallery 用 `gd::ScrollArea` + `host_.AddSceneComponent`（`gallery_scene.hpp:1541-1570`），App 内部卡片在 `app.hpp:249-263`；demo 已用 `app.Root(ui::Column/Row/ScrollView/Overlay)`（`demo_scene.cpp:97-146`，307 行）。→ "约 200 行 demo、30 行迁移"不成立（gallery 侧实测 `gallery_scene.hpp` 2408 行、`gallery.cpp` 2818 行）。

### P2-8 草案缺少的现有机制（要求 1 逐项）

以下每一条都在 HEAD 有独立代码，草案没有对应设计（逐项证据见附录 A）：

1. **Layer / DComp 合成**：`layer.hpp:3-18`、`host.hpp:614, 797`（主层跳过非 0 层）、`canvas_layer.hpp`（swapchain/DComp）、Layer 内命中跨层按 z（`layer.hpp:17-18`）。
2. **诊断浮层**：独立 pass + 独立 viewport（`host.hpp:1951-1973, 2420-2463, 3270-3271`；`demo.cpp:1432-1441` 用 `overlayViewport` 贴 caption）。草案把它写成 `app.Add<DiagnosticsOverlay>(Lane::Floating, {.panelWidth...})`（DRAFT:604-608），但该类没有带 Options 的构造（`host.hpp:1240-1242`），且靠 `SyncViewport` 而非调用方硬写 bounds（`host.hpp:1255-1272`）。
3. **原生 Win32 子面板（R49）**：`CreateWindowExW(... L"PanelClass" ...)` 是 host 之外的子 HWND（`demo.cpp:1399-1403`），host viewport 从 `panelLogicalW` 开始（`demo.cpp:1425-1428`）。它不属于 Default/Floating/Popup 任一 lane，也不受 Container 裁剪——草案整篇没有提"非 UIComponent 的子 HWND 如何共存"。
4. **IME/TSF**：host 直接 `dynamic_cast<detail::TextInput*>` 识别控件（`host.hpp:163, 360, 494, 2930, 2943, 2952`）。"UiHost 不认识任何具体控件"（DRAFT:46-53）要先抽 `TextCompositionHost` 接口，草案没有。
5. **输入路由**：`EventDispatcher` 500 行（`host.hpp:130-547`）、pointer capture（`ui_component.hpp:1919-1943`）、popup 捕获（`host.hpp:136-143`）、focus order（`host.hpp:513-518`）、菜单 Alt 路由（`host.hpp:1984-1997`）。草案只有 `HandleWin32Message` 一行（DRAFT:218）。
6. **主题子树作用域**：`ui::Container::theme`（`layout.hpp:206-222`）+ 帧首下发（`app.hpp:1630-1634`）+ 绘制期 `ThemeDrawScope`（`host.hpp:871-874, 2090-2091`）。草案的 `Container`（DRAFT:253-344）没有 theme。
7. **可见性继承 / ownerHidden**：`ui_component.hpp:1450-1493`；页面级显隐靠它（`gallery_scene.hpp:2199-2201`）。
8. **虚拟化（R21/R25）**：`VirtualListView` 自己管行池与 `RowView`（`virtual_list_view.hpp:488, 768-793, 843-849`）。Container 的"children 全量排列"模型天然不能虚拟化 100 万行；草案没有声明"哪些容器不吃 children 布局"。
9. **SplitView（R22/R34）**：自带 pane 布局与 `grabOffset` 精度验收（`split_view_facade.hpp:599` 有自己的 `Container* parent_`）。把它变 Container 子类会与"8DIP 命中/一帧一次 Arrange/内容 SizeHint 优先"冲突，草案未评估。
10. **R32 Tab/FocusScope 现状是缺口**：`facades_overlay.hpp:17`、`popover.hpp:14` 自述"宿主目前没有 WantsTab/FocusScope"。任何迁移阶段都不能把 `tab_scope.txt` 当成已绿的门禁。

### P2-9 与既有规则/验收证据的冲突没有申报

- R24 把 `ScrollArea` 列入"必须 `ScrollBar::Bind`"的控件清单；R39 的验收记录写死 `galleryControl=ScrollArea`（`artifacts/selftest/scrollbar_single_source.txt`），R43 的外观基准来自 `ScrollArea` 调用点。
- DRAFT §8.7 要求"`ScrollArea` 字符串在代码库中彻底消失"，会同时作废 R24/R39/R43 的规则文本与历史证据（`artifacts/selftest/scrollbar_ScrollArea.txt`、`scrollbar_fade_ScrollArea.txt`）。要删就必须**同 commit**提交 AGENTS.md 规则修订 + 证据迁移方案；草案没有。

### P2-10 与并行审计对账后补入的漏项（要求 2）

以下 5 条是我原稿未展开、由 `docs/HOST_RENAISSANCE_AUDIT.md`（H2/H3/H6/H8/H10）指出后补入的，都属"照稿实现会先坏"的路径：

1. **卡片 `z=0` 不进命中索引（H2）**：`IsHittable` 要求 `ZIndex() > 0`（`scene_graph.hpp:1060`），而两张卡 `zIndex=0`（`gallery_scene.hpp:1543,1553`、`app.hpp:308,314`）→ 卡片滚动/滚轮全靠 host 旁路（`host.hpp:175-199, 452-459`）。草案把卡换成 Container 后，滚动容器必须自己进命中索引（`z>0`），且与内部控件 z、滚轮冒泡顺序重新定义。**防法**：P2 阶段加断言"每个 overflow!=Visible 的容器 `ZIndex()>0` 且 `ContainsContent(point)` 才吃滚轮"，验收用滚轮三态（内容/条/空白）命中 id trace。
2. **滚动条拖拽捕获链寄生在卡片旁路（H3）**：host 左键 `captured_` 单指针（`host.hpp:3325`）+ `cardScrollTarget` 分流（`host.hpp:340-350`）+ `ScrollArea::CapturePointer`（`scroll_area.hpp:162-166`）+ 诊断浮层优先吃右上角（`host.hpp:178-181`）。删卡后这条链要整体重做。**防法**：P3 保留 host 兜底一版，改为"容器自报 `ScrollBarTargetAt(point)`"，验收 `scrollbar_*` 的 drag/wheel/page 三项 + R34 的 ≤1px。
3. **`AnimationRuntime` 进程单例 `Bind` 清全局（H6）**：`host.hpp:1419` 每宿主 `Bind(&animationSystem_)`，`animation_backend.hpp:689` 会 `tracks_.clear()`/作废旧句柄 → 同进程第二个宿主构造会让第一个宿主的动画全失效。草案新增 lane/容器动画会放大这个问题。**防法**：`Bind` 改为按 App 分区或引用计数，禁止 `tracks_.clear()` 影响他人；验收 `multi_app.txt` + `animation_capacity.txt`（**这两个文件当前都不存在**，P0 阶段先补）。
4. **诊断 HUD 的进程级静态缓存（H8）**：`RenderCacheDiagnostics` 的 `cachedSummary/cachedDetail/cachedRebuilds/lastRefresh` 是函数静态（`host.hpp:2432-2436`），多宿主会互相覆盖（`host.hpp:2441-2442`）。草案把诊断改成用户 Floating 组件后，这些静态状态必须有新家。**防法**：随 `DiagnosticsOverlay` 实例化；验收双窗口 HUD 各自正确的截图 + `multi_app.txt`。
5. **删类型的测试/规范参照面（H10/H11/R54）**：`ui_theme_window_test.cpp:229` 用 `dynamic_cast<const detail::ScrollArea*>` 取 `ContentClipBounds()`；`scrollbar_controls_test.cpp:1478/1482/1518/1588-1605` 把 `ui::ScrollArea` 当五控件之一与 gallery 像素基准；`widgets_smoke.cpp:47` 也用 `ui::ScrollArea`。另外草案 `ui/components/view.hpp`（DRAFT:753）违反 R54"`components/` 根下只允许子目录"。**防法**：这三个测试改成面向 `ClipViewport` 接口；`View` 若保留必须放 `components/primitives/view.hpp` 或直接复用 `Overlay`（`layout.hpp:66-71`）；验收 `git grep` 门禁 + 三测试绿。

---

## 三、反例

> 每条都给出"按草案实现 → 期望 → 实际（代码推导）"。

**C1 · gallery 卡片内容失去裁剪。**
触发：`gallery_scene.hpp:1541-1570` 建两张 `gd::ScrollArea` 并 `SetCardSurfaces`；所有 nav/page 控件经 `AddNav`/`AddPage` 以 `Lane::LeftCard/RightCard` 加入（`gallery_scene.hpp:1722, 2204`），另有 `1603, 1647` 两处直连。
按 DRAFT:472-483：`ClipOwnerForComponent(pageWidget)` 走 `Parent()`。`ArrangeCard` 把 parent 写成 card（`host.hpp:2668`），而 card 是 `detail::ScrollArea`（`host.hpp:651`），不是 `Container` → 返回 null。
期望：内容裁到卡片视口。实际：`ComponentPaintsInViewport` 之外再无裁剪，页面内容画到卡外，R27 的"视口外像素=背景"直接红（对照 `artifacts/selftest/theme_clip_gallery.txt` 的 `outOfViewportPixels=0`）。

**C2 · 卡片里的 ComboBox 下拉被裁。**
按草案：ComboBox 在卡片内 → clip owner = 卡片；`ClipOwnerForComponent` 没有 `HasOpenPopup()` 例外。
现状：`host.hpp:783` 明确 `if (... || item->HasOpenPopup()) continue;`，且 `host.hpp:3182-3186` "有弹层的控件永远不裁"。
实际：所有 `popupLane` 控件（`facades_overlay.hpp:136,211,298,393,507,583`）在滚动容器内都会缺角/被截断——这是 R7/R46/R47 的回归。

**C3 · 滚动条被父容器裁掉，且第二份实现上线。**
按 DRAFT:276-285，`ContentClipBounds()` 右边界 = `bounds.right - kScrollBarWidth`（把条带排除在内容之外）；按 DRAFT:331-343，条是 `children_` 成员并在 `ArrangeChildrenInternal` 里被排布。
实际：条目绘制走 `RenderEntryWithClip`/`entry.clipOwner->ContentClipBounds()`（`host.hpp:863-868, 1024-1031`）→ 条画在 clip 外，不可见。要可见就必须给条开"不裁"特例 → Container/宿主重新认识"滚动条"这个具体概念，与 DRAFT:46-53 冲突。同时 `DefaultScrollBar`（DRAFT:657）与 `scroll_bar.hpp:70` 的 `ScrollBar` 构成第二实现，撞 R39/R40。

**C4 · 横向滚动没有传导路径。**
DRAFT §6 场景 6/7（DRAFT:585-599）要求 `overflowX=Auto` 横向滚动；但 `ArrangeChildrenInternal` 只传 `scrollOffsetY`（DRAFT:318），`LayoutBase::Arrange` 也只有 `scrollOffset`（`layout.hpp:12`），`ColumnArrange/RowArrange` 均无横向偏移参数（`app.hpp:1659, 1759`）。
实际：`scrollOffsetX` 写了也没人消费，横向滚动条算出来也移不动内容。

**C5 · 首帧预留抖动让 R1/R48 不可达。**
按 DRAFT:313-329：先算 contentBounds（此时 `ContentHeight()==0`）→ 排 children → 更新 metrics → `EnsureScrollBars`。首帧必然"无条排版"；第二帧 `NeedsVerticalScrollBar()` 变真 → 内容区右缩 8 → 所有子项 bounds 变化 → 缓存整片作废。
对照现有规避：`app.hpp:1856-1875`（先 measure 再决定预留）、`host.hpp:2675-2690`（复用上帧决定，注释明确"缓存整片作废"）。草案没有这两段，等于把已知的 3ms/重录风险重新引入。

**C6 · Popup 顺序回退（R55 已修的 bug 复发）。**
现状：同一 Popup 绘制 pass 内按 `PopupOrder()` 排序（`host.hpp:2068-2088`），`popupOrder_` 是进程级单调序号（`ui_component.hpp:1412-1423`），修的是"先建的弹层永远压住后开的"。
按 DRAFT:401-403/631-636：lane 内顺序 = 加入顺序，草案没有打开序号概念。
实际：先打开的菜单压住后打开的下拉 → R7"后开在上"回归。

**C7 · 诊断浮层位置错。**
按 DRAFT:604-608：`app.Add<DiagnosticsOverlay>(Lane::Floating, {.panelWidth=600,.panelMargin=8})` 并手写 `bounds = {viewport.right-608, ...}`。
现状：该类无 Options 构造（`host.hpp:1240-1242`）；位置由 `SyncViewport(overlayViewport_)` 计算（`host.hpp:1255-1272`），而 `overlayViewport_` 由 demo 的 `hooks.overlayViewport` 单独给（`demo.cpp:1432-1441`，从 caption 高度开始，不是 host viewport）。
实际：resize / 改 caption 高度 / DPI 变化后浮层偏移，且与"诊断贴 caption"的验收口径不一致。

**C8 · 原生面板与三条 lane 无法共存。**
`demo.cpp:1399-1403` 创建 `WS_CHILD` 的 `PanelClass` 子窗口；`demo::InstallDemoScene` 的 UI 从 `hostViewport().left = panelLogicalW` 开始（`demo.cpp:1425-1428`）。
三条 lane 描述的是 DComp/客户区内的绘制层，子 HWND 的 z-order 由 Win32 决定。草案没有"非 UIComponent 子窗口"这一类，也没有"host viewport ≠ 客户区"的说明 → 按"root = viewport"实现会与原生面板重叠或被裁。

---

## 四、建议

### 4.1 两个更小的替代设计

**方案 A（推荐）：保留"扁平宿主 + 容器树 + LayoutBase"分界，只换裁剪与滚动的承载方式。**

- A1 `ui::Container` 增加 `overflowX/overflowY`、`scrollOffsetX/scrollOffsetY`、`ContentClipRect()`；`ScrollView` kind 继续复用现有实现（`app.hpp:1836-1922`），暂不删类型。
- A2 布局期**下发 clip 祖先指针**，不做运行期 parent 遍历：`Container::Arrange` 时对每个后代组件写 `component->SetClipAncestor(this)`（O(1) 指针，内部维护"上帧值"以支持 R27 的脏标记），并有变更计数 `clipEpoch`。这样去掉 `componentClipOwners_` 的哈希表与 lane 兜底，但**不改变 `Parent()` 语义**，`ComponentPaintsInViewport`/`VisibleInHierarchy` 不受影响。嵌套滚动需要栈时，再把这个指针改成定长数组（深度 ≤4）——比动态 cast 便宜，也仍然 O(depth)。
- A3 滚动条继续用 `ui::ScrollBar` + `ScrollBarLane`（`scroll_lane.hpp:81-116`），Container 只负责 `ReserveExtent`/`ContentClipRect`/`ScrollableContent` 三件事；不引入 `DefaultScrollBar`。
- A4 Lane 收口只做一半：删 `Lane::LeftCard/RightCard`（改成"卡片成员"由 Container 树表达），**保留** `floatingLane/popupLane` 作为绘制序属性，不引入"树外 lane"。
- 成本：按 §4.2 的 5 个阶段落地（P1→P4 即方案 A 全部内容），不动 24 个控件的测量协议，不动 popup 归属，gallery 改造集中在卡片/页面容器。

**方案 B（若坚持"纯引擎"）：先补协议，后动结构。**

- B1 把 `preferredWidth/Height、stretch、min/max、Align、theme、visible 继承` 下沉到 `UIComponent`（或在 `Container` 与 `UIComponent` 之间加 `MeasureContext`），把 `ColumnArrange/RowArrange/ScrollArrange` 的 300 行抽成可注入的 `LayoutPolicy`。
- B2 再让 `Container` 成为 `UIComponent` 且**独占** children（同时把 App 的 MPSC 结构变更、facade 生命周期、R9 销毁顺序一起迁进 container），把 `components_` 从"扁平 all"改成"顶层 + 树内注册"。
- B3 最后才动 clip/popup/lane。
- 前置门槛：B1 完成前不要碰 P0-1/P0-2/P0-3，否则三件事会互相掩盖，无法定位回归。

### 4.2 迁移阶段表（5 个阶段）

| 阶段 | 内容 | 回退点 | 验收测试（必须绿） |
|---|---|---|---|
| **P0 基线冻结**（不改产品代码） | 同机同 DPI 抓 v1 截图（R8）；补齐当前缺的审计证据：`tools/idle_audit.py` → `idle_audit.txt`、`multi_app.txt`、`animation_capacity.txt`（三者当前**都不存在**）；记录 gallery 19 页/主题/滚动条现状 | 无代码可回退；只加证据与 `artifacts/` | `gallery_19pages_release.txt`（pages=19 over=0）、`theme_clip_gallery.txt`、`demo_regress.txt`、`scrollbar_single_source/file`、`scrollbar_layer.txt`、R48 探针（新） |
| **P1 能力下沉** | `ui::Container` 加 `overflowX/Y + scrollOffset`，`ContentClipRect`，`ScrollView` 内部复用；**不删 `ScrollArea`**、不动 host | 单 commit revert；Debug 下保留 `FUSION_CONTAINER_OVERFLOW=0/1` 双路径一版 | 双配置构建；`gallery_19pages_release` 像素 0 差异；`scrollbar_*` 全组；`gallery_split.txt`；R1 三态数字 |
| **P2 裁剪去表** | 先定义与类型无关的 `ClipViewport{ContentClipBounds, ScrollOffset}` 抽象，再用 `SetClipAncestor + clipEpoch` 替换 `componentClipOwners_`/`RefreshComponentClipOwners`/`AssignClipOwners`；旧 map 保留一版，在 Debug 下逐帧断言新旧结果等价；把 clip 栈（嵌套）写进段 key | 保留旧 map 分支直到 P2 末，开关默认新路径 | `theme_clip_gallery.txt`（20×3 越界=0）、`theme_clip_regression.txt`、`gallery_19pages`、`clock_flip.txt`（时钟回跳）、`idle_redraw.txt`、R1（Debug/Release 均 <3ms over=0）、段重建计数不增、`ui_theme_window_test`/`ui_layout_repro` |
| **P3 滚动条 / ScrollArea 收口** | 条只走 `ScrollBar` + `ScrollBarLane`；Container 只提供 reserve/clip/`ScrollableContent`；`ScrollArea` 降为内部 `ScrollSurface`（或保留 facade 一个 release），gallery/demo 改 `Add<Column{overflowY=Auto}>` | 类型别名保留一个 release；`ScrollArea` 文件不立即删除；三个测试先改成 `ClipViewport` 接口再删 | `scrollbar_*.txt`、`scrollbar_layer.txt`、`scrollbar_single_*.txt`、`scrollbar_fade_*`、`scrollbar_visual.txt`、`scrollbar_color.txt`、`theme_clip_gallery`、gallery 像素、demo 视觉 |
| **P4 lane 收口 + 硬契约** | 删 `Lane::LeftCard/RightCard`、`leftCard_/rightCard_/singleColumn_/fixedLeftWidth_/ArrangeCard/TryApplyFastSizeLayout`；卡片/页面改由 Container 树表达；保留 `floatingLane/popupLane` 绘制序属性 | release tag；`Lane` 旧枚举保留一版 + 编译开关 | `gallery_nav.txt`、`gallery_split.txt`、`gallery_auto_release_final.txt`（card=24..671/viewport=26..669）、`demo_regress.txt`（原生面板+DWM 三键）、`chrome_facade.txt`、`template_caption.txt`、`caption_fade_frames.txt`、`lifecycle_cross_thread.txt`、`multi_app.txt`、双配置全量 + 关窗 <2s |

补充建议：P3 与 P4 之间不要合并提交。P3 的验收已经把"滚动条外观/时序"钉死；P4 会改 z 序与布局，两者混在一起出回归时无法归因（历史上 `scrollbar_single_source` 与 `gallery` 像素就是分开取证的）。

### 4.3 "框架不能为兼容 demo 保留旧概念" vs "demo 1:1" 的真实冲突点

| # | 冲突 | 为什么是**真**冲突（不是措辞问题） | 必须先做的决定 |
|---|---|---|---|
| 1 | 删 `ScrollArea` vs 卡片表面 1:1 | `ScrollArea` 同时承担四件事：表面填充/描边（`scroll_area.hpp:32-35, 118-131`，gallery 已改成 0 圆角/无描边但仍有填充，`gallery_scene.hpp:1544-1557`）、2px 内容内缩（`246-249`）、命中几何（`233-241`）、条带宿主（`222-230`）。`Container+overflow` 只能替代后两件。要像素 1:1 就必须给 Container 一个 surface 能力（= CardSurface 换名）或新增 Surface 原语。 | 明确选"Container 带 surface 能力（承担改名成本）"或"Surface 原语（承担新概念成本）" |
| 2 | 删 `ScrollView` vs demo 代码 1:1 | `ui::ScrollView{gap,padding,paddingX,paddingY}` 是公开 API，demo 直接在用（`demo_scene.cpp:140-146`），且 `ScrollArrange` 有 `paddingX/paddingY` 与两遍 measure 语义（`app.hpp:1843-1875`）。`Column{overflowY=Auto}` 不天然等价。 | 保留 `ScrollView` 作为 `Column` 的预设构造（不删表），或接受 demo 视觉差异并重录基线 |
| 3 | 删 `LeftCard/RightCard` lane vs gallery 1:1 | 这两个 lane 同时是"卡片成员集合"和"排列顺序"来源（`host.hpp:2391-2395` → `leftLayoutOrder_/rightLayoutOrder_` → `ArrangeCard`），gallery 的 `AddNav`/`AddPage` 两个入口（`gallery_scene.hpp:1722, 2204`）与 2 处直连（`1603, 1647`）+ 页面显隐机制都挂在上面（`gallery_scene.hpp:2199-2201`）。 | 先定义"卡片成员 = Container 子树"的等价物，再删 lane |
| 4 | 删 `singleColumn_/SetCardLayout` vs App 行为 | App 自己 `SetContentLayout(true,0)`（`app.hpp:264`），gallery 又改成 false + `SetCardLayout(300)`（`gallery_scene.hpp:1573-1575`）。这不是 demo 概念，是"App 内置场景的两卡策略"；删掉后 App 必须把策略交给用户 root。 | 明确 App 内置场景是否还保留两卡布局；保留就等于"框架里仍有卡片" |
| 5 | "ScrollArea 字符串彻底消失" vs 规则/证据 | R24/R39/R43 的文本与 `artifacts/selftest/scrollbar_*ScrollArea*.txt` 都以该名字为验收口径。 | 同 commit 提交规则修订 + 证据迁移，否则一删就"验收记录失效" |

### 4.4 必须修改初稿的条目清单

1. **重写 §5.5**：删掉基于 `Parent()` 的 `ClipOwnerForComponent`；改为"布局期下发 clip 祖先（+ 可选 clip 栈）"，或在改 `Parent` 语义的同时迁移 `ComponentPaintsInViewport`（`host.hpp:3193-3203`）与 `VisibleInHierarchy`（`ui_component.hpp:1461-1473`）。
2. **补弹层例外**：`HasOpenPopup()` 的控件不得被裁（对齐 `host.hpp:783`、`3182-3186`）。
3. **删 §5.1 的 `verticalScrollBar_/SetScrollBar/DefaultScrollBar/EnsureScrollBars`**：改用 `ui::ScrollBar` + `ScrollBarLane`（`scroll_lane.hpp:81-116`），并写明 R36 的 lane 归属与 R38 的 reveal 时序。
4. **修 `ContentClipBounds` 公式并定义常量**：草案的 `kScrollBarWidth/kScrollBarHeight` 没有定义；按 R35/R43 取 8 时，有条的右/下应为 `bounds-2-8`（`scroll_area.hpp:99-105, 246-249`），不是 `-8`；并区分"预留带 / 内容内缩 / edgePadding"三个量。
5. **补两遍 measure 与预留条决策**（对齐 `app.hpp:1856-1875`、`host.hpp:2675-2690`），否则 R1/R48 没有可达性论证。
6. **`ArrangeChildrenInternal` 补 `scrollOffsetX`**（DRAFT:318）与横向排布路径，否则 §6 场景 6/7 无法实现。
7. **补测量协议**：per-child `preferred/stretch/min/max/Align` 由谁提供（现状在 `facades.hpp:12`/`layout.hpp:180-200`，`UIComponent` 只有 `ContentSize/MeasureHint`，`ui_component.hpp:1904-1913`）。
8. **删/改 §6 场景 8–11 与 §5.6 的树外 `App::Add(Lane)`**：弹层/悬浮件留在 owner 容器内，用 `floatingLane/popupLane` 属性 + 独立 pass（`widgets.hpp:356-358`、`host.hpp:2062-2097`、`demo_scene.cpp:102-133`）。
9. **修 §7 删除清单与 §8.1 grep 门禁**：`knob_/comboBox_` 等 8 个成员确实可直接删（`host.hpp:3340-3348`），但 `statusText_` 还在用（`host.hpp:3254-3255`）、`onGridChanged` 在 `ui_component.hpp:224-230` 而不在 host.hpp；把"必须删除的字符串"改成按文件列出，否则门禁会假通过。补上真正的大头（`Arrange`/`ArrangeCard`/`TryApplyFastSizeLayout`/`AssignClipOwners`/`RenderEngine` 段机制）。
10. **重写 §9.2/9.3**：按真实 API 给迁移面（gallery `gd::ScrollArea` + `AddSceneComponent`，`gallery_scene.hpp:1541-1570`；demo 已 `app.Root(ui::Column)`，`demo_scene.cpp:97-146`），把"30 行"改成 file 级清单与行数。
11. **修 §一 病根表与 §5.5 的 20 倍数字**：`componentClipOwners_` 不是每帧 O(N)（`host.hpp:559-568`）；删掉未验证的性能断言，改成可测口径（Debug/Release 下 clip 归属耗时、`dynamic_cast` 次数、裁剪切换次数）。
12. **补五个整节**：Layer/DComp 与跨层命中（`layer.hpp:3-18`）、诊断浮层独立 viewport（`host.hpp:1951-1973, 3270-3271`）、原生 HWND 子面板（`demo.cpp:1399-1428`）、IME/TSF 接口（`host.hpp:163,360,494`）、虚拟化与 SplitView 的"不吃 children 布局"声明（`virtual_list_view.hpp:488,768-793`）。
13. **补主题子树作用域与可见性继承**（`layout.hpp:206-222`、`ui_component.hpp:1450-1493`），否则 `Container` 变 UIComponent 后子树主题能力丢失。
14. **补 R32 现状说明**：宿主没有 `WantsTab/FocusScope`（`facades_overlay.hpp:17`、`popover.hpp:14`），迁移门禁不能假设它已绿。
15. **补"与既有规则的迁移契约"**：`ScrollArea` 名字相关规则（R24/R39/R43）与历史证据如何修订/归档（见 P2-9）。
16. **`View` 的路径要合规**：DRAFT:753 要求 `ui/components/view.hpp`，违反 R54（`include/ui/components/` 根下只允许子目录，`AGENTS.md` R54）；且 `View ≈ Overlay`（`layout.hpp:66-71` 已有 z 契约与 `BringToFront/HitTest`），建议直接扩展 `Overlay` 而不是新增类型。
17. **把"先定义 `ClipViewport` 抽象"写进第一段**：与审计结论一致——在删任何类型之前，先定义 `ClipViewport{ContentClipBounds, ScrollOffset}` + 段 key + 主题失效语义（`host.hpp:638-647, 679-694, 955-963`），否则最先坏的是时钟回跳、R27 主题裁剪和 gallery 几何，而不是"净减 1115 行"。

---

## 与审计结论的对账

> 对账对象：`docs/HOST_RENAISSANCE_AUDIT.md`（236 行，HEAD `98670b6`；仅核对初稿断言，不评架构）。本节回答主代理的 4 个问题，并在最后给出可直接合成终稿的"采纳/修正后采纳/否决 + 验收口径"。

### 对账 0 · 口径差异与一处数字更正

- 两份文档的关注点不同但互补：审计按"初稿 45 条断言逐条核对"（符合 6 / 部分 12 / 不符 23 / 未验证 4），我按"机制能否落地"组织。交叉命中：审计 H1 ≈ 我的 P0-1、H4 ≈ P1-6、H5 ≈ P2-9、H7 ≈ P0-3、H10/H11 ≈ P2-9/P2-10。
- **数字更正**：`gallery_scene.hpp` 实际 **2408 行**（`[IO.File]::ReadAllLines` 口径；我原稿写 2289 是 `Measure-Object` 在 UTF-8 无 BOM 文件上的错误计数，已改）。`demo_scene.cpp` 307 行（与审计一致）。
- 审计的 H2/H3/H6/H8/H10 是我原稿没展开的，已补成 P2-10，并写入 P0/P2/P3/P4 门禁。

### 对账 1 · 审计 23 条"不符"的逐条裁决（要求 1）

结论先行：**认同 15 条、部分认同 7 条、不认同 1 条**。分歧不在事实，而在**分类**：23 条里只有 5 条是"初稿把现状说错了"（#15 内化路径不可行、#16 路径过时、#19 契约两处写错、#20 措辞错、#22 虚构旧 API），其余大多是把"目标态/删除计划"当成"现状断言"来判"不符"——终稿若写成"初稿 23 处错误"会失真。

| # | 审计条目（不符） | 裁决 | 理由 / 反证 |
|---|---|---|---|
| 1 | 法则 1：UiHost 只认识四件事 | 认同（当前不成立） | `host.hpp:2347-2364` 具体控件别名、`3282-3286` 五个字体格式、`3337-3348` 成员；另有 5 处 `TextInput` 分支（`host.hpp:163/360/494/2930/2943`） |
| 2 | 法则 3：每个 Container 都有 `overflowX/Y` | 认同 | 全仓无 `enum class Overflow`；`scrollOffset` 只有 `ScrollView` 生效（`app.hpp:1461-1468`） |
| 3 | "没有 `ScrollArea` 类型" | 认同 | `scroll_area.hpp:18` + 公开 facade `facades.hpp:526` + host 两个别名（`host.hpp:651, 2349-2350`） |
| 4 | 法则 4：裁剪沿 `Parent()` 推导 | 认同 | 现状是查表（`host.hpp:820-823`）；且 `Parent()` 被 arrange 写成"裁剪者"（`app.hpp:1741/1823/1910/1938`、`host.hpp:2668`），连"目标态依赖 parent"都不成立（我的 P0-1） |
| 5 | 法则 5：三条 Lane | 认同 | `scene_graph.hpp:1399-1404` 是四条且无 `Default`；更关键的是绘制**不按 lane**（`host.hpp:790-810, 2057-2097`），lane 只是布局序/焦点序分组 |
| 6 | `Container` 抽象基类 + `Row/Column/View` | 认同 | `api/layout.hpp:73-76` 是值类型 facade、不继承 `UIComponent`；无 `View/Box`。补：DRAFT:753 的 `ui/components/view.hpp` 撞 R54（审计 H11，原稿漏） |
| 7 | `App::Add<T>(Lane, opts)` | 认同 | lane 由 `popupLane/floatingLane` 标志决定（`app.hpp:350-360`），无该 API |
| 8 | `UiHost::Arrange()` 三层递归 | 认同 | `host.hpp:2822-2887` 是两卡 + 单 `layout_` + 命中索引 |
| 9 | `Render()` 三次 `RenderLane` | 认同 | `host.hpp:2009-2108` 是 z 排序列表 → 诊断 pass → Popup 循环 |
| 10 | `ClipOwnerForComponent` 沿 `Parent()` 走 | 认同 | `host.hpp:820-823` 直接查 `componentClipOwners_`；且没有 `HasOpenPopup()` 例外（`host.hpp:783`） |
| 11 | 删卡片成员/API（-800） | 部分认同 | 符号仍在（`3337-3338, 2653, 2734, 2822`）属实；但这是"删除计划"，不是"现状断言"；-800 是未验证估算（`git diff --stat` 才能定） |
| 12 | 删 `EventDispatcher` 卡片分支（-120） | 部分认同 | 分支在（`host.hpp:175-228, 340-459`）属实；但该类还承担弹层捕获/焦点/滚轮/光标（`host.hpp:130-547`），删除面被低估 |
| 13 | 删 `componentClipOwners_`（-65） | 部分认同 | 表在（`host.hpp:1197`）属实；但删表必须连带改段 key 与 `SegmentClipNow`（`host.hpp:679-694, 851-857`），净成本可能**为正**，不是 -65 |
| 14 | 重写 `Arrange/ArrangeRecursive`（-120） | 部分认同 | `ArrangeRecursive` 在 HEAD 根本不存在（`git grep ArrangeRecursive` 为空），"重写"对象是虚构的；`Arrange` 仍在 `2822` |
| 15 | 静态段滚动重放内化到 Container（-60） | 认同（实质错误） | `ui::Container` 不是 `UIComponent`、没有 `Render`，无法"内化"；段 key 的 `clipOwner/recordedScroll/recordedClip/cacheGeneration` 会丢（`host.hpp:679-694`）。这是初稿最大的设计空洞（与审计 §1.6 一致） |
| 16 | 删 `scroll_area.hpp` 整个类（-200） | 部分认同 | 类仍在（对）；但初稿路径 `ui/components/scroll_area.hpp` 过时（实际 `data/scroll_area.hpp`），且公开 facade 在 `facades.hpp:526`；应写"路径错 + 两份类型" |
| 17 | 删 `LeftCard/RightCard` lane（-25） | 部分认同 | 计划非断言；两条 lane 仍在且是布局序来源（`host.hpp:2391-2395`） |
| 18 | 新增 `view.hpp` 定义 `class View` | 认同 | 未实现；且撞 R54（见 #6） |
| 19 | 8.1 `host.hpp` 不得出现旧字符串 | 部分认同 | 作为"目标契约"当前不满足是必然，不是错误；但契约本身有两处错：`onGridChanged` 在 `ui_component.hpp:224-230` 不在 host.hpp；`statusText_` 仍在用（`host.hpp:3254-3255`），不能列入"必删" |
| 20 | 8.2 必须保留 `Lane::Default/RenderLane/ArrangeTopLevel` | 认同 | 三个符号都不存在（`scene_graph.hpp:1399-1404`；host 全文无 `RenderLane/ArrangeTopLevel`），"保留"应改"新增" |
| 21 | 8.7 `ScrollArea` 字符串彻底消失 | 认同 | 多处引用（`scroll_area.hpp`、`facades.hpp:526`、`gallery_scene.hpp:1541`、`src/*_test.cpp`）；且撞 R24/R39/R43（我的 P2-9） |
| 22 | demo/gallery 旧写法是 `app.Add<ScrollArea>()` + `SetCardSurfaces` | 认同（真事实错误） | demo 已用 `app.Root(ui::Column/Row/ScrollView/Overlay)`（`demo_scene.cpp:97-146`）；gallery 调的是 `host_.SetCardSurfaces`（`gallery_scene.hpp:1570`）；`App` 无该 API |
| 23 | demo/gallery 依赖 ScrollBar Lane | **不认同（非初稿断言）** | 初稿全文没有 ScrollBar Lane 概念（`DRAFT:119-141` 的 Lane 表只有 Default/Floating/Popup，Lane 之外没有滚动条 lane）。这条来自评审任务清单，应记"覆盖缺口（审计 H7 / 我的 P0-2）"，不应计入"初稿不符"的 23 条——它改变了 45 条的分母 |

**对账 1 的净结论**：真正"初稿陈述与代码不符"的是 #15（内化路径不可行）、#16（路径过时）、#19（契约两处写错）、#20（"保留"应为"新增"）、#22（虚构旧 API），共 5 条；其余 17 条是"目标态未实现 / 删除计划未执行"，属于**待办**而不是**错误**；#23 是口径争议（非初稿断言）。终稿建议写："45 条中符合 6、部分 12、不符 23（其中目标态待办 17 / 事实错误 5 / 口径争议 1）、未验证 4"，不要笼统写"23 条不符"。

### 对账 2 · 审计 Top10 风险覆盖（要求 2）

| # | 审计风险 | 我的覆盖 | 原稿漏项 | 实现时必须怎么防（可验收） |
|---|---|---|---|---|
| 1 | 静态段归档 / 时钟不跳变 | P1-6 | 未提 `clock_flip.txt` | 段 key = `(clip 链, recordedScroll, recordedClip, recordedCacheGenerations)`；每阶段跑 `clock_flip.txt` + 段重建数不增 |
| 2 | R27 主题裁剪 | P0-1、P1-4、P2 门禁 | 漏 `ui_theme_window_test.cpp:229` 的 `dynamic_cast<ScrollArea>` | 该测试改走 `ClipViewport` 接口；`theme_clip_regression.txt` + `theme_clip_gallery.txt` 同时绿 |
| 3 | gallery 双卡几何/滚动/命中 | P2-7、P4 | 证据名不精确 | 先录 `gallery_auto_release_final.txt` 基线（card=24..671 / viewport=26..669 / split rightBorder=0），每阶段 diff=0 |
| 4 | ScrollBar 唯一实现与像素 | P0-2、P3 | 漏 `scrollbar_visual.txt`/`scrollbar_color.txt` | 四份证据（single_source / visual / color / layer）同时绿；`classCount=1` 与 `diff_px=0` 一起看 |
| 5 | 滚轮/点击/拖拽捕获 | P2-8.5 只列未析 | **是** → 补 P2-10.1/2 | 滚动容器 `ZIndex()>0` 且自带滚轮/捕获；host 兜底保留一版；验收滚轮三态命中 id + R34 ≤1px |
| 6 | demo band + 原生面板 + 菜单 | C8、P4 | 未提 `MenuBarHost` 路由断言 | 三条断言分列：`hostViewport.left==panelW`、`overlayViewport.top==caption`、`dynamic_cast<MenuBarHost*>` 命中；`demo_regress.txt` |
| 7 | Popup 顺序与脏账 | C6、P0-3 | 未提 `AcknowledgeCulledDraw` | Popup pass 保留 `PopupOrder` + 画完清脏；`idle_redraw.txt` + 弹层压诊断截图 |
| 8 | `AnimationRuntime` 单例多 App | **无** → 补 P2-10.3 | **是** | `Bind` 不得清全局（`animation_backend.hpp:689`）；按 App 分区/引用计数；`multi_app.txt`（**当前缺失**）+ `animation_capacity.txt`（**当前缺失**）→ P0 先补 |
| 9 | 嵌套滚动 / 单裁剪框 | P0-1.5 | 未给嵌套用例 | clip 栈写进段 key；用例：卡片内 ScrollView 滚到 100% 时外层视口外像素=0（R27 同口径） |
| 10 | API/测试面（facade/R54/三测试） | P2-9 部分 | 漏三个测试文件与 R54 | 三测试改 `ClipViewport`；`View` 放 `components/primitives/` 或复用 `Overlay`；验收 `git grep` 门禁 + 三测试绿 |

### 对账 3 · 三处冲突的裁决（要求 3）

**3.1 `Container::ArrangeChildren(LayoutBase&)` 与 host 单 `layout_` 是否自相矛盾：是，双重矛盾。**

- 所有权矛盾：DRAFT:209 让 `UiHost` 持一个 `layout_`（"用户注入的策略"），DRAFT:256 又让每个 `Container` 的 `ArrangeChildren(LayoutBase&)` 接收一个 `LayoutBase`。两个所有者，谁决定布局没有定义。
- 能力矛盾：`LayoutBase::Arrange` 的签名只有 `(items, bounds, dpiScale, scrollOffset)`（`layout.hpp:12`），没有 measure、没有 per-child preferred/stretch/min/max/align、没有横向 offset；而现有 `ColumnArrange/RowArrange/ScrollArrange` 全靠这些（`app.hpp:1659-1922`）。
- 裁决：**修正后采纳**，二选一写死：方案 A（host 单 `layout_` + Container 负责递归，我 §4.1 A）或方案 B1（Container 各持 policy，但必须先新增 `MeasureContext` 与 `scrollOffsetX`）。验收：`src/layout_repro.cpp`/`src/app_scene.cpp` + gallery 19 页 diff=0。

**3.2 `ContentClipBounds()` 写死 `kScrollBarWidth`/`2.0f` 与 R35/R43 冲突：成立，且是两个错。**

- 常量未定义：DRAFT:280-284 的 `kScrollBarWidth/kScrollBarHeight` 全文没有值；按 R35/R43 取 8 时，右/下应为 `bounds-2-8`，草案写 `-8`，丢 2px 内容内缩（现有 `scroll_area.hpp:99-105, 246-249` 是 2 + 8 两段）。
- 口径不统一：仓库自己也有一处不一致——`ScrollArrange` 用 `kScrollbarGutter=18`（`app.hpp:1843`），`ScrollBar::ReserveExtent()` 是 8（`scroll_bar.hpp:50,142`）。终稿必须选一个（建议 8 + 2 inset，18 只作历史注释）。
- 裁决：**必须修改**。写成三个独立量：`inset(2) / reserve(ReserveExtent(), 有条才加) / edgePadding(2)`；验收 `scrollbar_color.txt`、`scrollbar_visual.txt`、R35 的 `scrollbar_reserve_*`。

**3.3 删 `ScrollArea` 与 R24/R36/R38/R39/R40/R41/R42/R43 的冲突面：比审计列的更大，但结论一致。**

- 审计给的是"公开 facade + 3 个测试 + R24/R39 + R54"；我补的是"R36/R38/R41/R42/R43 + 表面/2px 内缩/命中几何/条带宿主"。
- 合并后的冲突面（可量化）：**8 条规则**（R24/R36/R38/R39/R40/R41/R42/R43）+ **1 个公开 facade**（`facades.hpp:526`）+ **3 个测试文件**（`ui_theme_window_test.cpp:229`、`scrollbar_controls_test.cpp:1478/1482/1518/1588-1605`、`widgets_smoke.cpp:47`）+ **4 份证据**（`scrollbar_single_source/visual/color/layer`）+ **gallery 像素基线**。
- 裁决：**修正后采纳**（不是"删类型"，而是"降级为内部实现 + 保留 facade 一个 release + 规则修订 + 测试参照替换"四件事同 commit）。验收：`git grep "class ScrollBar"` 仍 1 处、`scrollbar_single_file.txt classCount=1`、三测试改后绿、R39 `diff_px=0`。

### 对账 4 · 可直接合成终稿的结论（要求 4）

| 议题 | 建议 | 验收口径（数字 / 证据文件） |
|---|---|---|
| 总方向（纯引擎 + 原语 + demo 1:1） | **采纳**（作为方向，不按本稿实现） | R1 三态 `<3ms over=0`；R48 静止零重绘；gallery 19 页 `diff=0`；`demo_regress.txt` |
| 三条"树外" Lane | **否决** | 保留 `floatingLane/popupLane` + Layer；gallery z 序截图；`idle_redraw.txt` |
| `Overflow{Visible,Hidden,Scroll,Auto}` | **修正后采纳**（补 reserve/inset/reveal/alwaysVisible/弹层例外） | `scrollbar_*` 全套 + `theme_clip_gallery.txt` |
| 滚动条进 Container children / `DefaultScrollBar` | **否决** | `scrollbar_single_*`、`scrollbar_layer.txt`、`scrollbar_fade_*`；`classCount=1` |
| `ClipOwnerForComponent(Parent())` | **否决**（改 clip 祖先 + 栈） | `theme_clip_gallery.txt`（20×3 越界=0）、`gallery_19pages` |
| 每容器 `LayoutBase` | **修正后采纳**（先 B1 测量协议） | `shadcn` parity `diff_px=0`；`gallery_19pages`；`layout_repro` |
| 删 demo 成员/字体格式 | **采纳**（保留 `statusText_`、`captionFormat_`） | `git grep` 门禁 + 双配置 |
| `ScrollArea` 彻底消失 | **修正后采纳**（降级 + facade 一版） | 三测试绿 + R39 + R24 规则修订 |
| `App::Add(Lane)` | **否决** | R55 popup 顺序 + R7 弹层压诊断 + `idle_redraw.txt` |
| "约 30 行迁移" | **否决**（改 file 级清单） | `demo_scene.cpp` 307 行 / `gallery_scene.hpp` 2408 行清单 |
| 新增 `view.hpp` | **否决**（R54 + 与 Overlay 重复） | R54 `git grep` 门禁 |

**给终稿的一句话建议**：*方向采纳、本稿三机制否决、按 §4.2 五阶段推进；第一步只做"与类型无关的 `ClipViewport` 抽象 + 段 key/主题失效语义 + 三个测试参照替换"，在这一步绿之前不删任何类型。*

---

## 附录 A · 逐场景覆盖矩阵（要求 1）

| 现有场景 | 现覆盖机制（file:line） | 草案覆盖？ | 缺口 |
|---|---|---|---|
| caption band / 菜单 | `Overlay` 容器 + `floatingLane` + 显式 bounds（`demo_scene.cpp:102-133`）；band 拖拽/HTCAPTION 在 platform（R7） | 部分 | 草案把 band 放 Default 参与布局，会改变 z 与绝对 bounds；DWM 三键本就不该由引擎画，需在文中声明为 platform 责任 |
| DWM 三键保护 | 平台 `platform/dwm.hpp` + `DWMWA_CAPTION_BUTTON_BOUNDS`（R14） | 不涉及 | 草案未声明"引擎不画三键"，容易被误读为 lane 要负责 |
| 诊断浮层 | 独立 pass + 独立 viewport（`host.hpp:1951-1973, 2420-2463, 3270-3271`） | **否** | 见 C7；且 `DiagnosticsOverlay` 无 Options 构造（`host.hpp:1240-1242`） |
| 左侧原生 Win32 面板 | 子 HWND（`demo.cpp:1399-1403`）+ viewport 左边界（`demo.cpp:1425-1428`） | **否** | 三条 lane 覆盖不了子 HWND（C8） |
| Popup lane | `popupLane` 属性 + 第二 pass + `popupOrder_`（`widgets.hpp:358`、`host.hpp:2062-2097`、`ui_component.hpp:1400-1438`） | 名义 | 树外化破坏主题/可见性/R55（P0-3、C6） |
| ScrollBar 独立 lane | `ScrollBarLane` + `HostLayer`（`scroll_lane.hpp:81-116`、`layer.hpp:17`） | **否** | Container 子组件方案（P0-2、C3） |
| 虚拟列表 1M 行 | `VirtualListView` 行池/RowView（`virtual_list_view.hpp:488,768-793,843-849`） | **否** | Container children 全量布局不可虚拟化 |
| TreeView | `virtual_list_view` + Row 组合（R25） | **否** | 同上 |
| SplitView | 自有 pane 布局 + `grabOffset`（R22/R34，`split_view_facade.hpp:599`） | **否** | 变 Container 子类会撞 SizeHint 优先/8DIP 命中/一帧一次 Arrange |
| Canvas / Layer | `canvas_layer.hpp`、`HostLayer`（`ui_component.hpp:1445-1448`）、跨层 z 命中（`layer.hpp:17-18`） | **否** | 草案 3 lane 与 Layer 正交，全文未提 |
| 输入捕获 / 命中索引 | `EventDispatcher`（`host.hpp:130-547`）、`CapturePointer`（`ui_component.hpp:1919-1943`）、`RebuildHitIndex`（`host.hpp:2889-2903`） | 一行 | 无设计（P2-8.5） |
| 动画槽 | `UIAnimationSystem` + 可增长 Runtime（R26） | 名义 | Container 变 UIComponent 会给每个容器新增 3 个 hover/press/focus 槽位，需评估 R26 预算 |
| 主题 | `Container::theme` 子树作用域（`layout.hpp:206-222`）+ `ThemeDrawScope`（`host.hpp:871-874, 2090-2091`） | **否** | P2-8.6 |
| 静态段缓存 / renderCache 代数 | `clipOwner+recordedScroll+recordedClip+cacheGeneration`（`host.hpp:679-694, 933-986`） | **否** | P1-6 |

## 附录 B · 关键事实速查（本评审引用）

| 事实 | 位置 |
|---|---|
| host 只认扁平列表 + 一个 LayoutBase 的设计声明 | `layout.hpp:5-7`；`app.hpp:183-199` |
| parent 被 arrange 写成 clipOwner | `app.hpp:1741,1823,1910,1938`；`host.hpp:2668` |
| 弹层控件不裁 | `host.hpp:783, 3182-3186` |
| clip 归属只在变化时重建 | `host.hpp:559-568`；`1197-1200` |
| 段 key 三件套 | `host.hpp:679-694, 933-986, 1001-1039` |
| 裁剪切换 3.18ms 历史 | `host.hpp:1014-1031` |
| 滚动条唯一实现/几何 | `scroll_bar.hpp:44-50, 70, 142` |
| 滚动条独立 lane | `scroll_lane.hpp:12-13, 81-116` |
| 卡片表面/内容内缩/命中几何 | `scroll_area.hpp:32-35, 91-105, 118-131, 233-241, 246-249` |
| demo 已是 Container 树 | `demo_scene.cpp:97-146` |
| gallery 仍是 ScrollArea + VerticalStackLayout | `gallery_scene.hpp:1541-1576, 1603, 1647, 1722, 2204, 2395-2396` |
| gallery lane 调用点 4 处 / `AddSceneComponent` 共 12 处 | `gallery_scene.hpp`（`Lane::LeftCard/RightCard` 于 1603/1647/1722/2204；`AddSceneComponent` 计数 12） |
| 弹层 flag / 悬浮 flag | `widgets.hpp:356-358`；`app.hpp:350-359` |
| Layer/跨层命中 | `layer.hpp:3-18` |
| 原生面板与双 viewport | `demo.cpp:1399-1403, 1418-1441` |
| IME 依赖 TextInput 具体类型 | `host.hpp:163,360,494,2930,2943,2952` |
| FocusScope 缺失自述 | `facades_overlay.hpp:17`；`popover.hpp:14` |
| 命中索引要求 `z>0`（卡片 z=0 不进索引） | `scene_graph.hpp:1060`；`gallery_scene.hpp:1543,1553`；`app.hpp:308,314` |
| 卡片滚动/捕获旁路 | `host.hpp:175-199, 340-350, 452-459`；`scroll_area.hpp:162-166` |
| `AnimationRuntime` 单例 `Bind` 清全局 | `host.hpp:1419`；`animation_backend.hpp:689` |
| 诊断 HUD 进程级静态缓存 | `host.hpp:2432-2436, 2441-2442` |
| 三个测试仍以 `ui::ScrollArea` 为参照 | `ui_theme_window_test.cpp:229`；`scrollbar_controls_test.cpp:1478,1482,1518,1588-1605`；`widgets_smoke.cpp:47` |
| R54 只允许 `components/` 子目录 | `AGENTS.md` R54；DRAFT:753 的 `ui/components/view.hpp` 违反 |
| R50/R31/R26 证据缺失 | `idle_audit.txt`、`multi_app.txt`、`animation_capacity.txt` 均不存在 |

## 附录 C · 未验证项

1. **性能数字**：未构建、未跑 R1 三态；DRAFT:487 的 "100μs→5μs" 与"快 20 倍"无法复现，标"不可信/未验证"。
2. **工作区证据**：`git status` 有多处 `artifacts/selftest/*.txt` 未提交修改，引用的 `pass=1` 可能与 HEAD 不一致；未逐个 diff。
3. **`split_accept.txt` 当前尾部为 `pass=0`**（工作区），说明既有验收并非全绿；未调查原因（与本评审主题无关，但 P4 门禁不能默认它绿）。
4. **嵌套 clip 现状**：未做运行时验证"卡片内 ScrollView 的 clip 是否真的取最近 ScrollArea 而非卡片"；结论来自 `host.hpp:766-775` 的 map 覆盖顺序推导，若与实际不符请以实测为准。
5. **`Container::theme` 与 RenderEngine 的交互**：只读了代码路径，未验证主题切换 20 次后 clip 归属（`theme_clip_gallery` 记录为工作区版本）。
6. **审计 45 条的分类口径**：我对 23 条"不符"的再分类（事实错误 5 / 目标态待办 17 / 口径争议 1）基于逐条读码，未与审计作者逐条对齐；若审计坚持"不符"的字面含义，终稿应采用"事实错误 / 待办"两栏而不是删掉任何一条。
7. **多窗口与动画容量无基线**：`artifacts/selftest/multi_app.txt`、`animation_capacity.txt` 都不存在，审计 Top10 #8 与 R31/R26 的验收目前无可引用基线；P0 必须先补，否则"防住 AnimationRuntime 单例"没有可判定的门槛。