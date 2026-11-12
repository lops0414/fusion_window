# A 方案 v2：多线程是能力，不是限制

> 状态：**只设计，不改源码、不编译、不运行**。所有类型、签名、文件名都是提案。
> 本版是对 v1 的**方向修正**：删除"回调只能在场景线程""用户必须自己 Post 到 UI 线程""GUI 单线程"这类 Qt 复刻。
> 本项目的既有前提是**多线程同时操作界面**：TSF 线程、渲染线程、任意应用线程都在动同一份控件/文本状态。API 必须把这件事**显式建模**，而不是把它藏起来。
> 正式铁律：**AGENTS.md R27**；配套文档：**[docs/THREADING.md](../THREADING.md)**。本文 §3 的主矩阵直接沿用 `THREADING.md` §4 的八行并追加 API 行；两边如有措辞差异，**以 `THREADING.md` / R27 为准**。
>
> 证据（已逐条核实，不是凭印象）：
> - `ui/components/inputs/text_input.hpp:2848` `textMutex_` 是 `std::shared_mutex`；`LockRead()`（:45-48）给 TSF 线程零拷贝读；`RequestHostEditLocked`（:2913-2932）在渲染线程入队并投递会话；`ApplyPendingHostEdits`（:243-251）由 TSF 线程落地；`NotifyChanged`（:2821-2828）目前**在锁内**调 `onChanged_`，这是必须改掉的既有实现细节。
> - `platform/text_service.hpp:320` `callMutex_`（`std::recursive_mutex`）串行化所有 `ITextStoreACP` 调用；`DetachInput`（:682-695）用它与控件析构互斥；`RequestLock`（:730-772）把锁请求排队、另发 `kHostReadyMessage`/`kWmAppImeGrantQueuedLock`；`ApplyPendingHostEditsNow`（:519-534）明确在 TSF 线程落地；`tsfThreadId_` 在 `:1078` 记下窗口线程。
> - `platform/ui_window.hpp`：渲染线程循环 `Capture → HybridWait`（:914、:987），`UiWindowLoop::PostCommand/RequestRedraw/Quit` 只是 `commands.push + wake.Notify()`（:1368-1384）；唤醒原语是 `FutexEvent`（`ui/core/concurrency.hpp:125-155`）。现有 `commands` 是 **SPSC**（`concurrency.hpp:37` 明说"多生产者会静默损坏队列"），所以新 API 的结构变更**不能**直接复用它。
> - `ui/core/ui_component.hpp:998-1002` `MarkContentChanged` 只写普通 bool（`dirty_/cacheDirty_/contentChanged_`），渲染线程读；`ui/components/inputs/text_input.hpp:1407` `OnChar` 持 `textMutex_`。现状的"属性 setter 无锁 + 渲染遍历"就是必须被 API 契约覆盖的既有事实。

---

## 0. 骨架与三条硬规则

### 0.1 一句话

```cpp
ui::App app({ .title = L"…", .size = { 900, 600 } });   // 一句建窗
auto& ok = app.Add<ui::Button>({ .text = L"确定" });     // 一句加控件
auto c  = ok.OnClick([&] { app.Quit(); });             // 一句订阅（默认在"派生事件的线程"跑）
return app.Run();
```

用户不需要知道"哪条线程是 GUI 线程"；需要知道的是**每个操作允许在哪些线程调用、什么时候可见、回调落在哪条线程**。这三件事都写在 §3 的矩阵里。

### 0.2 三条硬规则（先记这三条）

1. **任意线程可读写控件属性与文本；只有"结构变更"（Add / Remove / 重排 / 换父）走 `SceneInbox` 提交点。**
   属性写只做一次原子 store/exchange + 原子置脏，调用线程不等待、不重排；结构变更入 MPSC 队列，**调用线程立即返回**，场景线程在下一帧的提交点按序应用。
2. **回调默认在"触发事件的线程"上同步执行；订阅方要固定线程用 `ui::On<E>(..., ui::DeliverTo(executor), ...)`，生产者要跨线程派发用 `ui::Post<E>(widget, args...)`（默认投到帧线程）。**
   同一 `Connection` 在多个触发线程下**可能并发**（例如两个 worker 同时写同一属性）；需要串行就把回调投到一个串行 `Executor`。`Connection::Disconnect()` 任意线程可调，**返回后不会再有新的回调开始**（已在飞行的一次允许跑完）。
3. **属性路径无锁：POD 用 `std::atomic<T>`，非平凡值用 `std::atomic<std::shared_ptr<const T>>`；写 = 一次原子 store + 原子置脏位，读 = 原子 load，不做布局/绘制。** 只有两处允许序列化：结构变更（`Add/Remove` 入 MPSC、帧边界合并）与文档文本（`textMutex_`，R23 唯一例外）；渲染线程只在每帧一次的提交点取结构/布局；文本锁只覆盖"一次读写替换"的量级，用户回调一律在锁外；渲染线程绝不等待 TSF 回执（R23）。

---

## 1. 目标用户看到的完整示例

### 1.1 基本示例（10~20 行，含建窗/布局/3 控件/2 事件/IME/退出）

```cpp
#include <format>
#include "ui/api/app.hpp"

int main() {
    ui::App app({ .title = L"你好，Fusion", .size = { 720, 480 } });
    if (!app) return 1;                          // 建窗失败：app.LastError()

    auto& form  = app.Root().SetPadding(24).SetGap(12);   // 默认就是竖向流式
    auto& name  = form.Add<ui::TextInput>({ .label = L"名字", .placeholder = L"请输入…" }); // IME 自动接好
    auto& greet = form.Add<ui::TextBlock>({ .text = L"还没有点。" });
    auto& ok    = form.Add<ui::Button>({ .text = L"打招呼", .primary = true });
    auto& quit  = form.Add<ui::Button>({ .text = L"退出" });

    ok.OnClick([&] { greet.SetText(std::format(L"你好，{}", name.Text())); });
    name.OnTextChanged([&] { greet.SetText(name.Text()); });   // 只报"已上屏"的文本
    quit.OnClick([&] { app.Quit(); });                         // 标题栏 X 也会让 Run() 返回

    return app.Run();
}
```

### 1.2 多线程示例（本项目的重点：后台线程直接改 UI，不需要 Post 到"UI 线程"）

```cpp
std::jthread feeder([&] {
    for (int i = 0; i <= 100; ++i) {
        bar.SetValue(i / 100.0f);                  // 任意线程：属性写，只标脏，不重排
        name.SetText(std::format(L"进度 {}%", i));  // 任意线程：文档编辑；TSF 绑定时异步落地
        std::this_thread::sleep_for(16ms);
    }
});

// 订阅方声明：TextChanged 默认在"触发线程"（TSF 绑定后就是 TSF/窗口线程），
// 这里显式要求投到场景执行器；不是让用户自己 PostMessage。
auto c = ui::On<ui::TextChanged>(name, ui::DeliverTo(app.SceneExecutor()),
    [&](const ui::TextChangedEvent&) { status.SetText(name.Text()); });

// 生产者侧也可以显式跨线程派发一个事件（默认投到帧线程）：
ui::Post<ui::Click>(ok);

return app.Run();
```

要点：

- `bar.SetValue` / `name.SetText` / `status.SetText` 都**不需要**切到主线程、不需要等场景线程、不需要自己建队列。
- `name.SetText` 在 TSF 已绑定、且输入法正在合成时会被丢弃（现有行为，`RequestHostEditLocked` 的 `tsfComposing` 闸门）；`EditTicket` 会返回 `DroppedComposing`，不会静默成功。
- `TextChanged` 的默认回调线程是**触发线程**（TSF 绑定后是 TSF/窗口线程，纯本地是调用线程）；`ui::DeliverTo(...)` 是订阅方声明固定线程，`ui::Post<Event>(...)` 是生产者声明跨线程派发。两者都是显式 API；`Click` 默认在输入线程（现状为场景线程）。事件来源线程见 §3.4。

### 1.3 刻意没有写什么

- 没有 `PostMessage`、没有"把 lambda 丢回主线程"、没有自建 `std::thread` + 队列来改控件。
- 没有 `std::mutex`/`std::shared_mutex` 去保护控件属性；框架提供 per-widget 原子槽与原子脏位。
- 没有 `InitializeScene()`、`AddSceneComponent(id, lane, focusable)`、`UiWindowHooks`、`GalleryHost`。
- 没有 `bounds`（除非绝对定位/浮层）、没有 DIP→像素换算、没有脏矩形、没有命令列表、没有 warmup。
- 没有 TSF/IME 初始化与消息转发；`TextInput` 自动接。
- 没有 `std::cout`/`printf`（R16）。

---

## 2. 类型清单与所有权

### 2.1 公开头文件

| 头文件 | 内容 |
|---|---|
| `ui/api/app.hpp` | `App`、`AppOptions`、`Run/Quit/Batch/Valid/LastError`、`Root/Add/AddOverlay`、`OnClose/OnFrame`、`SceneExecutor/WindowExecutor`、`Diagnostics` |
| `ui/theme/theme.hpp` | `Theme`、`ColorToken`、`TextRole`、`Metrics` |
| `ui/api/widgets.hpp` | `Container/Column/Row/ScrollView/Spacer` + 24 个控件 facade + 各自 `Options` |
| `ui/core/events.hpp` | `Click/TextChanged/Toggled/ValueChanged/SelectionChanged/Submit/Focus/Key/Close`、`Connection/ScopedConnection`、`On<E>`、`DeliverTo`、`Post<E>`、`Executor` |
| `ui/api/native_ui.hpp` | 只聚合以上四个（不再含 `ui/core/default_host.hpp`） |

### 2.2 公开类型表

