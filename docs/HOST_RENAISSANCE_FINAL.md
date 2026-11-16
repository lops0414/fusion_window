# FusionUI 终稿：UiHost 从"场景容器"进化为"纯 UI 引擎"

> **本文取代 `docs/HOST_RENAISSANCE_DRAFT.md` 作为实施依据。** 初稿、审计、评审三份保留为过程材料
> （`HOST_RENAISSANCE_DRAFT/AUDIT/REVIEW.md`）。
>
> 代码基线：HEAD `98670b6`。行数口径 `[IO.File]::ReadAllLines`：`host.hpp` 3389、`app.hpp` 2710、
> `gallery_scene.hpp` 2408、`gallery.cpp` 2818、`demo_scene.cpp` 307。
>
> **终极目标（三条，缺一不可）：**
>
> 1. **纯引擎**：`UiHost` 不认识任何具体控件、任何具体布局、任何业务场景；只认识 `UIComponent`、裁剪视口、绘制分层、层。
> 2. **通用原语**：框架只提供 `Container` + `LayoutPolicy` + `Overflow` + `Lane`，所有场景由用户组合表达。
> 3. **原 demo 1:1**：架构升级后 gallery / demo 的行为、视觉、性能必须一致；demo 代码可迁移，**框架不许为 demo 保留任何旧概念**。
>
> **本终稿相对初稿的四个修正：**
>
> 1. 裁剪**不沿 `Parent()` 推导**（`Parent()` 是"最近裁剪者"，不是树）→ 改为布局期写入组件的**内联裁剪链**。
> 2. 滚动条**不进 `Container` children**、**不新增 `DefaultScrollBar`** → 仍只有 `ui::ScrollBar` + `ScrollBarLane`（R36/R39/R40/R41–R43）。
> 3. 弹层/悬浮件**不做树外化** → 仍用"树内属性 + 独立绘制 pass"（`popupLane`/`floatingLane` + `PopupOrder`）。
> 4. `Row`/`Column`/`View` **不再是类** → 保留 `ui::Row{...}` 等 options 结构，`Container` 单一实现 + 可替换的 `LayoutPolicy`。

---

## 一、病根：三层认知错位

| 层 | 病灶 | 症状（HEAD 证据） |
|---|---|---|
| 框架层 | 宿主认识"卡片"这种场景概念 | `leftCard_/rightCard_`（`host.hpp:3337-3338`）、`ArrangeCard`（`2653`）、没有两卡 `Arrange()` 直接 return（`2823`） |
| 能力层 | 把"能力"固化成"类型" | 滚动 = `ScrollArea` 类型（`data/scroll_area.hpp:18` + 公开 facade `facades.hpp:526`）；没有 `Overflow` |
| 实现层 | 裁剪靠"类型映射表" | `componentClipOwners_`（`host.hpp:1197`）、值类型只能是 `CardSurface*`、按 `Parent()` 回填（`762-788`） |

**三种病对应三种"框架不该做的事"：**

1. **框架不该替用户决定 UI 长什么样** —— 卡片、双栏、`singleColumn_`、`gap=24/inset=24/阈值 420`（`host.hpp:2827-2840`）都是替用户决定。
2. **框架不该把能力固化成类型** —— 滚动是所有容器都可能有的能力，不是一种独立控件。
3. **框架不该维护业务映射** —— 裁剪归属靠"类型 + 父指针 + 哈希表"，等于把布局知识复制一份到渲染期。

**革新的本质：框架从"替用户决策"彻底退出，只留机制。**

### 1.1 卡片=四件事（这是"删之前先造替代品"的清单，不是保留理由）

| 角色 | 现状证据 | 替代物 |
|---|---|---|
| 布局驱动：没有两卡宿主不布局 | `host.hpp:2823` | `Container::Arrange`（用户树） |
| 视口与裁剪来源 | `host.hpp:762-788` | 内联裁剪链（§4.1） |
| 滚动/滚轮/拖动/hover 旁路 | `host.hpp:175-228, 340-350, 452-459` | `Container` 的 `Overflow` 能力 + 唯一 `ScrollBar` |
| 静态段 `clipOwner + recordedScroll` | `host.hpp:679-694` | 段 key 里的裁剪链 + 滚动和（§4.1） |

**终局：`include/ src/ examples/` 里搜不到卡片概念（§七 硬契约）。不留别名、不留空壳、不留 `#ifdef`。**

---

## 二、五条新架构法则

### 法则 1 · UiHost 只认识四件事

