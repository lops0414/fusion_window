# 架构 v2：重大变更论述（ASCII 版）

> 状态：v1（`0cb699c`）→ v2（进行中）。本文是**变更后的整体架构**，不是提案。
> 约束基线：R15 每帧 <3ms（Release/Debug 都给数字）、R27 多线程无锁属性、R29 属性即成员、
> R30 DWM 收进 App、R31 Layer 模型、R32 无头是能力、测试必须真实窗口。

---

## 0. 一页总览

```
                ┌──────────────────────────────────────────────────────────────┐
                │                        用户代码（App 层）                     │
                │   ui::App app({.title,.size});                               │
                │   app.Root(Column{...}).Add<Button>({.text=L"OK"})           │
                │   app.title = L"…";  app.frame = FrameStyle{...};            │
                │   widget.text = L"…";   widget.OnClick([]{...});             │
                └───────────────┬──────────────────────────────────────────────┘
                                │  只有这几类：App / 容器 / facade / 属性 / 事件 / Layer
        ┌───────────────────────┴───────────────────────────────────────────┐
        │                          ui:: 公开头（薄）                         │
        │ app.hpp  widgets.hpp  events.hpp  layout.hpp  theme.hpp  canvas.hpp│
        │ property.hpp  title_bar.hpp  menu_bar.hpp  layers.hpp             │
        └───────┬───────────────────────┬───────────────────────┬───────────┘
                │                       │                       │
   ┌────────────┴───────────┐ ┌─────────┴──────────┐ ┌──────────┴─────────────┐
   │  SceneHost (detail)    │ │ WidgetCell 管线     │ │ Layer/合成 (detail)     │
   │  控件树/布局/命中/缓存  │ │ 无锁属性 → 帧首提交 │ │ swapchain+DComp visual │
   └────────────┬───────────┘ └─────────┬──────────┘ └──────────┬─────────────┘
                │                       │                       │
   ┌────────────┴───────────────────────┴───────────────────────┴───────────┐
   │                        platform::detail（唯一系统入口）                 │
   │ ui_window.hpp   dwm.hpp   dcomp.hpp   dxgi.hpp   text_service.hpp(TSF)  │
   │ 建窗/消息循环/黑色 hack/边框命中/swapchain/输入/IME/销毁顺序            │
   └────────────────────────────────────────────────────────────────────────┘
```

---

## 1. 变更前 vs 变更后

| 维度 | v1（0cb699c） | v2（现在） |
| --- | --- | --- |
| 入口 | `RunUiWindow` + `UiWindowHooks` + 自己建 host | `ui::App` 一个门面；hooks 只在需要接管时传 |
| 加控件 | `std::make_unique<detail::Xxx>(8~15 个参数)` + `AddPage(id, c, h, focusable)` | `form.Add<ui::Button>({.text=L"OK"})`（聚合初始化 + facade） |
| 状态 | 裸 `T value_` + `SetXxx()/Xxx()` | `Property<T>`（任意线程无锁写、隐式读、比较、`std::format`） |
| 线程 | "事实多线程，但没有契约" | `docs/THREADING.md` 的契约矩阵 + WidgetCell 两层 |
| 窗口边框 | 各 app 自己 `DwmExtendFrameIntoClientArea` + 自己 `WM_NCHITTEST` | `app.frame` 属性；`platform/dwm.hpp` 唯一入口；System/Frameless 两模式 |
| 绘制层次 | 一个窗口一个 swapchain | Layer = swapchain+visual；窗口=Layer 0；Canvas 可以是 Layer，层上还能放控件。**System/Chrome 窗口只有一个 swapchain，且矩形 = band（标题+菜单二合一，x∈[0,DWM 三键左边界]、y∈[0,band 高]）**；客户区内容不走 swapchain；三键矩形不归任何 visual 覆盖（详见 R60/R59 与 `docs/CHROME_SWAPCHAIN.md`） |
| Canvas | 无 | 与 Web Canvas 2D 一比一对齐；Composited / Swapchain 两模式 |
| 事件 | 各控件自己写 `OnPointerDown` | `OnXxx` 矩阵（含拖拽/指针捕获），冒泡 + bool 消费 |
| 布局 | 固定高度写死 | 流式 + `PreferredHeight(availableWidth)` → 内容驱动 SizeHint（8b 已落地：TextBlock 行数 / TextInput 多行 / ImageFrame 比例；显式高度优先） |
| 无头 | 无 | `headless` **能力**（导出/素材），验收仍必须真实窗口 |
| 验收 | 抓屏 + 前台门禁 | 仍是真实窗口（R32），但入口统一后能跑两个终极 App |

