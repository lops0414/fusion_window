# FusionUI 最终方案：UiHost 从"场景容器"进化为"纯 UI 引擎"

> **终极目标（三条，缺一不可）：**
>
> 1. **纯引擎**：一个不认识任何具体控件、任何具体布局、任何业务场景的纯引擎。只认识 `UIComponent` + `Container` + `overflow` 能力 + 三条 `Lane`。
> 2. **通用原语**：框架只提供原语（`Container` / `Row` / `Column` / `View` / `overflow` / `Lane`），所有场景由用户组合表达。
> 3. **原 demo 完美运行**：架构升级后，原 gallery demo 的**行为、视觉、性能**必须完全一致。demo 代码可以做必要的迁移（用旧类型 → 用新原语），但**框架本身不能为了兼容 demo 而保留任何旧概念**。
>
> **本版修正：**
> 1. `ScrollArea` 不该是类型 —— 滚动是能力，不是控件。统一成 `Container` + `overflow` 属性。
> 2. 裁剪推导不该绑定 `ScrollArea` —— 应该看"最近的 `overflow != Visible` 的 `Container`"。
> 3. `Box` 改名为 `View` —— `Container` 是抽象基类，`View` 是通用容器的具体实现（HTML `div` 的对应物）。
> 4. **新增第九节：原 demo 完美运行保证** —— 明确迁移策略、验收标准、禁止事项。

---

## 一、病根：三层认知错位

| 层 | 病灶 | 症状 |
|---|---|---|
| 框架层 | 宿主认识"卡片"这种场景概念 | `leftCard_` / `rightCard_` / `ArrangeCard()` |
| 能力层 | 把"能力"固化成"类型" | `ScrollArea` / `CardSurface` |
| 实现层 | 裁剪靠"类型映射表" | `componentClipOwners_` 每帧 O(N) 重建 |

**三种病对应三种"框架不该做的事"：**

1. **框架不该替用户决定 UI 长什么样** —— 那是用户的事
2. **框架不该把能力固化成类型** —— 滚动是所有容器都可能有的能力，不是一种独立控件
3. **框架不该维护业务映射** —— 用 O(N) 换 O(depth) 是倒退

**革新的本质：框架从"替用户决策"彻底退出。**

---

## 二、五条新架构法则

### 法则 1 · UiHost 只认识四件事

```
UiHost 认识：
  ├─ UIComponent          （控件基类）
  ├─ Container            （可排列子项的抽象基类）
  ├─ Overflow             （容器能力枚举）
  └─ SceneGraph::Lane     { Default, Floating, Popup }

UiHost 不认识：
  ├─ 任何具体控件         （Button / Knob / ComboBox / TextBlock ...）
  ├─ 任何具体布局         （Row / Column / View / Grid / Flex ...）
  ├─ 任何"卡片"概念
  ├─ 任何"滚动控件"概念
  ├─ 任何字体格式         （title / body / caption ...）
  └─ 任何业务回调         （onGridChanged / onAimStyleChanged ...）
```

**宿主 = 树 + 布局策略 + 渲染队列 + 命中索引 + 事件路由。就这五件事。**

### 法则 2 · 布局是策略（Policy-Based Layout）

```
LayoutBase（接口）
  ├─ RowLayout     —— 水平排列
  ├─ ColumnLayout  —— 垂直排列
  ├─ FlexLayout    —— 弹性盒
  ├─ GridLayout    —— 网格（用户扩展）
  └─ CustomLayout  —— 用户自定义

UiHost 只做：layout_->Arrange(...)
UiHost 不知道：布局算法里是什么
```

**换布局 = 换一个 `LayoutBase*`，不改宿主一行代码。**

### 法则 3 · 滚动是能力，不是类型

```cpp
enum class Overflow {
    Visible,   // 不裁剪，溢出就溢出（CSS: visible）
    Hidden,    // 裁剪，不滚动（CSS: hidden）
    Scroll,    // 裁剪 + 一直显示滚动条（CSS: scroll）
    Auto,      // 裁剪 + 内容超出才显示滚动条（CSS: auto）
};

// 每个 Container 都有：
Property<Overflow> overflowX = Overflow::Visible;
Property<Overflow> overflowY = Overflow::Visible;
Property<float>   scrollOffsetX = 0.0f;
Property<float>   scrollOffsetY = 0.0f;
```

**没有 `ScrollArea` 类型。** 任何 `Container`（`Row` / `Column` / `View` / 用户自定义）都能设 `overflow` 变成可滚动。

**就像 HTML 的 `div` + CSS 的 `overflow`。容器是通用的，显示行为由属性决定。**

### 法则 4 · 裁剪由 parent 链推导，不靠映射表

```cpp
Container* ClipOwnerForComponent(UIComponent* component) const {
    UIComponent* current = component->Parent();
    while (current != nullptr) {
        if (auto* container = dynamic_cast<Container*>(current)) {
            if (container->overflowX != Overflow::Visible
                || container->overflowY != Overflow::Visible) {
                return container;   // 找到最近的裁剪边界
            }
        }
        current = current->Parent();
    }
    return nullptr;
}
```

- **复杂度 O(depth) ≤ 5**
- **不再有 `componentClipOwners_` 映射表**
- **不再每帧 O(N) 重建**
- **不再绑定任何具体类型** —— 任何 `Container` 都能当裁剪边界

### 法则 5 · 三条 Lane，全是技术概念