| 类型 | 形式 | 职责（一句话） | 谁拥有 |
|---|---|---|---|
| `ui::App` | 类，不可拷贝/可移动，`operator bool` | 唯一门面：持窗口、场景、主题、执行器；`Run()` 阻塞到窗口关闭 | 用户（栈上） |
| `ui::AppOptions` | 聚合体 | 标题、DIP 客户区尺寸、可缩放、最大化、主题、`Advanced` 逃生口 | 值 |
| `ui::Theme` | 不可变值类型（共享） | 颜色/字号/圆角/间距/控件默认高度；可在任意线程整体替换 | `App` 持 `shared_ptr<const Theme>` |
| `ui::Container` | facade 基类 | 有子控件、有布局策略；`Add<T>()`、`SetPadding/SetGap/SetLayout` | facade 由 App 注册表持有；真实容器由 `SceneHost` 持有 |
| `ui::Column` / `ui::Row` / `ui::ScrollView` | `Container` 具体类 | 竖向 / 横向流式、滚动裁剪 | 同上 |
| `ui::Spacer` | 控件 facade | 可伸缩空白 | 同上 |
| `ui::Button` 等 24 个 | 控件 facade | 线程安全的类型化句柄 + 控件专属方法/事件 | App 注册表；底层 `detail::Xxx` 由 `SceneHost` 持有 |
| `ui::WidgetHandle` | 可拷贝的轻量句柄 | `State()/Alive()/Id()`；内部 `shared_ptr<WidgetCore>`，任意线程可用 | facade 内值成员 |
| `ui::Connection` | 仅移动的 RAII 句柄 | 一条订阅；任意线程析构/Disconnect；控件先死也安全 | 用户 |
| `ui::ScopedConnection` | `Connection` 别名 | 同上 | 用户 |
| `ui::Executor` | 抽象接口 | 串行执行器：`bool Post(fn)`、`IsCurrentThread()`；App 提供 Scene/Window 两个 | `App` 持有；用户可自建 |
| `ui::DeliverTo` | tag 值 | 订阅方声明"固定投到这个 executor" | 值 |
| `ui::EditTicket` | 值类型 | `Id/State(Queued/Applied/DroppedComposing/Cancelled)`；`SetText` 的返回值 | 调用方持有 |
| `ui::WidgetCore` | **detail** | 每控件的线程安全状态：原子 state/generation、属性原子槽、无锁信号 hub、原子脏位 | `SceneHost` 持 `shared_ptr`；句柄持 `shared_ptr` |
| `ui::SignalHub` | **detail** | 无锁槽表（原子链表或原子数组 + 世代号）+ `Connection` token；退订任意线程 | 控件 core 持有 |
| `ui::Click` 等标签 / `ClickEvent` 等 | tag + 轻量聚合体 | 编译期选事件、回调参数；**不含全文** | 栈上，回调期间有效 |

### 2.3 控件 facade 与 `Options`

所有控件共用一组**方法**（不放进 `Options`，避免聚合体继承和 designated initializer 打架）：

```cpp
template <class Derived>
class WidgetFacade {
public:
    bool Alive() const noexcept;             // 任意线程
    WidgetState State() const noexcept;      // Pending / Live / Dead
    Derived& SetVisible(bool);               // 任意线程，异步生效于下一提交点
    Derived& SetEnabled(bool);
    Derived& SetWidth(float dip);            // 只改尺寸意图，不重排
    Derived& SetHeight(float dip);
    Derived& SetMinWidth(float dip);
    Derived& SetMaxWidth(float dip);
    Derived& SetAlign(ui::Align);            // Start / Center / End / Stretch
    Derived& SetName(std::wstring);          // 诊断用
    ui::RectF Bounds() const;                // 最近一次已提交布局；任意线程；Dead 时为空
    void Remove();                           // 任意线程；立即 Dead，析构在场景线程
};
```

控件专属字段进 `Options`，专属动作进 facade 方法：

| 控件 | `Options` 关键字段 | 专属方法 / 事件 |
|---|---|---|
| `TextBlock` | `text`, `style`（Body/Title/Caption） | `SetText`（任意线程） |
| `Button` | `text`, `primary`, `icon` | `OnClick` |
| `ImageButton` | `source`, `tooltip` | `OnClick` |
| `ToggleButton` | `text`, `checked` | `OnToggled` |
| `Checkbox` / `RadioButton` | `text`, `checked`, `group` | `OnToggled` |
| `Switch` | `text`, `checked` | `OnToggled` |
| `TextInput` | `label`, `placeholder`, `text`, `multiline`, `readOnly` | `SetText/Text/WithText/SelectAll/Focus`；`OnTextChanged/OnSubmit` |
| `Slider` / `Knob` | `label`, `min`, `max`, `value`, `step` | `OnValueChanged` |
| `ProgressBar` | `label`, `value`, `indeterminate` | `SetValue` |
| `ComboBox` / `ListBox` | `items`, `selected` | `OnSelectionChanged` |
| `Tabs` | `items`, `selected` | `OnSelectionChanged` |
| `ChipStrip` | `label`, `items` | `OnSelectionChanged` |
| `Table` | `columns`, `rows` | `OnSelectionChanged`（可选） |
| `ScrollBar` | `orientation`, `max` | — |
| `Badge` / `Separator` / `Avatar` | `text` / `label` / `initials` | — |
| `Spinner` | `size` | — |
| `ImageFrame` | `source`, `stretch` | — |
| `ExpandableNote` | `title`, `body`, `expanded` | `OnToggled` |

### 2.4 拥有关系

```
用户任意线程： ui::Button& / ui::WidgetHandle   ──shared_ptr──► WidgetCore（原子 state/generation/属性原子槽/SignalHub）
                                                                    │
App::Impl ── 场景线程亲和 ──► platform::detail::PlatformWindow ──► detail::SceneHost
                                                                    ├── map<WidgetId, shared_ptr<WidgetCore>>
                                                                    ├── map<WidgetId, unique_ptr<detail::UIComponent>>  // 渲染适配器
                                                                    ├── SceneInbox（MPSC，结构变更）
                                                                    ├── Theme（atomic<shared_ptr<const Theme>>）
                                                                    └── DirtySet（原子位集 + 脏 widget 列表）

用户任意线程： ui::Connection ──shared_ptr──► SlotToken（原子 cancelled；hub 节点持 weak_ptr）
用户任意线程： ui::EditTicket ──值──► 文档编辑队列（TextInput）
```

规则：

1. **控件逻辑状态在 `WidgetCore`，渲染对象在 `SceneHost`。** 句柄只碰 `WidgetCore`（任意线程），`detail::UIComponent` 只在场景线程被创建/销毁/绘制。
2. **`WidgetCore` 由 `shared_ptr` 持有**：句柄、信号 hub、在飞操作都能安全延长其生命；`SceneHost` 删除控件时先把 state 置 `Dead`，再把 `UIComponent` 移入场景线程的待回收队列，最后在场景线程析构。
3. **信号 hub 归 `WidgetCore`**；`Connection` 持 `shared_ptr<SlotToken>`，hub 节点持 `weak_ptr<SlotToken>`，控件死亡后自然失效。
4. **文本只有一份**（R23）：`TextInput::text_`。`WidgetCore` 不持文本镜像；`TextChanged` 不夹带全文（§4.7）。
5. **Theme 归 `App`**；整体替换是原子换指针，控件在下一提交点刷新。

### 2.5 五个旧入口各自收缩成什么

| 现有入口 | 收缩为 | 公开/内部 | 说明 |
|---|---|---|---|
| `UiHost`（`ui/core/host.hpp`，约 2500 行） | `detail::SceneHost` | **内部** | 保留场景/布局/事件/渲染/缓存/IME 绑定；删公开的 `BuildScene()` 虚接口、`InitializeScene()`、`AddSceneComponent()`、`SetCardLayout/SetContentLayout/SetCardSurfaces()`；迁移期留内部 `RawAdd` 给旧控件/旧页面 |
| `DefaultUiHost` | `include/demo/default_scene.hpp`（demo 自己的模块） | **非库** | 它本来就是 sample scene；新 API 不应带"库自带场景" |
| `UiWindowConfig/Hooks/Loop/RunUiWindow` | `platform::detail::PlatformWindow` + `PlatformOptions`；公开只剩 `AppOptions`（`Advanced` 保留 layers/compositionTarget/noRedirectionBitmap/manageTextService） | **内部** + 逃生口 | `onCreated/onCommand/onFrame/onAfterPresent/onShutdown/wantsFrame` 不再逐项暴露；App 只暴露 `OnClose/OnFrame/OnAfterPresent` |
| `src/demo.cpp` | 不动业务，改为 `PlatformWindow` 的消费者；`DefaultUiHost` 换 demo 自己的场景 | 应用 | demo 需要三层合成、原生子面板、ImGui、自管 TSF；它的价值是"高级逃生口还在" |
| `GalleryHost` + `gallery_scene.hpp` | `include/gallery/catalog.hpp`（17 页数据 + 控件工厂）+ `src/gallery.cpp`（main + 自检） | 应用 | 删除 `GalleryHost`；自检改为对 `Catalog` 与 `App::Diagnostics()` 取数 |

> 关键点：`host/demo/gallery/ui_window/gallery_scene` 不是五个可互相替代的入口，而是"场景层 / 应用 / 平台层 / 应用场景"四个职责。新 API 按职责分层，用户只碰 `App`。

### 2.6 进入 `detail` 的清单

- 场景：`SceneHost`、`SceneGraph`、`QuadtreeHitIndex`、`DirtyManager`、`RenderEngine`、`EventDispatcher`。
- 属性/缓存：`Property<T>`、`ColorProperty`、`TextStyleProperty`、`MakeColorProperty`、`PropertyCallback`、`RegisterAnimationSlot/AnimateSlot`、`MarkDirty/MarkContentChanged/MarkCacheDirty`、`RenderCached/ClearRenderCache`、`NeedsCacheRefresh`、`LastRebuildReason`、`WidgetCore`、`SignalHub`。
- 布局：`LayoutBase`、`VerticalStackLayout/HorizontalStackLayout/AlignmentLayout`、`SetLayoutManagedBounds`。
- 平台：`UiWindowConfig/Hooks/Loop`、`FrameCommand`、`WindowState`、`UiWindowLayer`、`RunUiWindow`、`kHostReadyMessage/kTextInputFocusMessage`。
- IME：`TextInput::BindImeWindow`、`SetImeCaretSink`、`SyncFromSharedTextStore`、`ImeCaretRect`、`ImeCaretSink`。
- 诊断：`SetCacheDiagnostics`、`FramePhaseTimes`、`OverBudgetFrameCount`、`SetDrawBudgetViolationCallback` → `App::Diagnostics()`。