```
UiHost 认识：
  ├─ UIComponent              （控件基类；含内联裁剪链）
  ├─ ClipViewport             （裁剪视口值类型：rect + 滚动 + 代数）
  ├─ SceneGraph::Lane         { Default, Floating, Popup }
  └─ Layer                    （HostLayer：0 = 主层，>0 = LayerHost 合成）

UiHost 不认识：
  ├─ 任何具体控件             （Button / ComboBox / TextInput / TextBlock ...）
  ├─ 任何具体布局             （Column / Row / ScrollView / Overlay / Grid ...）
  ├─ 任何"卡片""双栏""单列"概念
  ├─ 任何"滚动控件"概念
  ├─ 任何字体格式             （title/body/caption ...）
  └─ 任何业务回调
```

**宿主 = 组件表 + 裁剪链读取 + 渲染队列（段/脏账）+ 命中索引 + 事件路由。就这五件事。**

唯一允许的"具体控件"访问：IME/TSF 通过接口 `TextCompositionHost` 抽出来
（现状是 5 处 `dynamic_cast<detail::TextInput*>`：`host.hpp:163/360/494/2930/2943/2952`）。

### 法则 2 · 布局是策略，且只存在一条布局路径

```
Container（单一实现类，持有 children）
  └─ LayoutPolicy（可替换）
       ├─ ColumnLayout    垂直排列（现有 ColumnArrange 迁移）
       ├─ RowLayout       水平排列（现有 RowArrange 迁移）
       ├─ ScrollLayout    纵向滚动列表（现有 ScrollArrange 迁移，内含两遍 measure）
       └─ OverlayLayout   层内绝对定位 + z 序（现有 OverlayArrange 迁移）
```

- `ui::Column{ .gap, .padding }` / `ui::Row{...}` / `ui::ScrollView{...}` / `ui::Overlay{}` **仍是 options 结构**
  （`api/layout.hpp:46-73` 现状不变），`Container` 按 options 选一个 `LayoutPolicy`。
- **宿主不再持有 `LayoutBase`**（现状 `host.hpp:3301` + `ArrangeCard` 里的 `layout_->Arrange`）。
  帧首只有一句：`root_->Arrange(viewport)`，返回内容高度。
- 为什么不做"每个容器类型一个子类"：options 是公开 API（`demo_scene.cpp:97-146` 在用），
  改成类会破坏聚合初始化语义；而 `ColumnArrange/RowArrange/ScrollArrange/OverlayArrange`
  已经是 four 个完整实现（`app.hpp:1659/1759/1836/1924`），搬进 policy 类是纯移动，无新语义。

**换布局 = 换一个 `LayoutPolicy*`，宿主一行不改；加新布局 = 用户实现一个 `LayoutPolicy`。**

### 法则 3 · 滚动是能力，不是类型

```cpp
enum class Overflow {
    Visible,   // 不裁剪（CSS: visible）
    Hidden,    // 裁剪，不滚动（CSS: hidden）
    Scroll,    // 裁剪 + 常显滚动条（CSS: scroll）
    Auto,      // 裁剪 + 溢出才显示（CSS: auto）
};

// 每个 Container 都有：
Property<Overflow> overflowX = Overflow::Visible;
Property<Overflow> overflowY = Overflow::Visible;
Property<float>    scrollOffsetX = 0.0f;
Property<float>    scrollOffsetY = 0.0f;
bool               alwaysVisible = false;   // R38 例外位
bool               overlay       = false;   // R35 例外位（不挤内容）
```

**没有 `ScrollArea` 类型。** 任何 `Container` 设 `overflowY = Auto` 就是可滚动容器；
内部滚动物理（内容高度/偏移/夹紧/淡入淡出/命中/拖动/翻页）由**唯一实现**
`ui::ScrollBar` + `ScrollableContent`（`scroll_bar.hpp:53-66, 70, 142`）承担，
条本体挂在 `ScrollBarLane`（独立 Layer，`scroll_lane.hpp:55, 81-116`，R36）。

**两个量必须分开，不许合并：**

| 量 | 值 | 来源 |
|---|---|---|
| 内容内缩 `inset` | 2 DIP | `ScrollArea::BaseContentClipBounds`（`scroll_area.hpp:246-249`，布局/命中契约） |
| 滚动条预留 `reserve` | `ScrollBar::ReserveExtent() = 8 DIP`（`scroll_bar.hpp:50,142`） | R35/R43 |
| 边缘 `edgePadding` | 2 DIP | `scroll_bar.hpp:47`，只影响条的绘制位置 |

### 法则 4 · 裁剪由"内联裁剪链"决定，O(1) 读，不是查表、不是 dynamic_cast