```cpp
enum class Lane {
    Default,    // 参与布局树
    Floating,   // 不参与布局，自己定位，不被裁剪
    Popup,      // 弹层，永远最后画，可模态捕获
};
```

| Lane | 为什么必须存在 | 典型控件 |
|---|---|---|
| **Default** | 80% 控件属于布局树 | Button / TextBlock / Container 的 children |
| **Floating** | 有些控件不属于布局树，但必须存在、可命中、压过普通控件 | 诊断浮层 / Tooltip / Toast / 拖拽幽灵 / HUD |
| **Popup** | 弹层有"打开序号"和"模态捕获"，不能和 Floating 混 | 下拉菜单 / 模态框 |

**为什么 Floating 不能合并进 Default？**
- `Default` 被父容器 `Arrange` 覆盖 bounds。`Floating` 的 bounds 由自己决定。
- `Default` 被父 `Container`（`overflow != Visible`）裁剪。`Floating` 顶层不被裁剪。

**为什么 Floating 不能合并进 Popup？**
- `Popup` 有"打开序号"（后开的压先开的）。`Floating` 按 `zIndex` 排。
- `Popup` 有"模态捕获"。`Floating` 没有——诊断浮层点了不关闭。

**三条 lane 各司其职，一条都不能少。**

---

## 三、命名约定：`Container` vs `View`

```
Container（抽象基类）
  ├─ 定义 children 管理 + overflow 能力 + ArrangeChildren 接口
  ├─ 不直接实例化
  └─ 提供 ArrangeChildrenInternal 给子类调用

具体容器（继承 Container）
  ├─ Row      水平排列（Flexbox 的 row）
  ├─ Column   垂直排列（Flexbox 的 column）
  └─ View     通用容器（HTML 的 div，绝对定位 + overflow）
```

**为什么叫 `View` 而不是 `Box`？**

- `Box` 暗示"盒子模型"，容易和 CSS 的 `box-sizing` 混淆
- `View` 是"视图容器"的中性表达，任何 UI 框架都用这个词（Android `ViewGroup`、SwiftUI `View`、Vue `View`）
- `View` 是 HTML `div` 的对应物：最通用的容器，可以装任何东西，可以裁剪，可以滚动

**为什么 `Container` 是抽象基类而不是具体类型？**

- `Container` 表达"能装 children 的东西"，本身没有布局算法
- 具体布局由 `Row` / `Column` / `View` 决定
- 用户自定义容器只需继承 `Container` 实现 `ArrangeChildren`

---

## 四、新架构全景

```
┌─────────────────────────────────────────────────────────────────┐
│                     用户场景层                                    │
│                                                                  │
│   auto& root = app.Root(ui::Row{ .gap = 24 });                   │
│   root.Add<ui::Column>({ .overflowY = Auto, .preferredWidth=280});│
│   root.Add<ui::Column>({ .overflowY = Auto, .grow = 1.0f });     │
│                                                                  │
│   app.Add<ui::Tooltip>(Lane::Floating, {...});                   │
│   app.Add<ui::Menu>(Lane::Popup, {...});                         │
└────────────────────────────┬────────────────────────────────────┘
                             │ 用 Container 组合 + overflow 属性 + Lane 分层
                             ▼
┌─────────────────────────────────────────────────────────────────┐
│                     Container 库                                 │
│                                                                  │
│   Row        水平排列 + overflow 能力                             │
│   Column     垂直排列 + overflow 能力                             │
│   View       通用容器 + overflow 能力（HTML div 的对应物）        │
│   Grid       （用户扩展，自动获得 overflow）                      │
│   Flex       （用户扩展，自动获得 overflow）                      │
│                                                                  │
│   全都是 Container，都实现 ArrangeChildren() + 继承 overflow      │
└────────────────────────────┬────────────────────────────────────┘
                             │ 宿主驱动
                             ▼
┌─────────────────────────────────────────────────────────────────┐
│                     UiHost（纯引擎）                              │
│                                                                  │
│   成员：                                                          │
│     components_  : vector<unique_ptr<UIComponent>>               │
│     root_        : Container*  （Default lane 的根容器）          │
│     sceneGraph_  : 三条 lane                                     │
│     hitIndex_    : 四叉树空间索引                                 │
│     layout_      : LayoutBase*（策略，用户注入）                  │
│                                                                  │
│   方法：                                                          │
│     AddSceneComponent(id, component, lane, focusable)            │
│     RemoveSceneComponent / MoveSceneComponent                    │
│     SetRootLayout                                                │
│     Arrange() → Default / Floating / Popup 三层                  │
│     Render()  → Default → Floating → Popup                       │
│     Pick / RebuildHitIndex                                       │
│     HandleWin32Message                                           │
│                                                                  │
│   不认识：                                                        │
│     ✗ 任何具体控件                                                │
│     ✗ 任何具体布局                                                │
│     ✗ 任何"卡片"概念                                              │
│     ✗ 任何"滚动控件"概念                                          │
│     ✗ 任何字体格式                                                │
└────────────────────────────┬────────────────────────────────────┘
                             │ 平台能力
                             ▼
┌─────────────────────────────────────────────────────────────────┐
│                    平台层                                        │
│                                                                  │
│   Direct2D / DirectWrite / DComp / Win32                         │
└─────────────────────────────────────────────────────────────────┘
```

---

## 五、关键代码骨架

### 5.1 `Overflow` 枚举 + `Container` 基类