### 2.7 与旧代码共存

- 旧控件仍在 `fusion::ui::detail::Button` 等；公开 facade 是 `fusion::ui::Button`。两者不冲突。
- 迁移期旧代码继续用 `detail::Button` + `UiHost::AddSceneComponent`；新代码用 `ui::Button` + `App::Add`；同一个 `SceneHost` 同时容纳（`RawAdd` + facade 走同一份 `components_`）。
- 旧公开名（`UiHost`、`RunUiWindow`）保留 `[[deprecated]]` 包装至少一个迁移周期；第 6 步才删。

---

## 3. 线程契约矩阵（核心）

### 3.1 三条线程角色（不是"一个 GUI 线程"）

| 角色 | 实际线程 | 拥有的东西 | 不做什么 |
|---|---|---|---|
| **场景线程 / 提交线程** | 现有渲染线程 | GPU、`SceneHost` 拓扑、布局、静态段缓存、命中索引、命令列表 | 不阻塞等 TSF 回执；不在持内部锁时调用户回调 |
| **窗口线程 / TSF 线程** | 现有 Win32 消息泵线程 | HWND、`ITfThreadMgr`/`ITextStoreACP`、IME、系统 caret、`SimpleTextStore::callMutex_` | 不绘制、不改场景拓扑；文档编辑只在锁会话里落地 |
| **应用线程**（任意多） | 用户自建 | 自己的业务状态、`WidgetHandle`/`Connection` | 不直接摸 `detail::UIComponent`、不直接调 TSF |

> "GUI 单线程"在本项目不存在。API 的默认假设是：**任意应用线程都可能正在改控件**。

### 3.2 线程契约矩阵（主表：`THREADING.md` §4 八行 + API 追加行）

> 前八行与 **[docs/THREADING.md](../THREADING.md) §4 的表格逐字同义**，可直接替换/追加；后面是 API 级补充，列口径完全一致：**操作 × 允许线程 × 同步机制 × 最坏阻塞**。
> "最坏阻塞"只算原子操作/锁内代码的 CPU 量级，不含 OS 抢占（与 R15 用线程 CPU 时间同一口径）；不承诺硬实时。
> **属性路径不允许出现"控件锁/读写锁"字样**（R27）：属性只用原子 load/store。

| 操作 | 允许线程 | 同步机制 | 最坏阻塞 |
| --- | --- | --- | --- |
| 读属性 | 任意 | 原子 load / 快照 load | 一次原子操作 |
| 写属性 | 任意 | 原子 store + 原子置脏 | 一次原子操作 |
| 读文本 | 任意 | `shared_lock(textMutex_)` | 一次读写替换量级 |
| 写文本（区间） | 任意 | `textMutex_` 独占 | O(改动) 替换，禁止整篇拷贝 |
| `Add`/`Remove` 控件 | 任意 | 投递到帧边界 | 入队 O(1)；重排在帧首做 |
| 订阅 / 退订 | 任意 | 订阅表原子化（无锁链表或原子数组） | 一次原子操作 |
| 布局 / 尺寸查询 | 任意 | 读已提交快照 | 一次快照拷贝 |
| 回调执行 | 触发事件的那个线程 | 不持任何锁 | 0 |
| 句柄复制 / 状态查询（`WidgetHandle`） | 任意 | 控制块 `shared_ptr` + 原子 `state/generation` | 一次原子操作 |
| `Connection` 退订 / 析构 | 任意 | `SlotToken::cancelled` 原子写；槽表延迟摘除 | 返回后不再有新回调开始；一次原子操作 |
| 生产者跨线程派发 `Post<Event>` | 任意 | 目标 executor 串行队列 + 唤醒（默认帧线程） | 一次入队/唤醒，不等待帧 |
| 焦点 / IME 绑定 | 任意调用；实际绑定场景→窗口线程 | 原子焦点意图 + 队列/窗口消息 + `callMutex_` | 入队 O(1)，不等待 TSF |
| `App::Run` / `Quit` | `Run` 仅创建线程；`Quit` 任意 | 原子 lifecycle 状态 + `FutexEvent` 唤醒 | 启动/退出一次；`Quit` 一次原子 + 唤醒 |
| 主题替换 | 任意 | 原子 `shared_ptr` exchange + 原子置脏 | 一次原子操作；重录在帧首 |
| 文本落地（内部） | 仅 TSF/窗口线程 | `callMutex_` → `textMutex_` 独占；锁外派发 | 一次 O(改动) replace（R23） |

**逐条回答（语义以表为准，实现手法只是建议）：**

- **句柄是否线程安全？** 是。`WidgetHandle` 可拷贝，内部 `shared_ptr<WidgetCore>`；`state`（`Pending/Live/Dead`）与 `generation` 是原子量，id 单调递增、永不复用。任意线程可复制/查询/调用 facade；`detail::UIComponent*` 不暴露，它的析构永远回场景线程（自定义 deleter）。
- **`Connection` 能否跨线程退订？** 能。`Disconnect()` 任意线程、O(1) 原子置 `cancelled`；返回后**不会开始新的回调**，已在飞行的一次允许完成。槽表是无锁原子链表/原子数组，退订用世代号标记、延迟摘除，不阻塞调用线程；`App::Run()` 之后析构也安全。
- **回调运行在哪个线程？** 默认：**触发事件的那个线程**（`Click`/键盘 → 输入线程，现状是场景线程；`TextChanged` → 文档落地线程，TSF 绑定后是 TSF/窗口线程；外部线程写属性触发的通知 → 外部线程）。订阅方要固定线程：`ui::On<E>(sender, ui::DeliverTo(executor), handler)`；生产者要显式跨线程派发：`ui::Post<E>(widget, args...)`（默认投到帧线程）。不持任何 GUI 锁；同一 `Connection` 在多触发线程下可能并发，要串行就投到串行 `Executor`。
- **同一属性两线程竞争写？** **最后完成原子 store 的那个生效**（原子写的自然语义；非平凡值是最后一次 `atomic<shared_ptr>::exchange`）。写 = 一次原子 store/exchange + `dirty_.store(true)`；**没有写锁、没有写序号锁、没有临界区**。读者只会读到某个完整的旧值或新值，不会读到撕裂值；跨控件不提供事务。
- **`Add/Remove` 如何合并到帧边界？** 结构变更入 `SceneInbox`（MPSC，**不能复用现有 SPSC**，`concurrency.hpp:37` 已警告多生产者会损坏队列）。`Add` 立即返回 `Pending` 句柄，场景线程在下一帧提交点 drain（≤64 个 op 或 0.25ms/帧），一次性提交结构 + 一次布局；超出预算顺延。`Remove` 立即 `Dead`，`UIComponent` 的析构延后到场景线程。调用线程从不等待场景线程。

### 3.3 文本/TSF 子矩阵（R23 红线）

| 操作 | 谁执行 | 锁 | 关键约束 |
|---|---|---|---|
| 用户按键/`WM_CHAR` | 场景线程输入派发 | `textMutex_` 唯一锁（短暂） | 若 TSF 已绑定：只 `RequestHostEditLocked` 入队 + post，不直接改 `text_` |
| `ApplyPendingHostEdits` | **TSF 线程**，且不在 `ITextStoreACP` 会话内 | `textMutex_` 唯一锁（`ApplyPendingHostEdits` :243-251） | 唯一允许 `text_.replace` 的地方；**用户回调必须移到锁外**（现在是 :2821-2828 在锁内） |
| `GetText`/`GetSelection`/`GetTextExt` | TSF 线程 | `SimpleTextStore::callMutex_`（:320）→ 内部 `LockRead` 取 `textMutex_` 共享锁 | 只读，不拷贝全文；`GetText` 只拷贝请求区间（R23 例外） |
| 渲染绘制 | 场景线程 | `textMutex_` 共享锁**只覆盖 `ComputeVisualState` 快照**（现状 :839-881），绘制在锁外 | 渲染不等 TSF 回执；写者最多等一次快照计算 |
| `SetText`（外部线程） | 调用线程入队 / TSF 落地 | 入队时 `textMutex_` 唯一锁；落地时再取 | 若合成中：丢弃并返回 `DroppedComposing`，不阻塞 |
| `DetachInput`（控件析构） | 场景线程 | `SimpleTextStore::callMutex_`（:682-695） | 先作废 `textInput_` 裸指针，再让控件析构；TSF 在飞调用被 `callMutex_` 挡住 |

> **R23 的两条方向要分开说**：
> - 渲染线程等写者：只允许"一次读写替换"的量级。`ApplyPendingHostEdits` 锁内不得有用户回调、布局、I/O、日志。
> - TSF 写者等渲染：允许等一次 `ComputeVisualState` 快照（现状），但不允许等整帧绘制。

### 3.4 事件来源线程表（默认回调线程）

| 事件 | 默认回调线程（触发事件的线程） | 备注 |
|---|---|---|
| `Click` / `Key` / `Focus` / 滚动 | **输入线程**（现状为场景/渲染线程） | 输入派发处触发 |
| `Toggled` / `ValueChanged` / `SelectionChanged` | **触发属性写的那个线程** | 输入线程点按 → 输入线程；worker 调 `SetValue` → worker；`DeliverTo` 可改投 |
| `TextChanged` / `Submit` | **文档落地线程**：TSF 绑定 → TSF/窗口线程；纯本地 → 调用线程 | 落地后、**锁外**发；要换线程用 `DeliverTo` 或 `Post<E>` |
| `Close` | **窗口线程** | 标题栏 X / Alt+F4 |
| `App::OnFrame` | **场景线程** | 每帧提交点之前 |