```cpp
struct ClipViewport {
    D2D1_RECT_F clip;              // 当前帧真值裁剪框（已按 DPI 取整）
    float       scrollX = 0.0f;    // 该裁剪容器本帧滚动偏移（段重放用）
    float       scrollY = 0.0f;
    std::uint32_t generation = 0;  // 裁剪/主题代数（段 key 用）
};

// UIComponent 内联（定长，无分配）：
std::array<ClipViewport, 4> clipChain_{};   // 由外到内，只含 overflow != Visible 的祖先
std::uint8_t                clipDepth_ = 0;
```

- **布局期写入**：`Container::Arrange` 排每个子项时，把自己这一层（若 `overflow != Visible`）
  接到子项链尾；子容器递归时把链传下去。深度上限 4（卡片 → ScrollView → 控件已用 2 层）。
- **绘制期读取**：`RenderEngine` 直接读 `component.clipChain_` / `clipDepth_`，不查 map、不 `dynamic_cast`。
- **相邻同链只切换一次**：DFS 顺序下兄弟组件共享同一条链，裁剪切换次数 ≈ 组数，不是控件数
  （现状整段只 push 一次，历史实测"每条目各 push/pop"是 3.18ms 超预算路径，`host.hpp:1014-1031`）。
- **弹层/Floating 例外由链表达**：`HasOpenPopup()` 或 `floatingLane == true` 的组件链深恒为 0
  （弹层画到 bounds 外、band/Toast 压在内容上都必须完整可见）。`floatingLane` 的语义在 `widgets.hpp:354-355`
  本来就是"不参与卡片裁剪"，改裁剪链后语义不变。
  ⚠ 弹层这一条是**必须新补**的行为，见 §九-1：现状的 skip 被 parent 回填覆盖。
- **嵌套滚动**：链相交 = 真值；段 key 里存整条链，不再"一段一个裁剪框"。
- `componentClipOwners_` / `RefreshComponentClipOwners` / `AssignClipOwners` / `ClipOwnerForComponent` **全部删除**。

### 法则 5 · 三条 Lane 是绘制分层，不是树外成员

```cpp
enum class Lane {
    Default,    // 参与容器树布局与裁剪（绝大多数控件）
    Floating,   // 顶层绝对定位：不参与容器布局、不被裁；按 zIndex 排序（诊断浮层/Toast/拖拽幽灵）
    Popup,      // 独立绘制 pass：按打开序号排序、模态捕获（菜单/下拉/对话框）
};
```

| Lane | 为什么必须存在 | 谁来设置 |
|---|---|---|
| Default | 80% 控件属于容器树 | 默认 |
| Floating | 有些东西不属于任何容器的布局序列，但要能命中、压过普通控件 | `widgets.hpp:356` 的 `floatingLane`（保留） |
| Popup | 弹层有"打开序号"和"模态捕获"，不能和 Floating 混 | `widgets.hpp:358` 的 `popupLane`（保留） |

**关键：lane 是属性 + 绘制分路，不是"把控件移出容器树"。**
弹层/悬浮件仍属于 owner 容器 → 主题子树作用域（`layout.hpp:206-222`）、可见性继承
（`ui_component.hpp:1450-1493`）、页级 `SetOwnerHidden`、R9 销毁顺序全部照旧。

**绘制顺序（现状保留 + 补一处）：**

```
1. Default + Floating：按 zIndex 升序（同 z 先来后到），只画 HostLayer()==0
2. 诊断浮层 pass（宿主内置，独立 viewport）
3. Popup pass：按 PopupOrder 升序（后开在上），画完 AcknowledgeCulledDraw()
   ✱ 必须补 HostLayer() 过滤（现状 host.hpp:2069-2072 缺，R9 允许 layer 运行期改 → 会双画）
```

**`Lane` 与 `Layer` 正交**：Lane 决定绘制顺序，Layer 决定合成目标（`layer.hpp:3-18`、
`canvas_layer.hpp`）；R36 的 `ScrollBarLane` 是 Layer，不是这个 `Lane`。

---

## 三、架构全景