```cpp
// ui/core/ui_component.hpp
enum class Overflow {
    Visible,   // 不裁剪
    Hidden,    // 裁剪，不滚动
    Scroll,    // 裁剪 + 一直显示滚动条
    Auto,      // 裁剪 + 内容超出才显示滚动条
};

enum class ScrollBarSide { Right, Bottom };

class Container : public UIComponent {
public:
    // ========== 布局接口（子类必须实现） ==========
    virtual void ArrangeChildren(LayoutBase& layout) = 0;
    virtual bool NeedsArrange() const { return layoutDirty_; }

    // ========== children 管理 ==========
    std::span<UIComponent* const> Children() const { return children_; }
    template<typename T> T& Add(typename T::Options opts);
    bool Remove(WidgetFacade& facade);

    // ========== overflow 能力（所有 Container 都有） ==========
    Property<Overflow> overflowX = Overflow::Visible;
    Property<Overflow> overflowY = Overflow::Visible;
    Property<float> scrollOffsetX = 0.0f;
    Property<float> scrollOffsetY = 0.0f;

    // ========== 内容尺寸（滚动条需要） ==========
    float ContentWidth() const { return contentWidth_; }
    float ContentHeight() const { return contentHeight_; }

    // ========== 裁剪 ==========
    // overflow != Visible 时返回有效裁剪区，否则 nullopt
    std::optional<D2D1_RECT_F> ContentClipBounds() const {
        if (overflowX == Overflow::Visible && overflowY == Overflow::Visible) {
            return std::nullopt;
        }
        const float right = bounds_.right
            - (NeedsVerticalScrollBar() ? kScrollBarWidth : 2.0f);
        const float bottom = bounds_.bottom
            - (NeedsHorizontalScrollBar() ? kScrollBarHeight : 2.0f);
        return D2D1::RectF(bounds_.left + 2.0f, bounds_.top + 2.0f, right, bottom);
    }

    // ========== 滚动 ==========
    bool NeedsVerticalScrollBar() const {
        return overflowY == Overflow::Scroll
            || (overflowY == Overflow::Auto
                && ContentHeight() > bounds_.bottom - bounds_.top);
    }
    bool NeedsHorizontalScrollBar() const {
        return overflowX == Overflow::Scroll
            || (overflowX == Overflow::Auto
                && ContentWidth() > bounds_.right - bounds_.left);
    }

    // ========== 滚动条（内置默认可替换） ==========
    void SetScrollBar(ScrollBarSide side, std::unique_ptr<UIComponent> bar);
    void HideScrollBar(ScrollBarSide side);

    // ========== 滚轮 ==========
    bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
        if (overflowY == Overflow::Visible) return false;
        const float max = std::max(0.0f, ContentHeight() - (bounds_.bottom - bounds_.top));
        scrollOffsetY = std::clamp(scrollOffsetY - delta * kScrollStep, 0.0f, max);
        return true;
    }

protected:
    // ========== 内部：供子类在 ArrangeChildren 里调用 ==========
    void ArrangeChildrenInternal(LayoutBase& layout) {
        // 1. 扣掉滚动条占位，算内容区域
        D2D1_RECT_F contentBounds = ContentBounds();

        // 2. 让 LayoutBase 排布 children（带滚动偏移）
        layout.Arrange(children_, contentBounds, dpiScale_, scrollOffsetY);

        // 3. 更新内容尺寸
        UpdateContentMetrics();

        // 4. 懒创建滚动条
        EnsureScrollBars();

        // 5. 排布滚动条
        if (verticalScrollBar_)   ArrangeVerticalScrollBar();
        if (horizontalScrollBar_) ArrangeHorizontalScrollBar();
    }

    std::vector<std::unique_ptr<UIComponent>> children_;
    std::unique_ptr<UIComponent> verticalScrollBar_;
    std::unique_ptr<UIComponent> horizontalScrollBar_;
    float contentWidth_ = 0.0f;
    float contentHeight_ = 0.0f;
    bool layoutDirty_ = true;

private:
    D2D1_RECT_F ContentBounds() const;
    void UpdateContentMetrics();
    void EnsureScrollBars();
    void ArrangeVerticalScrollBar();
    void ArrangeHorizontalScrollBar();
};
```

### 5.2 具体容器：只实现"排布策略"

```cpp
// Row：水平排列，继承所有 overflow 能力
class Row : public Container {
public:
    void ArrangeChildren(LayoutBase& layout) override {
        ArrangeChildrenInternal(layout);
    }
};

// Column：垂直排列，继承所有 overflow 能力
class Column : public Container {
public:
    void ArrangeChildren(LayoutBase& layout) override {
        ArrangeChildrenInternal(layout);
    }
};

// View：通用容器（HTML div 的对应物），绝对定位 + overflow 能力
class View : public Container {
public:
    void ArrangeChildren(LayoutBase& layout) override {
        ArrangeChildrenInternal(layout);
    }
};

// 用户自定义容器：只需实现 ArrangeChildren，overflow 自动获得
class MyCustomLayout : public Container {
    void ArrangeChildren(LayoutBase& layout) override {
        // 自己的布局算法
        ArrangeChildrenInternal(layout);
    }
};
```

**`Row` / `Column` / `View` / `MyCustomLayout` 都只有 3 行核心代码。其余能力全部继承自 `Container`。**

### 5.3 `UiHost::Arrange()` —— 三层递归