---

## 2. 所有权与生命周期

```
App ──拥有──► PlatformWindow(platform)        一个进程一个窗口（现阶段）
 │                  └─ HWND / D3D device / DComp device
 ├──拥有──► SceneHost(detail)                 控件树、布局、命中、静态段缓存
 │              └── 拥有────► WidgetCore × N
 │                              ├─ 原子 state/generation
 │                              ├─ WidgetCell（跨线程 inbox）
 │                              └─ SignalHub（无锁订阅）
 ├──拥有──► Layer{0..n}                        每个 = swapchain + visual
 │              └── 指向────► 属于该层的控件（层内坐标）
 └──拥有──► Theme（不可变值）

WidgetHandle ──shared_ptr──► WidgetCore     （句柄可拷贝、任意线程；控件删了句柄仍安全）
Connection   ──shared_ptr──► SlotToken      （句柄语义：析构不断开；ScopedConnection 才 RAII）
```

要点：

- `detail::UIComponent`（老控件）**不直接暴露**；facade 组合它，`WidgetCore` 包住 facade 的可变状态。
- 控件销毁：`state = Dead` → 从树摘除 → 帧边界回收；**在飞的句柄**看到 `Dead` 后写属性是 no-op（断言在 Debug 下报）。
- 层销毁顺序（违反会崩）：`visible=false` → detach visual → 释放 swapchain/target → 处理层内控件 → 最后拆 Layer 0。

---

## 3. 属性管线（v2 的核心）

```
任意线程                     场景线程（帧首）                    渲染线程（帧内）
────────                     ────────────────                    ────────────────
w.text = L"abc"
   │
   ├─≤8B: atomic<T>.store ──┐
   └─>8B: seqlock 双槽       │  ① drain WidgetCell(脏)
      写奇数→写槽→写偶数     ├─►② Property<T> = 快照值（普通赋值）
                            │  ③ dirty.exchange(false)
                            │                              ─► ④ 读 Property<T>（普通引用）
                            │                                  零原子、零锁、可缓存
                            └─ 结构变更队列(MPSC)：Add/Remove 也在帧首合并
```

- **写方**：一次原子 store / seqlock 发布 + 原子置脏；**不碰场景结构、不重排、不重建命令列表**。
- **读方（渲染）**：读的是 `Property<T>`，就是普通成员访问 —— 3ms 预算不受并发影响。
- **可见性**：写后**下一帧**生效；同线程连续写最后一个生效；两线程竞争写 = 最后完成发布者生效。
- **多写者**：seqlock 用**写者令牌 CAS**（不许两个写者同时进奇数区，否则读者可能读到混合值却 `s1==s2`）。
- **读者有界重试**：最多 3 次，失败回落上次快照 —— 绝无界自旋（写者被抢占时自旋会计入 R15）。
- 文本（`TextInput::text_`）例外：R23 单副本 + `textMutex_`，渲染线程等待 ≤ 一次读写替换量级。

---

## 4. 事件管线

```
裸输入（平台线程）                 场景线程                          用户回调线程
─────────────────                 ────────                          ────────────
WM_LBUTTONDOWN/MOUSEMOVE ──┐
WM_KEYDOWN/WM_CHAR        ─┤
WM_MOUSEWHEEL             ─┤  ① 坐标换算（DPI/层内坐标）
WM_CONTEXTMENU            ─┼─►② 命中测试（按层 z 从上到下）
TSF 文本通知（TSF 线程）  ─┘   ③ 冒泡：目标 → 父 → 根
                                ④ 第一个返回 true 的消费掉
                                ⑤ 回调在**触发它的线程**上执行，且**不持任何 GUI 锁**
                                    └─► 用户 lambda（可改属性、可 Disconnect 自己）
                                        └─ 需要切帧线程时：ui::Post<E>(handle, ...)
```

- 事件矩阵见 `docs/EVENTS.md`；**拖拽**走指针捕获（`CapturePointer`/`ReleasePointer` + `OnDragStart/OnDrag/OnDragEnd`），
  捕获期间移出控件仍发给捕获者（FreeCell 拖牌跟手就靠它）。