```
┌──────────────────────────────────────────────────────────────────┐
│                        用户场景层                                 │
│                                                                  │
│  auto& root = app.Root(ui::Row{ .gap = 24, .padding = 24 });      │
│  auto& left = root.Add<ui::Column>({ .width = 300,                │
│                                      .overflowY = Overflow::Auto });│
│  auto& right = root.Add<ui::Column>({ .stretch = 1, .overflowY = Overflow::Auto });│
│                                                                  │
│  left.Add<ui::TextBlock>({ .text = L"导航" });                     │
│  right.Add<ui::Menu>({...});   // popupLane 由控件自己置          │
└───────────────────────────┬──────────────────────────────────────┘
                            │ Container 树 + options（现有 API 不变）
                            ▼
┌──────────────────────────────────────────────────────────────────┐
│                      Container（单一实现类）                       │
│                                                                  │
│  children_            vector<Child{facade, container}>            │
│  policy_              unique_ptr<LayoutPolicy>                    │
│  overflowX/Y          能力（Visible/Hidden/Scroll/Auto）           │
│  scrollOffsetX/Y      属性（任意线程写，帧首生效）                  │
│                                                                  │
│  Arrange(rect)：                                                  │
│    1. 算内容区（2 内缩 + reserve 8；overlay=true 则不挤）           │
│    2. policy_->Arrange(children, 内容区, scrollX, scrollY)         │
│    3. 给每个后代组件写内联裁剪链（本层 overflow != Visible 才追加）  │
│    4. 更新 ScrollableContent（内容高/视口高），决定条是否出现        │
└───────────────────────────┬──────────────────────────────────────┘
                            │ 帧首：root_->Arrange(viewport)
                            ▼
┌──────────────────────────────────────────────────────────────────┐
│                        UiHost（纯引擎）                            │
│                                                                  │
│  components_     扁平组件表（所有权）                              │
│  sceneGraph_     Lane 分类 + 焦点序                                │
│  hitIndex_       四叉树                                         │
│  renderEngine_   段缓存（key = 裁剪链 + 滚动 + 代数）/ 脏账 / 诊断   │
│                                                                  │
│  ✗ 没有 layout_        ✗ 没有 leftCard_/rightCard_                 │
│  ✗ 没有 componentClipOwners_   ✗ 没有 ArrangeCard                  │
└───────────────────────────┬──────────────────────────────────────┘
                            │
                            ▼
┌──────────────────────────────────────────────────────────────────┐
│                  平台层（D2D1 / DWrite / DComp / Win32）           │
│  LayerHost 逐层 swapchain + visual（R9）；DWM 三键由 platform 负责  │
└──────────────────────────────────────────────────────────────────┘
```

---

## 四、关键契约与代码骨架

### 4.1 裁剪链与段 key（这是本方案的地基）

```cpp
// ui_component.hpp
struct ClipViewport { D2D1_RECT_F clip; float scrollX, scrollY; std::uint32_t generation; };

// 由布局期调用（只在链真的变了时写，并 ++clipEpoch）
void SetClipChain(std::span<const ClipViewport> chain);

// 绘制期（RenderEngine）：
for (const auto& entry : component.clipChain()) {
    context->PushAxisAlignedClip(SnapClipRect(context, entry.clip), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
}
component.RenderCached(context);
for (size_t i = 0; i < component.clipDepth(); ++i) {
    context->PopAxisAlignedClip();
}
```

**段 key（替换现在的 `CardSurface* + scroll + clip + cacheGenerations`）**：

```cpp
struct SegmentKey {
    std::array<ClipEntry, 4> chain;   // ClipEntry{rect, scrollX, scrollY}
    std::vector<std::uint32_t> cacheGenerations;  // 每个条目的 renderCache 代数（时钟回跳修复，98670b6）
};
```

- 主题切换时清段缓存 → 新段自然带新 clip（R27 当前靠 `InvalidateStaticCaches` + `clipOwnersDirty_`，`host.hpp:638-647`）。
- 段重放仍然只改变换矩阵重放命令列表（不许给 `DrawImage` 传偏移），这条 R1 结论不动。

### 4.2 `Container` 的滚动能力（能力在这里，实现不在这里）

```cpp
class Container {
public:
    // ---- 能力 ----
    Property<Overflow> overflowX = Overflow::Visible;
    Property<Overflow> overflowY = Overflow::Visible;
    Property<float>    scrollOffsetX = 0.0f;
    Property<float>    scrollOffsetY = 0.0f;
    bool alwaysVisible = false;   // R38：默认 false（闲置淡出到 0）
    bool overlay       = false;   // R35：默认 false（预留 8DIP）

    // ---- 内容区与裁剪（唯一算法，两个量分开）----
    D2D1_RECT_F ContentClipRect() const {          // = 布局/命中/绘制共用
        auto rect = InsetRect(bounds_, kContentInset);            // 2 DIP
        if (!overlay_ && NeedsVerticalScrollBar()) {
            rect.right -= scrollSurface_->ReserveExtent();        // 8 DIP（R35/R43）
        }
        if (!overlay_ && NeedsHorizontalScrollBar()) {
            rect.bottom -= scrollSurface_->ReserveExtent();
        }
        return rect;
    }

    // ---- 滚动实现委托给唯一 ScrollBar ----
    void BindScrollBar(ScrollBar& bar) { bar.Bind(*scrollSurface_); }  // R24
    // 条本体不在这里：由 ScrollBarLane 在帧首 Attach（R36）
};
```

**不做的事（初稿在此处被否决）**：