```cpp
void UiHost::Arrange() {
    if (!root_) return;

    // ===== 1. Default lane：递归布局 =====
    root_->SetLayoutManagedBounds(viewport_);
    ArrangeRecursive(root_);

    // ===== 2. Floating lane =====
    for (auto* floating : sceneGraph_.LaneOrder(Lane::Floating)) {
        ArrangeTopLevel(floating);
    }

    // ===== 3. Popup lane =====
    for (auto* popup : sceneGraph_.LaneOrder(Lane::Popup)) {
        ArrangeTopLevel(popup);
    }

    // ===== 4. 命中索引更新 =====
    if (hitIndexDirty_) {
        RebuildHitIndex();
    } else {
        FlushHitIndexUpdates();
    }

    layoutDirtyFlags_ = kLayoutDirtyNone;
    zOrderDirty_ = true;
}

void UiHost::ArrangeRecursive(UIComponent* component) {
    if (!component || !component->Visible()) return;

    if (auto* container = dynamic_cast<Container*>(component)) {
        if (container->NeedsArrange()) {
            container->ArrangeChildren(*layout_);
        }
        for (auto* child : container->Children()) {
            ArrangeRecursive(child);
        }
    }
}

// Floating / Popup 顶层：位置由自己维护，但如果它是 Container，children 仍要 Arrange
void UiHost::ArrangeTopLevel(UIComponent* component) {
    if (!component || !component->Visible()) return;

    if (auto* container = dynamic_cast<Container*>(component)) {
        if (container->NeedsArrange()) {
            container->ArrangeChildren(*layout_);
        }
        for (auto* child : container->Children()) {
            ArrangeRecursive(child);
        }
    }
    // 普通 Floating 控件：bounds 由自己维护，框架不管
}
```

### 5.4 `UiHost::Render()` —— 三层渲染顺序

```cpp
void UiHost::Render(ID2D1DeviceContext* context) {
    FlushStructuralChanges();

    if (animationEngine_) {
        animationEngine_->Pump();
    }

    if (HasLayoutDirty()) {
        Arrange();
    }

    // ===== 渲染顺序：Default → Floating → Popup =====
    RenderEngine::RenderLane(*this, context, Lane::Default);
    RenderEngine::RenderLane(*this, context, Lane::Floating);
    RenderEngine::RenderLane(*this, context, Lane::Popup);

    dynamicDirty_ = false;
}
```

### 5.5 裁剪推导 —— 从 O(N) 到 O(depth)

```cpp
// ui/core/host.hpp —— RenderEngine 内部
Container* ClipOwnerForComponent(UIComponent* component) const {
    UIComponent* current = component->Parent();
    while (current != nullptr) {
        if (auto* container = dynamic_cast<Container*>(current)) {
            if (container->overflowX != Overflow::Visible
                || container->overflowY != Overflow::Visible) {
                return container;
            }
        }
        current = current->Parent();
    }
    return nullptr;
}
```

- **1000 个控件**：原版 = 1000 次哈希插入（~100μs）；新版 = 1000 × 5 次指针跳（~5μs）。快 20 倍。
- **不再有 `componentClipOwners_` 成员。**
- **不再有 `RefreshComponentClipOwners` 函数。**
- **不再有 `AssignClipOwners` 函数。**
- **不再有 `ScrollArea` 类型检查。**

### 5.6 `App::Root` / `App::Add` —— 用户决定场景根

```cpp
// Default lane 的根
template<typename T>
T& App::Root(typename T::Options opts = {}) {
    auto facade = std::make_unique<T>(context_, std::move(opts));
    T& handle = *facade;

    auto component = facade->ReleaseComponent();
    auto* raw = static_cast<Container*>(component.get());

    host_->AddSceneComponent("root", std::move(component), Lane::Default, false);
    host_->root_ = raw;

    {
        std::unique_lock lk(facadesMutex_);
        facades_.push_back(std::move(facade));
    }
    return handle;
}

// Floating / Popup 顶层控件
template<typename T>
T& App::Add(Lane lane, typename T::Options opts = {}) {
    auto facade = std::make_unique<T>(context_, std::move(opts));
    T& handle = *facade;

    auto component = facade->ReleaseComponent();
    UIComponent* raw = component.get();

    host_->AddSceneComponent(NextId(), std::move(component), lane, raw->IsFocusable());

    {
        std::unique_lock lk(facadesMutex_);
        facades_.push_back(std::move(facade));
    }
    return handle;
}
```

---

## 六、用户视角：三种 Lane，十一种场景，零框架改动

### 场景 1 · 双栏（Default lane）

```cpp
auto& root = app.Root(ui::Row{ .gap = 24 });
auto& left = root.Add<ui::Column>({ .overflowY = Overflow::Auto, .preferredWidth = 280 });
auto& right = root.Add<ui::Column>({ .overflowY = Overflow::Auto, .grow = 1.0f });

left.Add<ui::ListBox>({...});
right.Add<ui::TextBlock>({...});
```

### 场景 2 · 三栏（Default lane）

```cpp
auto& root = app.Root(ui::Row{ .gap = 12 });
root.Add<ui::Column>({ .overflowY = Overflow::Auto, .preferredWidth = 200 });
root.Add<ui::Column>({ .overflowY = Overflow::Auto, .grow = 1.0f });
root.Add<ui::Column>({ .overflowY = Overflow::Auto, .preferredWidth = 300 });
```

### 场景 3 · 上下堆叠（Default lane）

```cpp
auto& root = app.Root(ui::Column{ .gap = 16 });
root.Add<ui::TextBlock>({ .text = L"Header" });
root.Add<ui::View>({ .overflowY = Overflow::Auto, .grow = 1.0f });
root.Add<ui::TextBlock>({ .text = L"Footer" });
```