- 订阅表无锁（原子链表 + 世代号）；`Connection` 句柄语义（析构不断开），`ScopedConnection` 才 RAII。
- 控件销毁时所有 `Connection` 自动失效；`Disconnect()` 变成 no-op。

---

## 5. Layer 与合成

```
窗口（Layer 0：主 swapchain）
├─ visual(Layer 0)
│    ├─ 普通控件（绘制进 Layer 0 的命令列表）
│    └─ Canvas(Swapchain) ─► Layer 1（自己的 swapchain + visual）
│                              ├─ canvas 的 2D 内容
│                              └─ 挂在该层的控件（HUD/小地图/按钮）
└─ visual(Layer 2) ─► 另一个 Swapchain Canvas

合成：DComp visual 树按 layer.z 从下到上；不可见层跳过绘制与 Present。
预算：sum(layer.drawMs) + 同步开销 ≤ 3ms；每层单独打印 `layer: id= mode= draw= present=`。
同步：主帧 Present 前只等**本帧已提交**的层（超时 1ms 用上一帧），不许无限等（R23）。
```

- `CanvasMode::Composited`：不是 Layer，画进宿主层命令列表（走静态段缓存）。
- `CanvasMode::Swapchain`：是 Layer，**该层上可以继续 `Add<控件>`**；两模式切换整层迁移，保留最后一帧不闪白。
- 命中测试仍走场景树，跨层按 z 派发；拖拽可跨层（`app.layerAt(point)`）。

---

## 6. 窗口边框（System / Frameless + 黑色 hack）

```
WindowFrame::System（默认，demo 就是这种）
┌──────────────────────────── DWM 画 ────────────────────────────┐
│ [标题]                                    [─][□][×]  ← DWM 三键 │
├────────────────────────────────────────────────────────────────┤
│ 客户区（我们画）                                                │
│   黑色 hack：类背景刷黑 + SetWindowTheme(hwnd,L"",L"")          │
│   NCCALCSIZE/NCACTIVATE 透传 DefWindowProc；NCHITTEST 也透传      │
└────────────────────────────────────────────────────────────────┘

WindowFrame::Frameless + customCaption（只有这种才自绘）
┌────────────────────────────────────────────────────────────────┐
│ [ui::TitleBar]  标题        [MenuBar]        [─][□][×]  ← 控件   │
├────────────────────────────────────────────────────────────────┤
│ 客户区（我们画）                                                │
│   命中：platform/dwm.hpp 统一返回 HTCLOSE/HTMAXBUTTON/HTLEFT…   │
└────────────────────────────────────────────────────────────────┘

platform/dwm.hpp::ApplyFrameStyle()：唯一 DWM 入口，幂等（目标值没变就不调）
  ⚠ 坑：DwmExtendFrameIntoClientArea(margins=0) 也会切合成路径，Debug 实测 +0.2~0.5ms
```

---

## 7. Canvas：两种模式、同一份命令

```
用户：canvas.ctx.beginPath()/arc()/fill()/fillText() …（与 Web Canvas 2D 一比一）

Composited                     Swapchain
──────────                     ─────────
命令 → Layer 0 命令列表          命令 → Layer 1 自己的 swapchain
      ↓                              ↓
静态段缓存（变化就重录 #1/#2）     独立 Present（可与主帧不同节奏）
无额外表面                        多一层合成
两模式同画面 → pixel-diff ≤ 2/255（同 seed、同 DPI、同虚拟时钟）
```

---

## 8. 无头：能力，不是测试手段

```
headless=true
   ├─ 不建 HWND / DComp visual / swapchain
   ├─ Layer 语义不变：各层渲到离屏纹理 → 按 z 合成 → app.image / SaveFrame(png)
   ├─ 虚拟时钟：app.now / app.timeStep / app.Advance(frames)（控件禁止取墙钟）
   └─ 用途：导出图片、无桌面环境产素材
        ✗ 不作为验收证据（R32）：DWM/DPI/TSF/焦点/Present/销毁顺序这些只在真实窗口里出现
```

---

## 9. 线程契约矩阵（摘要）