- ✗ `std::unique_ptr<UIComponent> verticalScrollBar_` 作为 children 成员 —— 条会被父自己的 `ContentClipRect` 裁掉，且 hover 动画会让内容层重录（R36 `hoverRebuilds=0` 不可达）。
- ✗ `DefaultScrollBar` 新实现 —— 撞 R39/R40/R42（全库一套、唯一文件、禁止自画 thumb/track）。
- ✗ 把 `Scroll` 语义做成"永远显示" —— R38 要求 `opacity=0` 起始、150/800/200 三段、不可见不参与命中；这些逻辑现在只有 `ScrollArea` 会做（`scroll_area.hpp:133-186`），降级时必须原样搬进 `ScrollSurface`。

### 4.3 `LayoutPolicy`（布局策略）

```cpp
class LayoutPolicy {
public:
    virtual ~LayoutPolicy() = default;
    // 返回内容高度（滚动需要）；rect 已是内容区；scroll 是当前偏移
    virtual float Arrange(Container& owner, const D2D1_RECT_F& rect,
                          float scrollX, float scrollY) = 0;
};

class ColumnLayout final : public LayoutPolicy { /* ColumnArrange 原样迁入 */ };
class RowLayout    final : public LayoutPolicy { /* RowArrange    原样迁入 */ };
class ScrollLayout final : public LayoutPolicy { /* ScrollArrange + 两遍 measure */ };
class OverlayLayout final : public LayoutPolicy { /* OverlayArrange + z 序 */ };
```

**measure 协议**：现状的 preferred/stretch/min/max/align 在 facade 与 Container 上
（`facades.hpp:12`、`layout.hpp:180-200`），`LayoutPolicy` 直接读 `owner.Children()` 里的
facade/container 即可——**不需要给 24 个控件新增接口**，这是"策略化"能低成本落地的原因。

**两遍 measure 必须保留**：先按"预留条"排、内容不够高再按"不预留"重排
（`app.hpp:1856-1875`、`host.hpp:2675-2690`）。删掉它会引入"首帧预留抖动 + 整片缓存作废"，
直接打穿 R1/R48。

### 4.4 `App` / `Container` 的用户侧 API（不破坏现有写法）

```cpp
ui::App app(config, hooks);
auto& root = app.Root(ui::Column{ .gap = 12, .padding = 20 });   // 现状保留
auto& row  = root.Add<ui::Row>({ .gap = 24 });                     // 现状保留
auto& left = row.Add<ui::Column>({ .width = 300.0f, .overflowY = ui::Overflow::Auto }); // 新增：overflow 走 options
```

- `Root(Column)` 仍是唯一入口；**默认 root 就是一个铺满内容区的 `Column`，不再有"两张卡"**。
- `App` 不再提供 `SetCardSurfaces/SetCardLayout/SetContentLayout`（`app.hpp:306-323` 整段删除）。
- 想要双栏 = 自己写 `Row + 两个 Column`（gallery/demo 都这么写）。
- `popupLane` / `floatingLane` 仍是 facade 布尔（`widgets.hpp:356-358`），不新增 `app.Add<T>(Lane)`。

---

## 五、用户视角：十一种场景，零框架改动

```cpp
// 1 双栏
auto& root = app.Root(ui::Row{ .gap = 24, .padding = 24 });
auto& left = root.Add<ui::Column>({ .width = 300, .overflowY = ui::Overflow::Auto });
auto& right = root.Add<ui::Column>({ .stretch = 1, .overflowY = ui::Overflow::Auto });

// 2 三栏
root.Add<ui::Column>({ .width = 200, .overflowY = ui::Overflow::Auto });
root.Add<ui::Column>({ .stretch = 1, .overflowY = ui::Overflow::Auto });
root.Add<ui::Column>({ .width = 300, .overflowY = ui::Overflow::Auto });

// 3 上下堆叠 + 中间滚动
auto& col = app.Root(ui::Column{ .gap = 16, .padding = 20 });
col.Add<ui::TextBlock>({ .text = L"Header" });
col.Add<ui::ScrollView>({ .height = 400 });
col.Add<ui::TextBlock>({ .text = L"Footer" });

// 4 单栏全屏滚动
auto& page = app.Root(ui::Column{ .gap = 12, .padding = 24, .overflowY = ui::Overflow::Auto });

// 5 嵌套滚动（两层各滚各的，靠裁剪链相交）
auto& outer = app.Root(ui::Column{ .overflowY = ui::Overflow::Auto });
auto& inner = outer.Add<ui::Column>({ .height = 300, .overflowY = ui::Overflow::Auto });

// 6 横向滚动
auto& strip = app.Root(ui::Row{ .gap = 12, .overflowX = ui::Overflow::Auto });

// 7 双向滚动
auto& canvas = app.Root(ui::Column{ .overflowX = ui::Overflow::Auto,
                                    .overflowY = ui::Overflow::Auto });

// 8 诊断浮层：宿主内置，由 App 选项打开（`AppOptions::showDiagnostics`，app.hpp:121/132），不是用户控件
ui::AppOptions options;
options.showDiagnostics = true;
ui::App app(options);

// 9 Toast（Floating lane：绝对定位、不进容器布局序、不被裁 → 裁剪链深 0）
auto& toast = left.Add<ui::Toast>({ .text = L"保存成功" });
toast.floatingLane = true;
toast.bounds = { right - 300, bottom - 80, right - 20, bottom - 20 };

// 10 Tooltip / 拖拽幽灵：同上，floatingLane = true + 绝对 bounds
// 11 下拉菜单：控件内部弹层（popupLane 由控件置），宿主只负责 Popup pass + 打开序号
```