### 场景 4 · 单栏全屏（Default lane）

```cpp
auto& root = app.Root(ui::Column{ .overflowY = Overflow::Auto, .grow = 1.0f });
root.Add<ui::TextBlock>({ .text = L"Hello" });
```

### 场景 5 · 嵌套滚动（Default lane）

```cpp
auto& root = app.Root(ui::Column{ .overflowY = Overflow::Auto, .grow = 1.0f });
auto& inner = root.Add<ui::View>({ .overflowY = Overflow::Auto, .preferredHeight = 300 });
// 内外两层各滚各的
```

### 场景 6 · 横向滚动列表（Default lane）

```cpp
auto& row = app.Root(ui::Row{ .overflowX = Overflow::Auto, .gap = 12 });
for (int i = 0; i < 100; ++i) {
    row.Add<ui::TextBlock>({ .text = std::format(L"Item {}", i) });
}
```

### 场景 7 · 双向滚动（Default lane）

```cpp
auto& canvas = app.Root(ui::View{
    .overflowX = Overflow::Auto,
    .overflowY = Overflow::Auto,
});
// 大尺寸内容，横竖都能滚
```

### 场景 8 · 诊断浮层（Floating lane）

```cpp
auto& diag = app.Add<ui::DiagnosticsOverlay>(Lane::Floating, {
    .panelWidth = 600.0f,
    .panelMargin = 8.0f,
});
diag.bounds = { viewport.right - 608, viewport.top + 8, viewport.right - 8, viewport.top + 108 };
// 压在 Default 之上，但不压 Popup
```

### 场景 9 · Toast 通知（Floating lane）

```cpp
auto& toast = app.Add<ui::Toast>(Lane::Floating, { .text = L"保存成功" });
toast.bounds = { viewport.right - 300, viewport.bottom - 80, viewport.right - 20, viewport.bottom - 20 };
toast.animate(toast.opacity, { {0, 0}, {1, 1} }, { .duration = 0.2 });
```

### 场景 10 · Tooltip / 拖拽幽灵（Floating lane）

```cpp
auto& tip = app.Add<ui::Tooltip>(Lane::Floating, { .text = L"提示" });
tip.bounds = { mouseX, mouseY + 20, mouseX + 200, mouseY + 60 };

auto& ghost = app.Add<ui::DragGhost>(Lane::Floating, {});
ghost.SetVisualTranslate(mouseX - grabX, mouseY - grabY);
```

### 场景 11 · 下拉菜单（Popup lane）

```cpp
auto& menu = app.Add<ui::Menu>(Lane::Popup, { .items = {...} });
menu.OpenAt({ x, y });
// 压过 Default 和 Floating，模态捕获
```

**11 种场景，框架零改动。**

---

## 七、删除清单（净减行数）

| 文件 | 删除内容 | 净变化 |
|---|---|---|
| `host.hpp` — 卡片成员/API/函数 | `leftCard_` / `rightCard_` / `ArrangeCard` / `TryApplyFastSizeLayout` 等 | **-800** |
| `host.hpp` — 5 个字体格式 | `titleFormat_` / `bodyFormat_` / `captionFormat_` 等 | **-50** |
| `host.hpp` — 9 个 demo 控件指针 | `knob_` / `comboBox_` / `preview_` 等 | **-30** |
| `host.hpp` — `HostCallbacks` demo 回调 | `onGridChanged` / `onAimStyleChanged` 等 | **-5** |
| `host.hpp` — `EventDispatcher` 卡片分支 | `cardScrollTarget` / `cardAtPoint` / `updateCardHoverState` | **-120** |
| `host.hpp` — `RenderEngine::componentClipOwners_` | 映射表全部删除 | **-65** |
| `host.hpp` — `Arrange` / `ArrangeRecursive` 重写 | 卡片布局逻辑 | **-120** |
| `host.hpp` — 静态段滚动重放（内化到 Container） | 卡片专属滚动逻辑 | **-60** |
| **`ui/components/scroll_area.hpp` — 整个类删除** | **`ScrollArea` 类型 + `CardSurface` 别名** | **-200** |
| **`ui/core/ui_component.hpp` — `Container` 基类扩展** | `overflowX/Y` + `scrollOffsetX/Y` + `ClipBounds` | **+150** |
| **`ui/components/view.hpp` — 新增** | `View` 容器（绝对定位 + overflow） | **+50** |
| **`ui/core/ui_component.hpp` — 默认滚动条实现** | `DefaultScrollBar` | **+80** |
| `scene_graph.hpp` — Lane 枚举 | `LeftCard` / `RightCard` | **-25** |
| `host.hpp` — `DiagnosticsOverlay` Config | 硬编码尺寸 | **+10** |
| `host.hpp` — Floating 渲染分支（新增） | `RenderLane(Lane::Floating)` | **+40** |
| `host.hpp` — `ArrangeTopLevel`（新增） | Floating 容器 children 递归 | **+30** |
| **合计** | | **净减 ~1115 行** |

**框架净减 1115 行，能力从"2 种布局 + 1 种滚动控件"扩展到"任意布局 + overflow 通用能力 + 三层 z 序"。**

---

## 八、最终硬契约

### 8.1 `host.hpp` 必须删除的字符串（一个都不能出现）