| 操作 | 允许线程 | 同步机制 | 最坏阻塞 |
| --- | --- | --- | --- |
| 读/写属性 | 任意 | 原子 load/store（>8B seqlock） | 一次原子操作 |
| 读文本 / 区间写文本 | 任意 | `textMutex_`（R23 单副本） | 一次读写替换量级 |
| `Add`/`Remove` | 任意 | MPSC 入队，帧首合并 | 入队 O(1) |
| 订阅/退订 | 任意 | 原子链表 + 世代号 | 一次原子操作 |
| 布局/尺寸查询 | 任意 | 已提交快照 | 一次快照读 |
| 回调执行 | 触发线程 | 不持锁 | 0 |
| DWM/窗口操作 | 属性任意线程写，DWM 在窗口线程执行 | 帧边界提交 | 一次 Post |

---

## 10. 预算与验证

```
每帧 ≤ 3ms（线程 CPU，Release + Debug 都要报）
  ├─ Layer 0 绘制（静态段缓存命中时 ~0.6-0.9ms）
  ├─ 各 Swapchain Layer 绘制（各自 Begin/EndDraw，单独记账）
  ├─ 帧首提交（WidgetCell drain + 结构变更合并；判据 ≤0.15ms 涨幅）
  └─ 同步开销（只等本帧已提交的层，超时 1ms）
验证：真实窗口；gallery 17 页 + 滚轮 + 切页；peakMs/wallPeakMs/over；关窗 <2s
```

---

## 11. 迁移阶段（v1 → v2）

```
v1  0cb699c  旧入口（host/demo/gallery/ui_window/gallery_scene 并存）
 │
 ├─ v2(1/6)  影子层 App/Theme/Widgets/Events/Layout + ui_hello
 ├─ v2(1/6b,c) Connection 语义定稿、Debug 自检、TextInput 60、ScopedConnection
 ├─ v2(2/6)  gallery:catalog（17 页数据表）
 ├─ v2(3/6)  gallery/demo 入口经 App + R29 属性化
 ├─ v2(3b/6) R30：platform/dwm.hpp + App::frame（System/Frameless）
 ├─ v2(4/6)  WidgetCell 无锁属性 + 帧首 commit
 ├─ v2(5/6)  24 控件 facade + 无锁订阅 + Post；M1：demo 改 hello 写法
 ├─ v2(5c/6) M1b：MenuBar 控件化（demo 有边框，三键归 DWM）+ Frameless 示例
 ├─ v2(5b/6) 事件矩阵（含拖拽/指针捕获）
 ├─ v2(6/6)  M2：gallery RowSpec + 删旧入口
 ├─ v2(7/6)  Canvas（Composited / Swapchain）
 ├─ v2(7b/6) 无头能力（仅自测，不作验收）
 ├─ v2(8/6)  SizeHint → 富文本 run → Overlay/z-order
 ├─ v2(9/6)  终极验收 1：Markdown 编辑器
 └─ v2(10/6) 终极验收 2：空当接龙  ──► tag v2
```

---

## 12. 已知风险与未决

1. **`Property<T>` 全量替换的编译面**：`Get()` 返回 `const T&`、`ValueRef()` 返回 `T&`，150+ 处绑引用；
   所以 v2 用"WidgetCell 写侧 + 帧首 commit"两层，而不是把 `Property` 直接做成 seqlock。
2. **Debug 峰值已贴基线**（2.43 / 2.10）：帧首 commit 与多线程压测后必须重新量，涨超过 0.15ms 就查遍历成本。
3. **SizeHint 会牵动布局/命中/静态段缓存**，是第 8 步最大的不确定项，需单独压测。
4. **Layer 的数量与 Present 节奏**：多 swapchain 会带来多份 Present 开销，R15 是"所有可见层之和"，
   需要一条"层数上限/合并策略"的实测结论（暂定：可见层 >3 时警告）。
5. **富文本 run 的区间命中**：链接点击与选择需要 run 级几何，现有 `TextInput` 的布局缓存要扩展，别复制文本（R23）。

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

### 13.1 补充裁定：嵌套容器归 facade 树，host 只认扁平绘制列表（2026-11-08）

**问题**：`Row` 这种"容器里套控件"的结构如果让 host 知道，就会把 Column/Row/Grid 的
布局逻辑复制进 `UiHost::ArrangeCard`，以后每加一种布局都要改 host。