**11 种场景，框架里搜不到任何场景专属字符串。**

---

## 六、删除清单（按文件；行数不预估，实施时以 `git diff --stat` 实测上报）

| 文件 | 删除内容 | 备注 |
|---|---|---|
| `host.hpp` | 卡片成员/API：`leftCard_/rightCard_`（3337-3338）、`SetCardLayout`（1676）、`SetContentLayout`（1687）、`SetCardSurfaces`（1698）、`RightCardScrollOffset/ResetRightCardScroll`（2313/2319）、`ScrollOffsetForCard`（2589）、`LayoutItemsForCard`（2579）、`RefreshCardLayout*`（2633/2643）、`ArrangeCard`（2653）、`CanApplyFastSizeOnlyLayout`（2717）、`TryApplyFastSizeLayout`（2734）、`Arrange()`（2822-2887）、`lastCardContentHeight_`（3303） | 卡片概念的宿主侧全部 |
| `host.hpp` | 卡片输入旁路：`cardScrollTarget`/`cardAtPoint`（175-199）、卡片滚轮兜底（452-459）、`hoveredCard_`（204-228, 3321-3323） | 滚轮/拖动改由 `Container`+`ScrollBar` 负责，宿主只做兜底可删 |
| `host.hpp` | 裁剪映射表：`componentClipOwners_`（1197）、`RefreshComponentClipOwners`（762-776）、`AssignClipOwners`（778-788）、`ClipOwnerForComponent`（820-823） | 换裁剪链（§4.1） |
| `host.hpp` | `StaticSegment::clipOwner` → `SegmentKey.chain`（679-694）、`SegmentClipNow`（851-857）、归档匹配（1089-1116） | 同批改，否则两套裁剪并存 |
| `host.hpp` | 死成员 8 个（`preview_/progressBar_/singleInput_/multiInput_/listBox_/comboBox_/knob_/xyParentBadge_`，3340-3348）、4 个死字体格式（`titleFormat_/buttonFormat_/bodyFormat_/fieldFormat_`，3282-3286） | **保留** `statusText_`（3254-3255 在用）与 `captionFormat_`（诊断 HUD，2459-2464） |
| `host.hpp` | `LayoutBase layout_`（3301）与 `layout_->Arrange` 调用（2680-2688） | 布局交给 `Container` |
| `ui_component.hpp` | `HostCallbacks{onGridChanged,onAimStyleChanged,onAimRadiusChanged,onResetCanvas}`（224-230，全仓无调用） | 注意：初稿把它写成在 `host.hpp`，是错的 |
| `app.hpp` | `SetCardSurfaces/SetContentLayout` 调用（306-323）；`containerClipOwners_` 注释（1909）；`ContainerKind` switch → `LayoutPolicy`（1630-1656）；`ScrollArrange` 的 `kScrollbarGutter=18`（1843）改走统一 reserve 接口 | `ScrollView` 的 18 见 §九-3 |
| `scene_graph.hpp` | `Lane::LeftCard/RightCard`（1399-1404）→ `Lane::Default` | 布局序不再由 lane 提供 |
| `gallery_scene.hpp` | `host_.SetCardSurfaces/SetContentLayout/SetCardLayout`（1570-1576）、4 处 `Lane::LeftCard/RightCard`（1603/1647/1722/2204）、12 处 `AddSceneComponent` → `Container` 树 | 最大一块工作量 |
| `src/gallery.cpp` | 事件处理里对卡片滚动/hover 的依赖按 file 级清单迁移 | 2818 行，逐个入口核对 |
| `demo.cpp` / `demo_scene.cpp` | `floatingLane` 用法保留（band 仍是 Overlay）；卡片相关调用删除 | demo 的 host 依赖见 §八 |
| `components/data/scroll_area.hpp` | 降级为 `components/data/scroll_surface.hpp`（内部类，不再公开）；`ui::ScrollArea` facade（`facades.hpp:526`）保留一版后删 | R24/R39/R43 规则文本同 commit 修订 |
| 三个测试 | `ui_theme_window_test.cpp:229`、`scrollbar_controls_test.cpp:1478/1482/1518/1588-1605`、`widgets_smoke.cpp:47` 改走 `ClipViewport` 接口 | 删类型前必须先改测试 |