```
LeftCard / RightCard / CardSurface / ScrollArea
leftCard_ / rightCard_ / singleColumn_ / fixedLeftWidth_
ArrangeCard / TryApplyFastSizeLayout / CanApplyFastSizeOnlyLayout
componentClipOwners_ / RefreshComponentClipOwners / AssignClipOwners
titleFormat_ / buttonFormat_ / bodyFormat_ / fieldFormat_ / captionFormat_
knob_ / comboBox_ / preview_ / progressBar_ / statusText_
ImageFrame* / ListBox* / ExpandableNote* / ProgressBar* / TextInput* / Knob*
onGridChanged / onAimStyleChanged / onAimRadiusChanged / onResetCanvas
```

### 8.2 `host.hpp` 必须保留的字符串

```
Lane::Default
Lane::Floating
Lane::Popup
ArrangeTopLevel
RenderLane(*this, context, Lane::Floating)
RenderLane(*this, context, Lane::Popup)
```

### 8.3 `ui_component.hpp` 必须新增

```cpp
enum class Overflow { Visible, Hidden, Scroll, Auto };
enum class ScrollBarSide { Right, Bottom };

class Container {
    Property<Overflow> overflowX;
    Property<Overflow> overflowY;
    Property<float> scrollOffsetX;
    Property<float> scrollOffsetY;
    std::optional<D2D1_RECT_F> ContentClipBounds() const;
    bool NeedsVerticalScrollBar() const;
    bool NeedsHorizontalScrollBar() const;
    void ArrangeChildrenInternal(LayoutBase&);
};
```

### 8.4 用户代码验证（11 种场景，全部零框架改动）

见 §6 完整示例。**每个场景都必须是用户代码，框架里搜不到任何场景专属字符串。**

### 8.5 三层 z 序验证

用一个测试场景验证：

```
Default lane：红色矩形 (z=0)
Floating lane：绿色矩形 (z=0)
Popup lane：蓝色矩形 (z=0)

渲染结果：红 → 绿 → 蓝
蓝色永远在最上，绿色压过红色
```

### 8.6 滚动裁剪验证

```
Container{ overflowY = Hidden } 内的 Button → Button 被裁剪
Container{ overflowY = Visible } 内的 Button → Button 不被裁剪
3 层嵌套 overflow 的 Container → 找到最近的 overflow != Visible 的作为 clip owner
Floating lane 的 Tooltip → 永远完整可见（不被任何父容器裁剪）
```

### 8.7 `ScrollArea` 类型彻底消失验证

代码库全文搜索 `ScrollArea`：

```
ui/components/scroll_area.hpp    → 删除（整个文件）
ui/core/host.hpp                 → 0 处引用
ui/core/scene_graph.hpp          → 0 处引用
lifecycle_test.cpp               → 改为 ui::Column{ .overflowY = Auto }
```

**`ScrollArea` 字符串在代码库中彻底消失。**

### 8.8 `View` 命名验证

代码库中必须有 `ui/components/view.hpp`，定义 `class View : public Container`。
代码库中不得出现 `class Box`、`ui/components/box.hpp`。

---

## 九、原 demo 完美运行保证

> **这一节回答一个根本问题：架构升级后，原来的 gallery demo 还能跑吗？**
>
> **答案：能跑，但需要迁移。迁移不是框架妥协，是业务代码跟着框架升级。**

### 9.1 "完美运行"的硬标准

"完美运行" = 三条必须同时满足：

| 标准 | 具体验收 |
|---|---|
| **行为一致** | demo 的所有交互（点击、拖拽、滚动、动画、焦点）与原版完全一致 |
| **视觉一致** | 截图逐像素一致（DPR 缩放、字体渲染、滚动条样式、圆角/阴影全部相同） |
| **性能不回退** | 帧时间 ≤ 原版；因为裁剪推导从 O(N) 变 O(depth)，理论上更快 |

**注意：demo 代码可以做迁移，但行为不能变。**

- demo 用的是旧框架的 `ScrollArea` / `LeftCard` / `RightCard`，这是**业务代码的历史包袱**。
- 迁移到 `Column{overflowY=Auto}` / `Row` 是**业务代码随框架升级**。
- **框架本身不为 demo 保留任何旧概念**——否则重构就没意义了。

### 9.2 demo 迁移清单

| demo 代码位置 | 旧写法 | 新写法 | 原因 |
|---|---|---|---|
| demo 和 gallery 双栏 | `app.SetCardSurfaces(&left, &right)` | `auto& root = app.Root(ui::Row{}); root.Add<ui::Column>({overflowY=Auto})` | 框架不再有卡片概念 |
| 左卡/右卡创建 | `auto& left = app.Add<ScrollArea>()` | `auto& left = root.Add<ui::Column>({overflowY=Auto, preferredWidth=280})` | `ScrollArea` 类型删除 |
| 滚动偏移读取 | `scrollArea->ScrollOffset()` | `container->scrollOffsetY` | 属性化 |
| 滚动偏移设置 | `scrollArea->ApplyScrollOffset(y)` | `container->scrollOffsetY = y` | 属性化 |
| 重置滚动 | `host.ResetRightCardScroll()` | `right->scrollOffsetY = 0` | 属性化 |
| 滚动条替换 | `scrollArea->SetScrollBar(...)` | `container->SetScrollBar(...)` | 同名，`Container` 继承 |
| 单栏切换 | `app.SetContentLayout(true, 0)` | `app.Root(ui::Column{overflowY=Auto, grow=1.0f})` | 不再有 `singleColumn_` 参数 |
| 布局宽度 | `app.SetCardLayout(280)` | `left->preferredWidth = 280` | 属性化 |

**迁移量**：gallery demo 约 200 行代码中，**约 30 行需要改**（主要是卡片创建和滚动 API）。其余 170 行**一行不动**。