**裁定**：

1. 引入 `Container`（facade 层）：拥有 `std::vector` 子项（控件 facade / 子容器）+ 一个
   **布局策略**（Column / Row / ScrollView / Overlay）。`App::Root(...)` 返回根 Container，
   子容器用 `form.Add(ui::Row{...})` 这类重载创建并返回自己的 `Container&`。
2. `App` 只把**根 Container** 交给 `SceneHost`。`Arrange` 变成递归：
   `container.Arrange(rect)` → 依次问子项 `PreferredHeight/PreferredWidth/stretch` →
   给每个子项分配 rect → 子容器自己继续 `Arrange`。布局策略只决定"谁拿哪块 rect"，
   **不碰绘制**。
3. **绘制顺序 = facade 树的 DFS 展开**。host 里维护的仍是扁平组件列表（顺序按树序，
   在 `Add` 时展开；结构变更只在 Run 之前），静态段/缓存模型不变。`Overlay` 的
   `BringToFront` 通过 `zIndex`（vector 末尾 = 最高 z）生效，同样不需要 host 特判。
4. **命中测试**仍走 host 的 hit index + z 序；容器自身不建命中几何（ScrollView 除外，
   它的 `ScrollArea` 组件本来就有）。
5. `ScrollView` = 容器 + `detail::ScrollArea`（裁剪/滚动条/滚轮）+ `scrollOffset`；
   内容高度 = Σ 子项 `PreferredHeight()` + gap；子项 `parent` 指向自己的 `ScrollArea`，
   这样 host 现有的 `componentClipOwners_` 会自动把子项裁到滚动视口里。
6. **host 不知道 Column/Row 的区别**：只调用 `LayoutBase::Arrange` 与扁平列表。
   以后加 Grid/GridBag 只写新的布局策略，不改 host。这是本条裁定的验收口径。

### 13.2 5d 落地：App(config, hooks) 组合模式

- `App(config, hooks)` **不设** `hooks.buildHost` 时，App 拥有场景：内部建
  ShadowHost + 根 Container，`Root()/Add<T>()` 可用。`hooks` 只承载平台胶水
  （`d2dFactory`、TSF、额外 Layer/原生子面板、`onCreated`/`onFrame`）。
- 设了 `hooks.buildHost` 是**弃用**路径（gallery/demo 迁移期）：平台日志打印
  `platform: external hooks.buildHost (deprecated)`；App 不拥有场景、`Root()` 断言。
  M1 完成后删除该入口（`hooks.appOwnsScene` 用于区分内部/外部宿主）。
- `AppOptions::manageTextService`（默认 true）：App 把 TSF/IME 交给平台托管；
  自己已有一套 TSF 的迁移期应用显式设 false，M1 后删除手工接线。
- 验收：`ui_app_scene`（App(config,hooks) + d2dFactory + TSF）聚焦 TextInput、
  输入中文、caret 可见、关窗 <2s；TSF 日志可见 `BindTextInput` 与 5 次
  `OnTextChange`；窗口日志只有 `app: internal scene host`，没有第二个宿主。
- 顺带修掉 R27 点名的缺陷：`TextInput::NotifyChanged` 改为 `EditScope` 解锁后派发。
  回调参数是**有界**的 `TextChange{start, removedLength, insertedLength, inserted≤64}`
  （R23：不复制全文；需要全文由订阅者 `LockRead()`）。

### 13.3 5e（M1）边界：什么算平台胶水，什么是库能力

**5e 的交付**：`include/ui/core/default_host.hpp` **删除**；`src/demo_scene.cpp` 用
facade（`App` + `Container` + `Add<...>` + 属性 + 事件）重建原 DefaultUiHost 的
全部 UI 控件；`src/demo.cpp` 只剩平台胶水。**M1 的等价性是"功能可达"，不是像素一致。**

`demo.cpp` **只允许**保留以下四类胶水（提交信息逐行标注）：

| 类 | 内容 | 去向 |
| --- | --- | --- |
| a | canvas 层 `draw` 回调（网格 / 准星 / 命中标记） | **`// TODO(step7): 换成 ui::Canvas`**，第 7 步替换 |
| b | 原生子面板（`CreateWindowEx` 子窗口 + Win32 控件 + `windowProc`/`hostViewport`） | 平台胶水，长期留在 demo |
| c | 5f 之前的标题栏/菜单胶水（`g_MenuItems` / 自绘标题层 / `WM_NCHITTEST`） | 5f-2 收回 `MenuBar`（完成）；5f-3 收回 `TitleBar` |
| d | `App` 构造 + `config.manageTextService` 接线 + 跑循环 | 长期 |