**不做的事**：不保留 `using CardSurface = ...`；不保留 `ScrollArea` 空壳；不加 `#ifdef DEMO_COMPAT`；
不新增 `ui/components/view.hpp`（违反 R54，且 `Overlay` 已有 z 契约与 `BringToFront/HitTest`）。

---

## 七、硬契约

### 7.1 必须消失（`include/ src/ examples/` 全文搜索）

```
LeftCard | RightCard | CardSurface | leftCard_ | rightCard_ | ArrangeCard
TryApplyFastSizeLayout | CanApplyFastSizeOnlyLayout | singleColumn_ | fixedLeftWidth_
SetCardSurfaces | SetCardLayout | SetContentLayout | RightCardScrollOffset | ResetRightCardScroll
componentClipOwners_ | RefreshComponentClipOwners | AssignClipOwners | ClipOwnerForComponent
kCardWidth | cardScrollTarget | cardAtPoint | hoveredCard_
```

### 7.2 必须存在（新增）

```
ui::ClipViewport                          // 裁剪视口值类型
UIComponent::SetClipChain / clipChain / clipDepth
ui::Overflow                              // 四值 + alwaysVisible/overlay
Container::ContentClipRect / BindScrollBar
ui::LayoutPolicy + ColumnLayout/RowLayout/ScrollLayout/OverlayLayout
SceneGraph::Lane::Default
SegmentKey{chain, cacheGenerations}
Popup pass 里 HostLayer() != 0 的过滤
HasOpenPopup() → 裁剪链深度恒为 0（弹层不裁）
```

### 7.3 不许做

- 不许用 `dynamic_cast` 求裁剪归属（布局期写入，绘制期读）。
- 不许把裁剪框写进单个 `clipOwner`（必须链，≤4 层）。
- 不许第二套滚动条/第二套滚动实现。
- 不许在 `App`/业务代码里调 `UiWindowLoop::Instance().RequestRedraw()`（R4 红线）。
- 不许改规则文本让测试变绿；规则要改（如 R24/R39/R43 提到 `ScrollArea`）必须与代码同 commit。

---

## 八、原 demo 1:1 保证

### 8.1 迁移面（按真实文件，不写"约 30 行"这种数）

| 位置 | 现状 | 迁移后 |
|---|---|---|
| `app.hpp:306-323` | App 建两张卡 + `SetContentLayout(true,0)` | 默认 root = 单 `Column` 铺满内容区 |
| `gallery_scene.hpp:1570-1576` | `host_.SetCardSurfaces/SetContentLayout(false,0)/SetCardLayout(300)` | 场景自己 `Row + 左 Column(300) + 右 Column(stretch)` |
| `gallery_scene.hpp:1603/1647/1722/2204` | 按 `Lane::LeftCard/RightCard` 加控件 | 加到左/右 `Container` |
| `gallery_scene.hpp:1541-1570` | `gd::ScrollArea` 两张卡 | 两个 `Column{overflowY=Auto}` |
| `demo_scene.cpp:97-146` | 已用 `app.Root(ui::Column/Row/ScrollView/Overlay)` | 基本不动（只需去掉卡片相关猜测值 337.5/267.5） |
| `demo.cpp:1399-1428` | 原生 Win32 左面板 + `hostViewport.left = panelW` | 不动（子 HWND 与 Container 树共存） |
| `demo_scene.cpp:102-133` | caption band：Overlay + `floatingLane` + 绝对 bounds | 不动 |

### 8.2 验收（缺一不可，全部要落到 `artifacts/selftest/`）

- 像素：`gallery_19pages_release.txt`（pages=19 over=0）+ 19 页 diff=0；`gallery_auto_release_final.txt`
  的 `card=24..671 / viewport=26..669` 必须由场景代码复现且数字一致。