### 9.3 demo 迁移前后对照

**旧代码（`demo.cpp gallery.cpp`，使用 `ScrollArea` / `LeftCard` / `RightCard`）**：

```cpp
// 旧版
int main() {
    ui::App app(config, hooks);

    auto& left = app.Add<ui::ScrollArea>({ .preferredWidth = 280 });
    auto& right = app.Add<ui::ScrollArea>({ .grow = 1.0f });
    app.SetCardSurfaces(&left, &right);

    // 左卡：导航
    left.Add<ui::TextBlock>({ .text = L"导航" });
    left.Add<ui::ListBox>({ .items = { L"Home", L"Settings" } });

    // 右卡：内容
    right.Add<ui::TextBlock>({ .text = L"内容" });
    right.Add<ui::ComboBox>({ .items = { L"A", L"B" } });

    app.Run();
}
```

**新代码（`demo.cpp gallery.cpp`，使用 `Row` / `Column` / `overflow`）**：

```cpp
// 新版
int main() {
    ui::App app(config, hooks);

    auto& root = app.Root(ui::Row{ .gap = 24 });
    auto& left = root.Add<ui::Column>({
        .overflowY = ui::Overflow::Auto,
        .preferredWidth = 280,
    });
    auto& right = root.Add<ui::Column>({
        .overflowY = ui::Overflow::Auto,
        .grow = 1.0f,
    });

    // 左栏：导航
    left.Add<ui::TextBlock>({ .text = L"导航" });
    left.Add<ui::ListBox>({ .items = { L"Home", L"Settings" } });

    // 右栏：内容
    right.Add<ui::TextBlock>({ .text = L"内容" });
    right.Add<ui::ComboBox>({ .items = { L"A", L"B" } });

    app.Run();
}
```

**对照分析**：

| 变化点 | 旧 | 新 | 影响 |
|---|---|---|---|
| 卡片创建 | `app.Add<ScrollArea>()` + `app.SetCardSurfaces()` | `app.Root(Row{})` + `root.Add<Column>({overflowY=Auto})` | **-1 行**（不再需要 `SetCardSurfaces`） |
| 卡片宽度 | `.preferredWidth = 280` | `.preferredWidth = 280` | **不变** |
| 卡片类型 | `ScrollArea` | `Column{overflowY=Auto}` | **类型名变了，行为一致** |
| 内容添加 | `left.Add<TextBlock>(...)` | `left.Add<TextBlock>(...)` | **不变** |
| 滚动行为 | `ScrollArea` 自动滚 | `Column{overflowY=Auto}` 自动滚 | **行为一致** |
| 滚动条样式 | `ScrollArea` 内置默认 | `Container` 内置默认（`DefaultScrollBar`） | **视觉一致** |
| 裁剪 | `ScrollArea` 裁剪 | `Column{overflowY=Auto}` 裁剪 | **行为一致** |

**代码量**：约 30 行 demo 代码需要改，主要是把 `ScrollArea` 换成 `Column{overflowY=Auto}`，把 `SetCardSurfaces` 换成 `app.Root(Row{})`。

**行为**：完全一致。

### 9.4 迁移后 demo 的验收测试

迁移完成后，跑以下测试，**全部必须通过**：

#### 测试 1 · 双栏布局一致性

```cpp
// 截图对比
auto oldScreenshot = LoadScreenshot("demo and 
    gallery_old.png");
auto newScreenshot = CaptureScreen();
CHECK(PixelDiff(oldScreenshot, newScreenshot) == 0);
```

#### 测试 2 · 滚动交互一致性

```cpp
// 旧版：鼠标滚轮滚动左卡
host.HandleWin32Message(hwnd, WM_MOUSEWHEEL, ..., pointInLeftCard);
float oldLeftOffset = oldLeftCard->ScrollOffset();

// 新版：鼠标滚轮滚动左卡
host.HandleWin32Message(hwnd, WM_MOUSEWHEEL, ..., pointInLeftCard);
float newLeftOffset = newLeftColumn->scrollOffsetY;

CHECK(std::abs(oldLeftOffset - newLeftOffset) < 0.01f);
```

#### 测试 3 · 性能一致性

```cpp
// 旧版：1000 个控件 + 滚动
auto oldFrameTime = MeasureFrameTime(oldGallery);

// 新版：1000 个控件 + 滚动
auto newFrameTime = MeasureFrameTime(newGallery);

// 新版必须 ≤ 旧版（裁剪推导变快，理论上更小）
CHECK(newFrameTime <= oldFrameTime * 1.05);   // 允许 5% 抖动
```

#### 测试 4 · 三层 lane 一致性

demo 里有诊断浮层（Floating）、下拉菜单（Popup）、普通内容（Default）。**视觉层叠顺序必须一致**：

```cpp
// 打开 ComboBox，诊断浮层打开
// 旧版：诊断浮层压在 ComboBox 上，ComboBox 下拉压在诊断浮层上
// 新版：同样的 z 序
CHECK(DiagnosticOverlayAboveDefault());
CHECK(PopupAboveDiagnostic());
```

#### 测试 5 · 滚动条视觉一致性

```cpp
// 截图对比：滚动条位置、样式、淡入淡出动画
CHECK(ScrollBarVisual(oldGallery) == ScrollBarVisual(newGallery));
```

### 9.5 迁移后 demo 仍覆盖所有原场景

迁移后的 demo 必须覆盖以下全部原场景（一个都不能少）：