强制规则：

- **默认 `On<E>` 是同步调用**：在触发线程的调用栈里执行，不额外排队、不偷偷改成异步。
- **订阅方声明线程**：`ui::On<E>(..., ui::DeliverTo(executor), ...)`；`Executor` 必须 FIFO 且不并发执行同一队列，否则"固定线程"不成立。
- **生产者显式跨线程**：`ui::Post<E>(widget, args...)` 把事件投到目标 executor（默认帧线程）；不许逼用户自己拼 `PostMessage`，也不许偷偷把同步语义换成"投给 UI 线程"。
- **同一 `Connection` 不保证串行**：多个触发线程同时写同一属性时，回调可能并发；要串行就用 `DeliverTo` 投到串行 `Executor`。不同 `Connection` 更可并发。
- **回调不持任何 GUI 锁**（R27）：属性路径本身无锁（原子槽），`textMutex_` 与订阅表（无锁原子链表）都必须在调用用户回调之前放开；`TextInput::NotifyChanged` 的锁内回调是已知缺陷，必须改锁外。
- **回调里重活允许**（`THREADING.md` §5）：不持锁，所以用户可以耗时；代价由触发线程承担。场景/TSF 线程上的重活会推迟帧/IME，由用户自己负责；框架不把回调搬到"唯一 GUI 线程"。
- **回调里不建议**：阻塞等另一个回调/锁（锁序由用户负责）、直接调 TSF/`ITextStoreACP`、在 `WithText` 的 visitor 里写同一个 `TextInput`。

### 3.5 生命周期与销毁（跨线程）

1. `WidgetCore` 的 `state` 原子机：`Pending → Live → Dead`，只允许前进；`generation` 单调递增，id 永不复用（防 ABA）。
2. 句柄只碰 `WidgetCore`；`detail::UIComponent` 的 `shared_ptr` 由场景线程持有，删除时移入场景线程的待回收队列，**第 N 帧标记 Dead，第 N+1 帧才析构**，给在飞句柄调用留出安全的 weak-lock 窗口。
3. 文本操作：`SetText` 在调用线程持有 `WidgetCore` 的 shared 引用；`TextInput` 的析构在场景线程，`DetachInput` 用 `callMutex_` 与 TSF 在飞调用互斥（:682-695）。
4. `Connection` 持 `shared_ptr<SlotToken>`，`SignalHub` 节点持 `weak_ptr<SlotToken>`；控件死 → hub 死 → token 过期；`Disconnect` 先原子置 cancelled，再让槽表延迟摘除。
5. `App::Run()` 返回后：所有句柄 `Dead`，所有 `Connection` 失效；`Post` 到已停止的 executor 返回 `false`（不静默成功）。

### 3.6 可验证的"最坏阻塞"（不粉饰）

- 上面表格里的"一次原子操作/一次拷贝"是**调用线程的 CPU 量级**，不含 OS 抢占；被抢占时任何操作都可能变长。
- 如果要求硬上限，需要：属性用真正的原子槽（POD `atomic<T>`、非平凡 `atomic<shared_ptr>`）、结构队列无锁 MPSC、文本锁内绝不回调。本文按这个目标设计；`atomic<shared_ptr>` 的实际实现按 R11 实测。
- `std::shared_mutex` 的写者饥饿/读者延迟是平台实现相关的；`TextInput` 已用它，v2 不改语义，只把回调移出锁外。

---

## 4. API 层怎么表达线程能力

### 4.1 句柄：引用计数 + 世代号 + 原子状态

```cpp
enum class WidgetState : uint32_t { Pending, Live, Dead };

class WidgetHandle {
public:
    WidgetHandle() = default;
    [[nodiscard]] WidgetState State() const noexcept;   // 任意线程
    [[nodiscard]] bool Alive() const noexcept;          // State == Live
    [[nodiscard]] WidgetId Id() const noexcept;         // 永不复用
private:
    std::shared_ptr<detail::WidgetCore> core_;
};
```

- `WidgetCore` 内含 `std::atomic<WidgetState> state`、`std::atomic<uint64_t> generation`、各属性的原子槽（见 §4.2）、`std::atomic<bool> dirty`、`shared_ptr<SignalHub>`；**没有属性锁**。
- facade 持有 `WidgetHandle`（可拷贝），因此"把控件句柄传给另一个线程"是**受支持**的；不是"只能主线程用"。
- `detail::UIComponent*` 永不出现在公开 API；需要逃生口的框架代码走 `detail::SceneAccess`（仅自检/迁移）。

### 4.2 属性写：无锁原子槽（三档），不碰场景

```cpp
// 内部（提案）：按 T 选三档，属性路径不出现 mutex
struct ButtonCore {
    // 1) trivially copyable：bool/int/float/枚举/D2D1_COLOR_F
    std::atomic<bool>        visible{true};
    std::atomic<bool>        enabled{true};
    std::atomic<int>         zIndex{0};
    std::atomic<float>       width{120.0f};
    std::atomic<D2D1_COLOR_F> accent{MakeColor(0.1f, 0.16f, 0.33f)};
    // 2) 16B 可拷贝结构：D2D1_RECT_F 等；MSVC 上仍是单条原子指令级
    std::atomic<D2D1_RECT_F> bounds{D2D1::RectF()};
    // 3) 非平凡：std::wstring 等；写=一次原子 exchange，读=原子 load 拿快照
    std::atomic<std::shared_ptr<const std::wstring>> text;

    // 写属性：一次原子 store/exchange + 一次原子置脏
    void SetText(std::wstring value) {
        text.exchange(std::make_shared<const std::wstring>(std::move(value)),
                      std::memory_order_acq_rel);
        dirty.store(true, std::memory_order_release);
    }

    // 读-改-写：CAS 循环，不引锁
    template <class Fn>
    void MutateText(Fn&& fn) {
        auto current = text.load(std::memory_order_acquire);
        for (;;) {
            auto next = std::make_shared<const std::wstring>(fn(*current));
            if (text.compare_exchange_weak(current, next,
                    std::memory_order_acq_rel, std::memory_order_acquire)) {
                break;
            }
        }
        dirty.store(true, std::memory_order_release);
    }

    std::atomic<bool> dirty{true};   // 渲染线程每帧 exchange(false) 一次
};
```

- **属性路径没有锁**：POD 用 `std::atomic<T>`；`D2D1_COLOR_F`/`D2D1_RECT_F` 这类可拷贝 16B 结构也用 `std::atomic<T>`（MSVC 上是单条原子指令级）；`std::wstring`/`std::vector` 等非平凡值用 `std::atomic<std::shared_ptr<const T>>`，读端拿到的 `shared_ptr` 保证生命周期，写端一次 `exchange`。
- 写只改数据 + `dirty.store(true)`；不重排、不重建命令列表、不碰布局。
- 各属性是**独立原子槽**：不同属性互不阻塞；读者可能读到"属性 A 已新、属性 B 还旧"的混合版本，这是允许的（R27 要的是"任意线程可写且无锁"，不是整控件事务）。
- 渲染线程每帧 `dirty.exchange(false, acq_rel)` 一次；多个线程重复置脏是幂等的。
- `Mutate` 的 CAS 循环在冲突时重试，不丢更新、不引锁。
- **例外**：`TextInput::text_` 不适用本节；它按 R23 保留唯一副本 + `textMutex_`（文本上做不到"无锁 + 零拷贝"），见 §3.3/§4.7。上面三档原子槽用于 `TextBlock`/`Button` 等普通属性。
- 现有 `Property<T>` 的裸 `T value_`（`ui_component.hpp:567`）就是**要修的技术债**：换成上述三档原子槽，不是"禁止跨线程写"。

### 4.3 结构变更：MPSC 提交点

```cpp
struct SceneOp {
    enum class Kind { Add, Remove, Move, Reparent, SetLayout } kind;
    WidgetId id;
    std::shared_ptr<WidgetCore> core;   // Add 时由调用线程分配
    std::shared_ptr<detail::UIComponent> component; // 旧控件迁移期用
    // ...
};

class SceneInbox {   // 多生产者 / 单消费者；不能复用现有 SPSC
public:
    bool Push(SceneOp op);   // 任意线程；无锁 MPSC 或短临界区
    bool Pop(SceneOp& out);  // 场景线程
};
```

- `Add` 在调用线程 `make_shared<WidgetCore>` + 分配 id；`WidgetHandle` 立即可用（`Pending`）。
- 场景线程每帧 `Pop` 到 `kStructureOpsPerFrame` 或 `0.25ms` 为止；**一次**结构提交 + 一次布局，绝不每来一个 `Add` 重排一次。
- 超过预算的 op 顺延到下一帧；`Add` 的 `Pending` 状态就是这个语义，不是失败。
- 现有 `PmrRecyclingSPSCQueue`（`concurrency.hpp`）只用于"窗口线程→场景线程"的命令，**不**承担多生产者结构变更；需要新增 MPSC（例如带原子栈的节点池，或 `std::mutex + deque` 的短临界区，二者择一，benchmark 决定）。

### 4.4 订阅与跨线程派发：`On<E>` / `DeliverTo` / `Post<E>`

```cpp
namespace ui {

struct DeliverTo { Executor& executor; };   // 构造：ui::DeliverTo(exec)

// 订阅默认：在"触发事件的线程"同步执行（THREADING.md §5）
template <class E, class Sender, class F>
    requires EventTraits<E>::template accepts<Sender>
[[nodiscard]] Connection On(Sender& sender, F&& handler);

// 订阅方声明固定线程：投到串行 executor 后执行
template <class E, class Sender, class F>
    requires EventTraits<E>::template accepts<Sender>
[[nodiscard]] Connection On(Sender& sender, DeliverTo delivery, F&& handler);

// 生产者显式跨线程派发：把一次事件投到目标 executor（默认帧线程）
template <class E, class Sender, class... Args>
void Post(Sender& sender, Args&&... args);
template <class E, class Sender, class... Args>
void Post(Sender& sender, Executor& executor, Args&&... args);

// 成员函数版本（可读性）
template <class E, class Sender, class C>
[[nodiscard]] Connection On(Sender& sender, void (C::*method)(const E&), C* self);
template <class E, class Sender, class C>
[[nodiscard]] Connection On(Sender& sender, DeliverTo delivery, void (C::*method)(const E&), C* self);

} // namespace ui
```