- 裁剪：`theme_clip_regression.txt`（20 次切换 × 25/50/100%，`outOfViewportPixels=0`）、`theme_clip_gallery.txt`。
- 滚动条：`scrollbar_single_source.txt`（`classCount=1`、`diff_px=0`）、`scrollbar_visual/color/layer/fade_*`、R35 预留。
- 性能：R1 三态（静止/滚动/切页）两配置 `<3ms`、`over=0`；`clock_flip.txt`（非进位 `width_gt_60=0`、`backsteps=0`）。
- 静止：`idle_redraw.txt`（`drawDelta=0 presentDelta=0 rebuildsDelta=0`）。
- demo：`demo_regress.txt`（左面板=1、DWM 三键=1、maxRestore/minimize/close）、`chrome_facade.txt`、`template_caption.txt`、`caption_fade_frames.txt`。
- 多窗口/动画：`multi_app.txt`、`animation_capacity.txt`、`lifecycle_cross_thread.txt`。
  ⚠ 前两个**当前不存在**，必须先补基线，否则"多 App"这条风险没有判定门槛。

---

## 九、现存缺陷与风险（本轮必须面对，不许"以后再说"）

1. **弹层在卡片里会被裁（疑似现存缺陷）**：`AssignClipOwners` 在 `host.hpp:783` 跳过 `HasOpenPopup()`，
   但 `RefreshComponentClipOwners` 的 parent 循环（`766-775`）又写回 map；`RenderEntryWithClip`（`859-869`）
   没有弹层例外。→ 新裁剪链必须**实现**"弹层链深 0"，并先用截图证实现状是否已暴露。
2. **Popup pass 缺 `HostLayer()` 过滤**（`host.hpp:2069-2072` vs `613-617/797`）：layer 运行期改到 >0 会被主层再画一遍。
3. **两套滚动槽口径**：`ScrollArea = 2+8 = 10`，`ScrollView = 2+18 = 20`（`app.hpp:1843`）。本文取舍：
   **Container 统一 `2 + ReserveExtent()`；`ScrollView` 的 18 作为 demo 历史口径保留并在文档标注**。
   强行统一到 10 会改 demo 视觉、要重录 v1 基线（R8 红线）；统一到 20 会撞 R35/R43。
4. **`AnimationRuntime` 是进程单例**：`Bind` 会 `tracks_.clear()`（`animation_backend.hpp:689`、`host.hpp:1419`），
   第二个 App 一构造，第一个的动画全失效（R31/R26）。必须改成按 App 分区或引用计数。
5. **诊断 HUD 进程级静态缓存**（`host.hpp:2432-2436`）：多窗口会互相覆盖文本与 150ms 节流。
6. **工作区状态**：`artifacts/selftest/` 有 20+ 未提交改动；`split_accept.txt` 从 `pass=1` 变成 `pass=0`
   （`actual=0.2999`、`p99=18.00`、`over=0` 全达标，仅汇总位 0）。**先归因，不许直接覆盖回 pass=1。**

---

## 十、迁移顺序（每步单独可回退）

| 步 | 内容 | 出口条件 |
|---|---|---|
| 1 | 基线 + 证据补全 + `split_accept` 归因 + 弹层裁剪截图 | 三份缺失证据入库；缺陷清单定稿 |
| 2 | `Container` 能力：`Overflow`/`scrollOffset`/`ContentClipRect`/`LayoutPolicy`；宿主仍走旧路径 | 默认关闭；旧路径逐像素不变 |
| 3 | 布局统一：`LayoutPolicy` 接管，删 `host.layout_` 与 `ArrangeCard` 的调用 | gallery 19 页 diff=0；R1 不退化 |
| 4 | 裁剪链替换映射表（同批改段 key / `RenderEntry` / `SegmentClipNow`） | `theme_clip_*`、`clock_flip`、`idle_redraw` 全绿；旧 map 删除 |
| 5 | 滚动收口：`ScrollArea` → `ScrollSurface`，三测试改接口，规则文本同 commit | `scrollbar_*` 全绿；host 滚动兜底删除 |
| 6 | 卡片与 lane 收口：删 `LeftCard/RightCard`、删全部卡片符号、gallery/demo 自建树 | §7.1 grep 为空；§8.2 全绿；关窗 <2s |

---

## 十一、一句话总结

> **宿主从"替用户决定 UI"退成"纯机制"：树归用户、能力归容器、裁剪走链、滚动唯一、lane 只管绘制顺序、层管合成。**
>
> **删掉的是两类东西**：业务概念（卡片/双栏/单列/具体控件清单/字体格式）与能力固化（`ScrollArea` 类型把滚动做成控件）。
>
> **保留的是三样**：`Container` + `LayoutPolicy`（布局是策略）、`Overflow` + 唯一 `ScrollBar`（滚动是能力）、
> `Lane{Default, Floating, Popup}` + `Layer`（绘制分层是技术概念）。
>
> **原 demo 1:1 靠"框架提供足够通用的原语"实现，不靠"框架保留 demo 专用类型"**；
> 卡片概念在终局必须从 `include/ src/ examples/` 消失，别名、空壳、`#ifdef` 一律算没删干净。