| 原场景 | 迁移后对应 |
|---|---|
| 双栏布局（左导航 + 右内容） | `Row{ Column{overflowY=Auto}, Column{overflowY=Auto} }` |
| 左卡独立滚动 | `leftColumn->scrollOffsetY` |
| 右卡独立滚动 | `rightColumn->scrollOffsetY` |
| 滚动条淡入淡出 | `Container` 内置默认滚动条，行为一致 |
| 卡片内悬停动画 | 控件自己的动画，不受布局影响 |
| 卡片内拖拽 | 控件自己的拖拽，不受布局影响 |
| 诊断浮层（Floating） | `app.Add<DiagnosticsOverlay>(Lane::Floating, {...})` |
| 下拉菜单（Popup） | `app.Add<Menu>(Lane::Popup, {...})` |
| 焦点 Tab 切换 | `focusOrder` 由 `SceneGraph` 维护，不受 lane 影响 |
| 窗口缩放重排 | `Arrange` 递归，行为一致 |
| 高 DPI 渲染 | `dpiScale_` 传导，行为一致 |

**11 个原场景全部覆盖，demo 功能完整。**

### 9.6 禁止事项：不允许"为了 demo 保留旧概念"

以下做法**严格禁止**（违反则重构失败）：

| 禁止做法 | 为什么禁止 |
|---|---|
| ❌ 保留 `using CardSurface = Column;` | 掩盖问题，用户以后还会写 `CardSurface` |
| ❌ 保留 `UiHost::SetCardSurfaces()` | 框架仍然认识"卡片"概念 |
| ❌ 保留 `ScrollArea` 空壳类 | "能力=类型"的病没治 |
| ❌ 保留 `LeftCard` / `RightCard` 的 `Lane` | 业务概念污染 `SceneGraph` |
| ❌ 保留 `componentClipOwners_` 映射表 | 性能倒退，O(N) 重建永远存在 |
| ❌ 为 demo 加 `#ifdef DEMO_COMPAT` 分支 | 框架里出现业务判定，重构失败 |
| ❌ 保留 `RightCardScrollOffset()` API | demo 专用 API 不该出现在通用框架 |

**原则：demo 跑通靠的是"框架提供了足够通用的原语"，不是"框架保留了 demo 专用的类型"。**

### 9.7 验收清单

迁移完成后，以下**全部打钩**才算"完美运行"：

- [ ] 旧版 demo 截图 vs 新版 demo 截图，**逐像素一致**
- [ ] 所有交互（点击、拖拽、滚动、键盘）**行为一致**
- [ ] 帧时间 ≤ 旧版（允许 5% 抖动）
- [ ] 三层 lane 的 z 序**视觉一致**
- [ ] 滚动条视觉（位置、样式、淡入淡出）**一致**
- [ ] 高 DPI（125% / 150% / 200%）渲染**一致**
- [ ] 11 个原场景**全部覆盖**
- [ ] 框架代码里**搜索不到** `LeftCard` / `RightCard` / `CardSurface` / `ScrollArea`
- [ ] 框架代码里**没有** `#ifdef DEMO_COMPAT` 之类的业务分支
- [ ] demo 代码迁移量 ≤ 30 行（超出说明框架抽象不够通用）

---

## 十、一句话总结

> **目标三条：纯引擎 + 通用原语 + 原 demo 完美运行。**
>
> **上一版砍掉 `Floating` 是误判。`Floating` 是技术概念（不属于布局树的悬浮层），必须留。**
>
> **上一版保留 `ScrollArea` 是另一个误判。`ScrollArea` 是"把能力固化成类型"的错误抽象，必须删。**
>
> **本版修正 `Box` → `View`。`Container` 是抽象基类，`View` 是通用容器的具体实现（HTML `div` 的对应物）。**
>
> **最终删掉的是两类东西：**
> - **业务概念**：`LeftCard` / `RightCard` / `ArrangeCard` / `componentClipOwners_` / 5 个字体格式 / 9 个 demo 控件指针
> - **能力固化**：`ScrollArea` 类型 / `CardSurface` 别名
>
> **最终保留的是三样东西：**
> - **通用容器**：`Container`（抽象基类）+ `Row` / `Column` / `View`（具体实现）+ `LayoutBase`
> - **通用能力**：`Overflow { Visible, Hidden, Scroll, Auto }` + `scrollOffsetX/Y`
> - **三条技术 lane**：`Lane { Default, Floating, Popup }`
>
> **新地基：`Container + Row/Column/View + overflow + LayoutBase + Lane{Default, Floating, Popup}`。**
>
> **净减 1115 行，能力从"2 种布局 + 1 种滚动控件"扩展到"任意布局 + overflow 通用能力 + 三层 z 序"。**
>
> **原 demo 完美运行：约 30 行代码迁移（`ScrollArea` → `Column{overflowY=Auto}`），行为、视觉、性能完全一致。** 框架不为 demo 保留任何旧概念，demo 跑通靠的是"框架提供了足够通用的原语"。
>
> **以前加三栏要改框架源码。现在加三栏是三行代码。**
>
> **以前 Tooltip 没地方放。现在 `app.Add<Tooltip>(Lane::Floating, {...})` 一行搞定。**
>
> **以前"要滚动"必须创建 `ScrollArea{}`。现在给任意 `Container` 设 `overflowY = Auto` 就行。**
>
> **命名清晰：`Container` 是抽象基类，`Row` / `Column` / `View` 是具体布局，`overflow` 是能力，`Lane` 是分层。各司其职，没有混淆。**