- **订阅表无锁**：`SignalHub` 用原子链表/原子数组（`atomic<SlotNode*> head` 或原子发布数组），订阅 = 一次原子 `exchange`/CAS 发布；退订 = 一次原子 `cancelled` store；派发 acquire-load 遍历，节点用 hazard/epoch 延迟回收。**没有订阅表锁**，也不在派发路径上取锁。
- `App::SceneExecutor()` / `App::WindowExecutor()` 是框架提供的两个串行执行器；`Executor::Post(fn) -> bool` 必须 FIFO，且**同一执行器不并发执行**（否则"固定线程"不成立）；返回 `false` 表示执行器已停。
- 自定义线程：实现 `Executor`（一个队列 + 自己的 pump），或使用 `ui::ManualExecutor`；框架不替用户建线程。
- `Post<E>` 的事件负载必须可移动/可拷贝且不含全文；`TextChanged` 只带 revision/区间，所以可安全跨线程。
- **`Post<E>` 不是 `std::function` 的通用线程池**：只派发事件；用户自己的长任务请用自己的线程池，完成后用属性写直接更新 UI（属性写本来就是任意线程）。
- 默认目标：`Post<Event>(widget, args...)` 投到**帧线程（场景线程）**；要别的线程用重载 `Post<Event>(widget, executor, args...)`。不许偷偷把同步语义改成异步——`On` 与 `Post` 是两个不同 API。

### 4.5 `Connection` 的线程安全

```cpp
class Connection {
public:
    Connection(Connection&&) noexcept;
    Connection& operator=(Connection&&) noexcept;
    ~Connection();                       // 任意线程
    void Disconnect() noexcept;          // 任意线程；O(1)
    bool Connected() const noexcept;     // 任意线程
};
```

- 内部 `shared_ptr<SlotToken>`；`SlotToken { std::atomic<bool> cancelled; std::atomic<uint64_t> generation; }`；`SignalHub` 节点持 `weak_ptr<SlotToken>`；槽表是**无锁原子链表**：`std::atomic<SlotNode*> head`，订阅用 `head.exchange(newNode)` 发布，派发 acquire-load 遍历并 `weak.lock()` 检查 token，节点用 hazard/epoch 延迟回收。没有订阅表锁。
- `Disconnect()`：`cancelled.store(true)`；**返回后不会再开始新的回调**；已开始的一次允许完成。节点延迟摘除，退订不遍历、不等待派发。
- 不提供 `DisconnectAndWait()`（避免把调用线程挂在场景/TSF 线程上）；需要"完全静默"时，在目标执行器上排一个屏障任务（`Post` 一个空任务再继续）。
- `Connection` 跨线程析构安全；`App::Run` 结束后析构也安全（token 仍有效，只是不再派发）。

### 4.6 回调线程规则（与 `THREADING.md` §5 对齐）

- **默认：在触发事件的线程执行**。`Click`/键盘 → 输入线程（现状是场景线程）；`TextChanged` → 文档落地线程（TSF 绑定后是 TSF/窗口线程）；外部线程写属性触发的通知 → 外部线程。
- **订阅方声明固定线程**：`ui::On<E>(sender, ui::DeliverTo(executor), handler)`；这是跨线程订阅的唯一方式，不逼用户自己维护队列。
- **生产者显式跨线程派发**：`ui::Post<E>(widget, args...)`；默认投到帧线程。两个方向都显式，不存在"偷偷改线程"。
- **回调不持任何 GUI 锁**（R27）：属性路径本身无锁（原子槽），`textMutex_` 与订阅表（无锁原子链表）都必须在调用用户回调之前放开；`TextInput::NotifyChanged` 的锁内回调是已知缺陷，必须改锁外。
- **回调里重活允许**（`THREADING.md` §5）：不持锁，用户可以耗时；代价由触发线程承担。场景/TSF 线程上的重活会推迟帧/IME，由用户自己负责；框架不把回调搬到"唯一 GUI 线程"。
- **同一 `Connection` 不保证串行**：多个触发线程可能并发（例如两个 worker 同时写同一属性）；要串行就用 `DeliverTo` 投到串行 `Executor`。不同 `Connection` 更可并发。
- `On` 不复制事件负载里的文本；`Post` 也不复制全文（事件本身无全文）。

### 4.7 文本 API（多线程版）

```cpp
class TextInput {
public:
    // 任意线程：完整拷贝，O(N)。不要在大文档的每键回调里调。
    [[nodiscard]] std::wstring Text() const;

    // 任意线程：持读锁回调，零拷贝；visitor 内不要写同一个 TextInput。
    void WithText(std::function<void(std::wstring_view)> visitor);

    // 任意线程：返回 ticket；TSF 绑定时异步落地，纯本地时同步落地。
    [[nodiscard]] EditTicket SetText(std::wstring text);
    [[nodiscard]] EditTicket Insert(std::wstring_view text, size_t at);
    [[nodiscard]] EditTicket ReplaceRange(size_t start, size_t length, std::wstring_view text);

    [[nodiscard]] uint64_t Revision() const noexcept;   // 原子/共享锁读，单调递增
    [[nodiscard]] bool IsComposing() const noexcept;    // 输入法合成中
};

struct TextChangedEvent {
    TextInput& sender;
    uint64_t revision;        // 落地后的版本
    size_t start, oldEnd, newEnd;
    bool fromHost;            // true=宿主/程序；false=IME
};
```

- **事件不带全文**（R23）：要文本用 `Text()`（拷贝）或 `WithText()`（零拷贝、持锁）。
- `SetText` 的三种结果：
  - TSF 已绑定：`Queued`（入 `pendingHostEdits_`，TSF 线程下一会话落地）；
  - TSF 未绑定：`Applied`（调用线程持唯一锁直接替换）；
  - 输入法合成中：`DroppedComposing`（现有 `RequestHostEditLocked` 闸门；不静默）。
- `Text()` 在 TSF 写者持唯一锁时最多等一次 replace（R23）；`WithText` 持读锁期间写者会等 visitor，因此 visitor 必须短。
- 渲染线程只在 `ComputeVisualState` 快照期间持读锁（现状），绘制不持锁；所以 TSF 写者不会等一整帧。

### 4.8 与 TSF 链路对接（不变的部分）

- `App` 仍用 `manageTextService=true` 的 `PlatformWindow`：`kHostReadyMessage → InitTextService/AttachTextServiceHost`，`kTextInputFocusMessage → BindTextInput`。
- `SceneHost` 在焦点变化时注入 `ImeCaretSink` 并 `BindImeWindow`（`host.hpp:2306-2312` 的顺序必须保留：先 sink 后绑窗口）。
- 文档编辑仍只走 `SimpleTextStore` 的锁会话：`RequestHostEditSession` 只 post 一条消息；`ApplyPendingHostEditsNow` 在 TSF 线程、锁外落地；`DetachInput` 用 `callMutex_`。
- **唯一必须改的既有实现**：`TextInput::NotifyChanged`（:2821-2828）现在在 `textMutex_` 内调用户回调。要支持公开 `OnTextChanged`，必须改成"锁内记 revision/区间 → 解锁 → 由文档提交点派发事件"；否则用户回调里 `Text()`/`WithText()` 会自锁。

---

## 5. 数据竞争的行为定义与可验证性

### 5.1 两个线程同时改，算什么？

| 场景 | 语义 |
|---|---|
| **不同控件、同一属性** | 完全独立：各自的原子槽；互不阻塞；都在下一帧被渲染消费。顺序无意义。 |
| **同一控件、不同属性** | 各自是独立原子槽，**互不阻塞**；不会因为写 `visible` 而阻塞写 `accent`。读者可能看到"属性 A 已新、属性 B 还是旧"的混合版本；这是允许的（R27 不要求整控件事务）。 |
| **同一控件、同一属性** | **最后完成原子 store/exchange 的那个生效**（原子写的自然语义）。`Mutate` 用 CAS 循环，冲突重试，**不会丢更新**。读者只会读到某个完整旧值或新值，不会读到撕裂值；没有写锁、没有写序号锁、没有临界区。 |
| **同一属性：`Mutate` 与直接 `store` 竞争** | CAS 成功的那次与 `store` 按各自的原子顺序线性化；最终值是最后一次成功写。`Mutate` 的基于旧值的计算可能被 `store` 覆盖，这是"最后写入优先"的必然结果，不是丢更新。 |
| **`Add` 与 `Remove` 竞争** | id 单调递增、永不复用；`Remove` 先置 `Dead`，之后的属性写/`Add` 同 id 一律丢弃或新建 id；不会 ABA。 |
| **文本写与文本写** | TSF 绑定时按 `pendingHostEdits_` FIFO 落地；纯本地时按 `textMutex_` 线性化；`textVersion_` 单调递增，读者看到完整替换，不会看到半段文本。 |
| **文本写与 IME 合成** | 合成期间宿主编辑被丢弃（`DroppedComposing`），这是现有的正确行为（`RequestHostEditLocked` 闸门），不是竞争。 |
| **跨控件"事务"** | **v1 不提供**。`ui::Batch([&]{ a.SetX(); b.SetY(); })` 只合并脏位、减少提交次数，不提供跨控件隔离；读者可能看到 A 新 B 旧。需要跨控件一致性的场景，只能在 `App::OnFrame`（场景线程、提交点）里一次性应用，仍不保证读端隔离。 |
| **同一 `Connection` 回调** | **不保证串行**：同一触发线程（如输入线程/TSF 线程）上串行；多个外部线程同时写属性触发时可并发。要串行就把回调 `DeliverTo` 到串行 `Executor`。不同 `Connection` 更可并发。 |
| **外部线程写属性和回调** | 通知在**触发属性写的那个线程**上执行（`THREADING.md` §5）；不是被搬到场景线程。 |
| **`Disconnect` 与回调** | 返回后不再有新回调开始；已在飞行的一次跑完。不会有"销毁后再回调"的 UB。 |