**canvas 与诊断是过渡胶水**：`ui::Canvas`（R31/`docs/LAYERS.md`）尚未实现，demo 的
swapchain 画布只能走 `UiWindowConfig::layers[].draw`；`App` 目前也把
`SetCacheDiagnostics(false)` 写死，没有 `app.diagnostics` 属性。两者都记到第 7 步，
不在 demo_scene 里手绘控件或偷偷绕开。第 7 步替换后，a 类胶水应只剩一句
`app.Add<ui::Canvas>(...)`。

**5e 已知的等价性差异**（都属"功能可达到、外观不同"）：

1. 原 demo 是左右两张 `CardSurface`；App 的 ShadowHost 只有一张卡，5e 用
   `Row` 分左右两个 `ScrollView`（少一张卡片皮肤）。
2. "Layout family" 的三个对齐按钮原来靠 `layoutHorizontalAlign` 演示；facade 没有
   该属性，5e 改成同一 `Row` 里的三个等宽按钮（各自仍更新状态行，功能保留）。
3. `Knob` 的 `fullCircle` 视觉参数未暴露给 facade（值/回调保留）。
4. 原 `ProgressBar` 由 IUIAnimation 变量驱动；5e 在 `hooks.onFrame` 里把变量值写进
   facade 的 `progress.value`（同一条 UIAnimation 数据源）。
5. 状态行从 `ExpandableNote` 的 body 改成独立的 `TextBlock`（更新语义不变）。
6. TSF 从 demo 手工接线改成 `config.manageTextService = true` 的平台托管（5d）。

**5e 同时修掉的库缺陷**（不是 demo 胶水）：

- `App` 场景里 ScrollView 的 `ScrollArea` 与子控件同 z（都是 1）：
  同 z 时命中索引先选中 ScrollArea，里面的输入框点不到；而且 `IsHittable` 要求
  `z > 0`，把容器设成 0 会让它的滚轮/拖动彻底失效。
  现在统一为：卡片 0 / ScrollView 容器 1 / 控件 2 / Overlay 子项 3+。
- demo_scene 的回调曾按引用捕获局部 `setStatus`（生命周期结束即悬垂）——
  demo_scene 自己的 bug，已改成 shared_ptr 持有状态行指针、回调按值捕获。

**R35 裁定：`WindowFrame::System` 下“标题栏 + 菜单栏二合一”必须成立（2026-11-08）。**

5f-2 第一版把菜单下沉到 caption 之下的 26px 客户区条，用户否决——那不是迁移，是改版。
现在的唯一路径：`System` + `extendIntoClientArea`（DWM margins = caption 高度）→ 客户区从
**窗口顶端**开始；在这条带里用控件画标题（`TextBlock`，或过渡期沿用 titleLayer 的
图标+标题渲染）与 `ui::MenuBar`；**三键仍由 DWM 画**（R30 不变，绝不自绘）。带内空白区
`HTCAPTION`（拖动/双击最大化），带内控件区 `HTCLIENT`（菜单/标题），三键区交回
`DwmDefWindowProc`；band 右侧给三键让位（`platform::CaptionButtonBounds`）。

验收：与 v1（`0cb699c`）逐像素比，“标题+菜单”整条带差异 0；其余客户区逐区域 0；
拖动/双击/边缘 resize 四点探针通过；关窗 <2s。证据：`artifacts/m1_visual/5f2/REPORT.md`
（5f-2b）。

> **验收口径修正（R33）**：M1 的等价性**不是**"功能可达即可"，而是
> **功能可达 + 视觉像素级一致**。任何结构差异（控件位置/尺寸/圆角/描边/字号/行高/图标/
> 诊断浮层/网格原点）必须 0 像素；抗锯齿级差异要逐条列出并由审阅者批准，不许自行豁免。
> 基线是迁移前的真实窗口截图（`artifacts/frames_ime/step3_demo.png` 这一代），
> 用默认窗口尺寸、机器 diff、按标题栏锚点对齐。