### 5.2 用 `aver::verify` 把不变量语义化（不是当业务判断）

```cpp
// 1) 控件状态机：只能 Pending→Live→Dead
aver::verify(next == WidgetState::Dead || prev != WidgetState::Dead,
    "控件状态从 Dead 回退：句柄的世代号会失效，后续写入可能落到已回收的对象上");

// 2) 属性槽必须真的是无锁的（R27）
aver::verify(ButtonCore::accent.is_lock_free(),
    "16B 属性原子槽不是 lock-free：属性路径退化成隐式锁，违反 R27");
aver::verify(name.text.load(std::memory_order_acquire) != nullptr,
    "非平凡属性原子槽发布了空快照：读者会拿到空值");

// 3) 回调绝不能在文档锁内执行
aver::verify(threadLocal.documentLockDepth == 0,
    "用户回调在 textMutex_ 持锁期间执行：回调里 Text()/WithText() 会自锁");

// 4) 只有 TSF 线程能落地宿主编辑
aver::verify(GetCurrentThreadId() == TextService::Instance().TsfThreadId(),
    "非 TSF 线程直接改 text_：会打乱 ITextStoreACP 的文档状态机");

// 5) 编辑计数守恒（现有 hostEditsEnqueued_/Applied_/Dropped_ 可复用）
aver::verify(enqueued == applied + pending + dropped,
    "TSF 文档编辑计数不守恒：有编辑被丢失或重复落地");
```

- 断言只放在**错误即不可继续**处（指针/句柄、状态机、锁序、计数守恒）；不要拿它做"业务是否通过"的判定。
- 热路径不放大范围断言；`documentLockDepth` 这类 thread-local 检查只在回调入口做一次。
- MSVC 没有 TSAN；靠"不变量 + 锁序检查 + 压测"补。建议 `FUSION_THREAD_DIAG=1` 打开：
  - `thread_local` 锁序栈（`inbox < textMutex < callMutex`；属性路径没有锁，不参与锁序）；
  - 回调入口检查 `documentLockDepth==0`；
  - 每帧提交点检查 `commitSeq` 单调；
  - `SetText` 的 `EditTicket` 状态机检查。

### 5.3 压测设计（迁移时落地，不是本稿实现）

| 测试 | 内容 | 通过标准 |
|---|---|---|
| `FUSION_THREAD_STRESS=1` | 4 个 worker 线程各 60Hz 改不同控件的不同属性；1 个线程改同一属性 | 10 分钟无崩溃、无 `aver` 失败；`peakMs < 3`；最终值属于"最后一次写"的合法集合 |
| 文本并发 | TSF 线程连续输入 + worker 线程 `SetText` + 场景线程绘制 | `caretVis=1`；输入延迟 p50/max 有记录；`over=0`；`enqueued==applied+pending+dropped` |
| 结构竞争 | N 线程同时 `Add/Remove` 不同控件 | `Pending→Live→Dead` 单调；id 无重复；每帧提交数 ≤ 预算；无悬垂 |
| 订阅竞争 | 一线程高频 `On/Disconnect`，另一线程高频点击 | 无回调在 `Disconnect` 返回后开始；无崩溃；订阅表不泄漏 |

---

## 6. 帧预算 <3ms 与多线程的冲突处理

### 6.1 属性写不在渲染路径上

- `Set*` 只做：一次原子 store/exchange（POD 或 `atomic<shared_ptr>`）→ `dirty.store(true, release)`。**没有锁、没有重排、没有命令列表**。
- 不做：布局、`SetLayoutManagedBounds`、命令列表重建、任何场景操作。
- 渲染线程每帧对每个 widget `dirty.exchange(false, acq_rel)` 一次（或扫原子位集）；只有 true 的才读属性、重录；属性读本身就是原子 load，不逐控件加锁。

### 6.2 结构变更合并到帧边界

- `SceneInbox` 每帧只在一个提交点 drain：`kStructureOpsPerFrame=64` 或 `0.25ms` 预算，先到先得。
- 一次 drain 后只做**一次**结构提交 + **一次**布局；新增控件首次显示走 warmup。
- 超预算的 op 顺延；`Add` 的 `Pending` 语义允许这样，不会让调用线程等。
- 风险：一次 `Add` 一棵很深的子树，单次布局仍可能超 3ms；这个不能靠队列解决，只能靠"新增控件数量上限/懒构建/预热"（§9 R7）。

### 6.3 文本锁的持有时间

- `ApplyPendingHostEdits`（TSF 线程）：唯一锁内只做 `text_.replace` + 版本/选区更新；**不做**用户回调、布局、日志、D2D。
- 渲染线程：共享锁只覆盖 `ComputeVisualState`（现状 :839-881），绘制在锁外；因此 TSF 写者不会被一整帧卡住。
- 用户 `WithText`：持读锁执行 visitor；visitor 长 = 写者等得久；文档明确要求短。
- 文档说"最坏 O(改动)，扩容时 O(N)"，不撒谎；大文档的整篇 `SetText` 本来就是 O(N)，这是用户选择。

### 6.4 事件与 `Post` 的预算

- `On` 默认同步，无队列、无额外唤醒；回调耗时算在**触发线程**上（可能是场景/TSF/worker），且回调不持 GUI 锁。
- `Post<E>` 每事件一次队列 push + 目标 executor 唤醒；默认目标是帧线程；事件负载小（无全文），不会复制文档。
- 同一帧内大量 `Post` 合并到目标 executor 的下一轮 FIFO，不逐事件唤醒渲染线程。
- `SignalHub` 是无锁原子链表/原子数组：派发 acquire-load 遍历槽，不持锁；订阅/退订都是一次原子发布/原子 store（节点延迟回收）。订阅数通常 <10，遍历 O(#handlers) 可忽略。

### 6.5 实测计划（R15 口径）

- 静止 / 滚动 / 切页三场景：沿用现有画廊自检，要求 `peakMs` 与 `over=0`（Release 与 Debug 都报）。
- 新增"并发写"场景：8 个 worker 线程 60Hz 改属性 + 滚动 + TSF 输入；记录：
  - `peakMs`、`over`；
  - `SceneInbox` 每帧提交数与提交耗时；
  - `textMutex_` 写者等待直方图（p50/p99/max）；
  - 事件回调耗时 p99。
- 结论必须同时给 Release/Debug；不许只报 CPU 好看的数。

---

## 7. 布局与尺寸（保留：全 DIP、默认竖向流式）

### 7.1 坐标与 DPI

- 所有公开数值都是 DIP（1 DIP = 1/96 英寸）：窗口 `size`、`SetWidth/SetHeight`、`Theme` 字号、`Padding`。
- `AppOptions::size` 是客户区逻辑尺寸；平台层做 `AdjustWindowRectExForDpi` 与 `DpiScale` 乘法（现有 `RunUiWindow` 已这么做，见 `ui_window.hpp` 的 `logicalWidth * dpiScale`）。
- `WM_DPICHANGED` 由 `PlatformWindow` 内部处理：重新 `UpdateViewport`、标记尺寸脏、下一提交点重排；用户代码不出现 `dpiScale`。
- D2D 侧 `SetDpi(96*scale, 96*scale)`，控件坐标始终 DIP。

### 7.2 默认布局

- `App::Root()` 默认 `Column`：主轴按 `SizeHint().height` 排列，间距 `gap`；交叉轴默认 `Stretch`。
- 根内容超出高度：v1 自动包 `ScrollView`，滚动由框架负责，用户不写脏区/滚动。
- `Row`：主轴水平，交叉轴默认 `Stretch`；`flex` 只在 `Row/Column` 内生效。
- `AddOverlay<T>`：进 `Floating` lane，必须给 `RectF`，不参与流式布局。
- `ScrollView` 的平移继续用变换矩阵整段重放（不是 `DrawImage(commandList, offset, ...)`，见 R15 踩坑）。

### 7.3 尺寸三档

1. **自动（默认）**：`SizeHint()`；非文本控件用 `Theme::Metrics` 默认高度表，文本控件按 `Measure(availableWidth)`。
2. **显式**：`.SetWidth(n)` / `.SetHeight(n)` / `.SetMinWidth(n)` / `.SetMaxWidth(n)`，DIP。
3. **绝对**：`AddOverlay` + `RectF`；`SetBounds()` 只建议浮层/画布类自绘。

### 7.4 默认高度表（来自现有画廊/演示的实际用法）

| 控件 | 默认高（DIP） | 备注 |
|---|---:|---|
| `Button` / `ImageButton` | 36 | 画廊用 44；主题可配 |
| `TextBlock` | 按内容测 | v1 先按 `18 × 估算行数`，Measure 后精确 |
| `TextInput` 单行 / 多行 | 56 / 132 | 画廊用 60/132 |
| `Checkbox` / `RadioButton` / `Switch` | 34 | |
| `ToggleButton` | 40 | |
| `Slider` | 52 | |
| `Knob` | 92 | |
| `ProgressBar` | 50 | |
| `Badge` / `Separator` | 26 | |
| `Avatar` | 40 | |
| `Spinner` | 36 | |
| `ComboBox` | 42 | |
| `ListBox` | 140 | 可覆盖 |
| `ChipStrip` | 68 | |
| `Tabs` | 42 | |
| `Table` | 行数 × 行高 + 表头 | |
| `ImageFrame` | 100 | |
| `ExpandableNote` | 88（收起）/ 展开后自动 | |
| `ScrollView` | 剩余空间 | 根容器自动包 |

> 现状 `VerticalStackLayout` 把 `item->Bounds().height` 当固有高度（`layout.hpp:31-35`），没有 `Measure/SizeHint`。第 3 步迁移才加测量接口；老控件先用表兜底。

### 7.5 脏区/静态段缓存/动画归谁

| 用户动作 | 框架内部 | 重绘范围 | 用户要做 |
|---|---|---|---|
| `Add/Remove` | `SceneInbox` + 结构脏 + 命中索引脏 | 下一提交点整树重排一次；新控件首次录缓存 | 无；批量 `Add` 用 `App::Batch` |
| 属性写 | 原子 store/exchange + 原子脏位 | 只有该控件缓存重录（内容脏） | 无 |
| 位置变化（滚动/布局平移） | 只标 `dirty_`，不置 `cacheDirty_` | 缓存按局部坐标重放 + 平移 | 无 |
| 尺寸变化（SetHeight/窗口 resize/DPI） | 宽高比较 | 该控件重录；尺寸变化大时整段重建 | 无 |
| 显示/隐藏 | `SetOwnerHidden` | 保留缓存，切回直接重放 | 无 |
| 动画 | `RegisterAnimationSlot`/`Animate` | frame-tick 直绘，不进静态段 | 调动画 API |
| 首帧/新页 | Warmup | 首帧前预录 | 无；App 自动 |

- 用户不接触 `MarkDirty`/脏矩形/命令列表/warmup；没有公开入口。
- `SupportsCachedRendering()==false` 的控件（TextInput/ProgressBar 等）每帧直绘，仍计入重建分子；可缓存控件只有尺寸变化才重录。

---

## 8. 迁移路径：6 步，每步独立编译/自检

总原则：

- 新 API 是"加一层"，不是先拆旧；每一步都能单独 `cmake --build`，都有可回滚的 commit 边界。
- 画廊 17 页 + 自检是硬门槛：每一步之后 `FUSION_GALLERY_SELFTEST=1` 必须 `pages=17 failures=0`、`over=0`。
- demo 的 `verify.ps1 -Mode Native/-Visual` 不能被弄红。
- 线程契约从第 1 步就写进测试，不能最后补。

| 步 | 改什么 | 能独立编译？ | 自检/验收 | 回滚边界 |
|---|---|---|---|---|
| **1. 影子层** | 新增 `ui/api/app.hpp/theme.hpp/widgets.hpp/events.hpp` + `src/hello_app.cpp`（target `ui_hello`）。`App` 内部先包现有 `RunUiWindow` + 最小 `SceneHost`；`WidgetHandle` 的 `Pending/Live/Dead` 与 `WidgetCore` 骨架先落地 | ✅ 只加文件 | `ui_hello` 手动跑；旧二进制不变；Native 自检照旧 | 删新增文件/target |
| **2. 抽 Catalog** | `gallery_scene.hpp` 的 17 页数据抽成 `gallery/catalog.hpp`；`GalleryHost` 改为调用 Catalog | ✅ 只改 gallery 内部 | 17 页、`failures=0`、`over=0`；滚动/切页/IME 照旧 | 保留旧实现一个 commit |
| **3. 核心线程化 + 3 控件试点** | `WidgetCore` 原子槽/脏位/`SceneInbox` MPSC；给 `UIComponent` 加 `SizeHint/Measure` 默认实现；Button/TextBlock/TextInput 三个 facade 走新路径；**旧页面继续走旧路径** | ✅ 新旧混排 | 旧 `GalleryHost` 的 Home + Basic input 两页用新 core 重写；17 页自检全绿；并发写测试初版 | 两页切回旧 builder |
| **4. App 接平台层 + 事件线程** | `App` 持 `platform::detail::PlatformWindow`；`UiWindowLoop`/`FutexEvent` 接 `SceneInbox`；`On/Post` + `SceneExecutor/WindowExecutor`；把 `TextInput::NotifyChanged` 改成锁外派发 | ✅ | `ui_hello` 走新 App；`ui_gallery` 仍旧；demo Native/Visual 全绿；文本回调锁外断言通过 | `RunUiWindow` 旧包装 |
| **5. 全量画廊 + 文本并发** | 17 页全迁 `App + Catalog`；删除 `GalleryHost`；`DefaultUiHost` 移出库；TSF 线程/场景线程并发文本测试 | ✅ | 17 页 + 自检 + 三场景预算（静止/滚动/切页），Release/Debug `over=0`；`torture_input.ps1` 全绿 | 保留 `GalleryHost` deprecated 分支 |
| **6. 删旧入口 + 收口** | 删除/隐藏 `UiHost` 公共构造、`AddSceneComponent`、`SetCardLayout/SetContentLayout/SetCardSurfaces`、`RunUiWindow` 公开形态；`ui/api/native_ui.hpp` 只聚合新头 | ✅ | 两套自检 + `-Mode Native/-Visual/-GalleryIme/-Stats/-Refactor`；`FUSION_THREAD_STRESS=1` 压测 | 最后 release tag |

### 8.1 结构变更投递到帧边界会不会影响 17 页 gallery 自检？

**结论：不会改变页数、页序、切页语义与帧预算；但测试侧的“立即可见”假设要改成 Pending-aware。**

理由：

- 现有 gallery 的切页是**显隐**（`GalleryHost::ShowPage` 对 `SetSceneComponentVisible`），不是每次 `Add/Remove`；17 页只在首次访问时 `BuildPageContents` 各加一次控件。帧边界合并只影响“首次访问那一页”的第一次出现：控件在下一帧 `Pending→Live`，不是丢失。
- 自检定时器 200ms 一步，远大于一帧（16ms）；只要每步前把 `SceneInbox` drain 掉（或测试显式 `App::FlushSceneForTest()`），采样不会撞上 Pending。`FUSION_GALLERY_PAGE=n` 在 `onCreated` 里设置时同理，首帧提交后即可见。
- `PageComponentCount()` / `FindPageComponent()` 必须按**逻辑 id**（`Pending` 也算本页）返回，不能等 `detail::UIComponent` 创建；动画探针如果要直接摸 `detail::Xxx`，在 Pending 时返回空即可，等下一帧再采样。
- 预热（`PrepareWarmupPass`）必须在**提交点之后**画；否则会把还没 `Live` 的页当成空页。实现上每轮 warmup 先 drain `SceneInbox`，再 `Render`。
- 风险不在自检通过与否，而在“首访页慢一帧”是否被误判为闪烁；`ShowPage` 可以保持旧页可见直到新页 `Live`（双缓冲切页），或接受一帧空白。v1 建议：首次访问时同步 `FlushSceneForTest()`（仅测试/构建期）规避。

### 8.2 每步验证命令（R15/R22/R26）

```powershell
# 编译（后台跑，禁止前台挂几分钟）
cmake --build build --config Release
cmake --build build --config Debug

# demo 自检
artifacts/selftest/entrypoint/verify.ps1 -Mode Native
artifacts/selftest/entrypoint/verify.ps1 -Mode Visual

# 画廊 17 页 + 自检（窗口在前台，脚本不改窗口尺寸）
$env:FUSION_GALLERY_SELFTEST = "1"
.\build\Release\ui_gallery.exe
# 通过标准：gallery: selftest summary pages=17 navItems=17 failures=0
#           gallery: draw firstMs=… peakMs=… wallPeakMs=… budgetMs=3.00 over=0
#           gallery: selftest PASS
```

- 第 3/5/6 步动输入/文本后：追加 `artifacts/selftest/torture_input.ps1`（12 阶段，`caretVis=0` 即 FAIL）+ 输入延迟 p50/max。
- 第 3 步起：`FUSION_THREAD_STRESS=1` 跑并发属性写/结构竞争/订阅竞争；`FUSION_THREAD_DIAG=1` 开锁序与回调锁检查。
- 每一步改绘制路径都跑"静止 / 滚动 / 切页"三场景，Release 与 Debug 都报 `peakMs`。
- 自检脚本不得改窗口大小/位置/最大化（R26）。

### 8.3 独立可编译边界

- 第 1 步：只加新头 + 新 target，旧源文件一行不改 → 独立编译。
- 第 2 步：只改 `gallery` 内部 → 独立编译。
- 第 3 步：`SizeHint` 是非纯虚默认实现（老控件零改动）；`WidgetCore` 只接 3 个控件，其余 21 个走旧路径 → 混合编译。
- 第 4 步：`RunUiWindow` 保留 deprecated 包装；demo 仍可只调旧名 → 双入口并存。
- 第 5 步：`GalleryHost` 删除只影响 gallery 应用，不影响库与 demo。
- 第 6 步：删除旧公开 API 才是 breaking change；前五步 additive。

---

## 9. 已知风险与没把握的地方

### R1（高）现有 24 个控件没有线程安全属性，`WidgetCore` 要"套"上去

- 症状：属性写路径改了，但控件内部仍直接读 `text_/bounds_/hovered_` 等普通字段；渲染线程与外部写线程仍可能数据竞争。
- 根因：`MarkContentChanged` 只写普通 bool（`ui_component.hpp:998-1002`）；`Property<T>` 里是裸 `T value_`（`ui_component.hpp:567`），跨线程赋值是数据竞争；24 个控件的属性/状态分散在各自类里。按 R27，这**是要修的技术债**，不是"禁止跨线程写"的理由。
- 备选：
  - A（本文）：只把 **facade 暴露的属性**换成 `WidgetCore` 的原子槽；场景线程在提交点把原子槽的值推给 `detail::Xxx`（`detail::Xxx` 仍只在场景线程被写）。控件私有状态不承诺跨线程。
  - B：把 24 个控件全部改成"只读 core 原子槽"的无状态渲染器；工作量大，但最干净。
- 没把握：A 的"场景线程把原子槽的值推给 `detail::Xxx`"仍会改 `detail::Xxx` 的普通字段；如果某个外部线程绕过 facade 直接拿 `detail::Xxx` 写，仍会竞争。公开 API 必须不暴露它。

### R2（高）句柄生命周期 vs 任意线程在飞调用

- 症状：`Remove()` 后另一个线程还在 `SetText`/`WithText`，控件析构与调用竞速。
- 根因：`UIComponent` 由场景线程 `unique_ptr` 持有；跨线程调用需要延长生命。
- 备选：`WidgetCore` 用 `shared_ptr`；`detail::UIComponent` 由场景线程持 `shared_ptr`，删除时"先 Dead、后回收"两阶段；文本操作走 `TextInput` 的 `shared_ptr` + `DetachInput`。
- 没把握：`shared_ptr` 的最后一个引用若在调用线程释放，析构会落在错误线程；必须用自定义 deleter 把析构投回场景线程。这个机制容易写错。

### R3（高）`TextChanged` 回调必须移出 `textMutex_`，但不能复制全文

- 症状：直接在现有 `NotifyChanged`（:2821-2828）锁内调用户回调 → 用户 `Text()` 自锁；若改成"先拷贝全文再回调" → 违反 R23。
- 根因：现有回调在锁内；R23 禁止镜像/快照全文。
- 备选：
  - A：锁内只记录 `(revision, start, oldEnd, newEnd)`，解锁后由文档提交点派发事件；事件无全文；用户要文本用 `WithText`（重新加锁）。这是本文默认。
  - B：回调参数给一个"仅在缺失锁时有效"的 view，但 TSF 线程可能同时写，安全边界说不清，不建议。
- 没把握：`WithText` 在 TSF 回调里再取共享锁，如果 TSF 线程已经释放唯一锁，安全；但若事件派发点仍在某个 TSF 会话里，锁序要重新审。需要专门锁序评审。

### R4（高）现有队列是 SPSC，多线程结构变更必须新写 MPSC

- 症状：直接把 `SceneOp` 塞进 `state.commands`（`PmrRecyclingSPSCQueue`）→ 多生产者静默损坏队列（`concurrency.hpp:37` 已警告）。
- 根因：现有队列只服务"窗口线程→渲染线程"这一对生产者/消费者。
- 备选：无锁 MPSC（原子栈 + 批量反转，节点池）；或 `std::mutex + std::deque` 短临界区；按 benchmark 选。
- 没把握：无锁 MPSC 的 ABA/回收与 `std::shared_ptr<WidgetCore>` 的分配成本；如果每帧 `Add` 很多，MPSC 节点池要预热。

### R5 "最后一次写入胜出"与无事务的语义可能不够用

- 症状：用户同时改 `checked` 和 `text`，期望"要么都新要么都旧"；跨控件更不可能。
- 根因：每个属性是独立原子槽，只保证**单属性**的原子性；跨属性、跨控件没有全局提交隔离。
- 备选：v1 明确"单属性原子、跨属性/跨控件不保证"；提供 `ui::Batch` 只合并脏位；真正事务留 v2（全局 epoch + 两阶段发布）。
- 没把握：如果用户把 `Batch` 误解为事务，会在 UI 上看到中间态；文档必须写粗体警告。

### R6 `Add` 异步/Pending 语义

- 症状：`Add` 后立刻 `Bounds()` 得到 0；或 `Add` 的控件立刻 `Focus()` 还没创建。
- 根因：结构变更必须到场景提交点才建 `UIComponent`。
- 备选：`Pending` 状态公开；`Bounds()` 对 Pending 返回空；`Focus()` 可以排队到 Live 后执行（在 core 里存焦点意图）。
- 没把握：`Add` 后立刻 `Add` 子控件（如果未来有嵌套容器）时，父容器也 Pending，子控件的次序/父指针要在 core/inbox 里先建逻辑树；这会把结构提交复杂化。

### R7 <3ms 的并发写与结构提交

- 症状：多线程 60Hz 写属性 + 大量 `Add` 时，场景线程每帧 drain + 布局超预算。
- 根因：属性写很便宜，但"结构提交 + 布局 + 首次录制"不便宜；`Add` 一棵深子树无法中断。
- 备选：结构预算 64 ops/0.25ms；新控件懒创建/预热；画廊切页继续用显隐（`SetOwnerHidden`）而不是 Add/Remove。
- 没把握：`SceneInbox` 的 drain + layout 单次超过 3ms 时，预算只能顺延；用户会看到"控件晚一帧出现"，需要接受这个语义。

### R8 回调线程不同（`Click` 场景 vs `TextChanged` TSF）

- 症状：用户默认以为所有回调在同一线程，写了非线程安全的共享状态。
- 根因：事件来源天然不同：输入在场景，文档在 TSF。
- 备选：`On` 默认"触发线程"（本文，与 `THREADING.md` §5 一致）；文档/IDE 提示明确写"TextChanged 在 TSF 绑定后默认 TSF 线程"；要统一线程用 `DeliverTo`（订阅方）或 `Post<E>`（生产者）。
- 没把握：这会不会让"默认"太容易踩坑？备选默认改成"回调在订阅线程"，但需要框架为每个订阅线程建 executor；对后台线程不现实。我倾向保留"触发线程"默认 + 强制文档。

### R9 现有 TSF 裸指针与 `callMutex_` 的交互

- 症状：`SetText` 跨线程入队时，`SimpleTextStore::textInput_` 可能正被 `DetachInput` 置空；`RequestHostEditSession` 可能拿到过期窗口/回调。
- 根因：`textInput_` 是裸指针（`text_service.hpp:333`），靠 `callMutex_` 与 `DetachInput` 保护；`RequestHostEditSession` 只 post 消息。
- 备选：保持现有 `callMutex_` + `DetachInput` 机制；`SetText` 只在 `TextInput::textMutex_` 内入队，不直接碰 store；`DetachInput` 仍然先作废指针再析构控件（:682-695）。
- 没把握：如果 `SetText` 的调用线程在 `DetachInput` 之后到达，可能把编辑入队到已解绑控件；需要 `WidgetCore` 状态检查 + `TextInput::SetTsfTextStoreActive(false)` 的时序保证。这个要写进第 5 步验收。

### R10 线程诊断能力有限

- 症状：MSVC 没有 TSAN，数据竞争可能只在 Release 偶发；`aver` 只抓不变量，不抓所有 race。
- 根因：工具链限制。
- 备选：`FUSION_THREAD_DIAG=1` 的锁序/回调锁/状态机检查 + 并发压测 + 逻辑不变量；关键路径做 code review。
- 没把握：`documentLockDepth` 之类的 thread-local 检查会漏掉"通过其它锁间接持锁"的路径；锁序表必须人工维护。

### R11 `std::atomic<std::shared_ptr>` 与 16B 原子不保证在所有编译器上真正无锁

- 症状：`std::wstring` 属性用了 `std::atomic<std::shared_ptr<const T>>`，但某些 MSVC/STL 版本内部可能用轻量自旋锁实现；16B `std::atomic<D2D1_RECT_F>` 也依赖 `cmpxchg16b`/编译器支持。
- 根因：C++ 只要求 `atomic<shared_ptr>` 可用，不要求 `is_always_lock_free`；R27 的"无锁"目标需要实现层确认。
- 备选：优先验证 `is_lock_free()` 与反汇编；若不满足，用" hazard pointer + 原子指针"或"原子索引 + 双缓冲"实现无锁快照，而不是退回 mutex。
- 没把握：MSVC 上 `atomic<shared_ptr>` 的真实实现随 STL 版本变；需要在目标编译器上实测，不能只看标准。

### 我最不确定的两点

1. **原子槽方案 vs 24 个控件的现状**：`Property<T>` 的裸 `T value_` 换成三档原子槽（POD/16B/`atomic<shared_ptr>`）能保住"任意线程直接写"，但 16B 原子与 `atomic<shared_ptr>` 的真实无锁性/成本要按 R11 实测；全量改成无状态渲染器最干净，但工作量和 3ms 回归风险都大。这是"线程能力"与"渐进式"之间最大的缝。
2. **`TextChanged` 的锁外派发与 R23**：事件不带全文，用户要用 `WithText` 再看一次；这保证零拷贝，但把"读文本"变成第二次加锁。TSF 线程/场景线程的锁序、`SimpleTextStore::callMutex_` 与 `textMutex_` 的嵌套关系，我还没有在真实代码里跑过完整证明，只做了静态推演。

---

## 10. 请批判者重点回答的问题

1. 属性用三档原子槽（POD `atomic<T>` / 16B `atomic<T>` / 非平凡 `atomic<shared_ptr>`）是否足够？`atomic<shared_ptr>` 的分配/引用计数成本在 60Hz 高频写 `wstring` 时能否守住 3ms？
2. `Add/Remove` 异步 `Pending` 语义是否可接受？用户是否更想要一个 `Add` 重载，在场景空闲时**同步**返回（`AddSync`），哪怕会阻塞调用线程？
3. `TextChanged` 默认在 TSF 线程，是不是反直觉？是否应该默认 `DeliverTo(SceneExecutor)`（代价：多一次队列与一帧延迟），把"零延迟"留给显式 `On`？
4. 同一 `Connection` 现在**不保证串行**（多触发线程可并发）；要不要提供 `ui::Serialized` 包装，把某个连接的派发强制串行化，代价是多一个队列？
5. 每个属性独立原子槽，同一控件不同属性互不阻塞，但读者可能看到混合版本；要不要提供（可选的）整控件快照读 API 给需要一致性的场景？
6. 跨控件事务到底要不要 v1 就做？`ui::Batch` 只合并脏位，用户看到中间态时会不会认为是 bug？
7. 结构变更的 `SceneInbox` 用无锁 MPSC 还是 `mutex+deque`？前者回收复杂，后者在 8 线程高频 Add 下锁竞争多大？
8. 现有 `TextInput::NotifyChanged` 在锁内回调，是历史实现；如果改成锁外派发，`onChanged_` 的旧调用方（画廊 `Note`）语义会变（从"编辑时"变成"编辑后"），能接受吗？