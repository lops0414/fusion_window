# API 设计（终审版）

> 前提：AGENTS.md R27 / `docs/THREADING.md`。多线程跨线程操作 GUI 是基底；
> 属性路径无锁；**不用** `atomic<shared_ptr>`；同步原语按重量选。
> 本文件是 A 稿（`docs/api/A_draft.md`）与 B 稿批评（`docs/api/B_critique.md`）的合并裁定。

## 1. 用户看到的样子

```cpp
#include "ui/api/app.hpp"
#include "ui/api/widgets.hpp"

int main() {
    ui::App app({ .title = L"Hello", .size = { 520, 360 } });

    auto& form = app.Root(ui::Column{ .gap = 12, .padding = 20 });
    form.Add<ui::TextBlock>({ .text = L"请输入名字：", .fontSize = 14 });

    ui::TextInput& name = form.Add<ui::TextInput>({ .placeholder = L"名字…" });
    auto& ok = form.Add<ui::Button>({ .text = L"确定", .primary = true });

    // 属性即成员：读不用括号，写不用 Set*
    ok.OnClick([&] { app.title = std::format(L"你好，{}", name.text); });

    std::thread worker([&] {                 // 任意线程直接写属性，无需 Post
        for (int i = 0; i < 100; ++i) {
            name.text = std::format(L"名字 {}", i);
            std::this_thread::sleep_for(50ms);
        }
    });

    app.Run();                               // 返回即退出
    worker.join();
}
```

用户不需要知道：D2D/DComp、渲染线程、脏区、静态段缓存、布局 pass、TSF 绑定。

## 2. 类型

| 类型 | 职责 |
| --- | --- |
| `ui::App` | 唯一门面：建窗、跑消息循环、`Root()` 拿根容器、`SetTitle/Quit`，持有平台层与场景层 |
| `ui::Container`（`Column`/`Row`/`ScrollView`/`Spacer`） | 布局容器，`Add<T>` 返回控件句柄 |
| `ui::Button` 等 24 个控件 | 现有 `detail::Xxx` 的**包装**（组合，不改控件内部），暴露属性与事件 |
| `ui::WidgetHandle` | 轻量句柄（`shared_ptr<WidgetCore>` + 原子 state/generation），任意线程可拷/查 |
| `ui::Connection` | 订阅句柄，任意线程 `Disconnect()`；**析构不自动断开** |
| `ui::Post<E>` | 显式跨线程投递（默认投到帧线程），不逼用户 `PostMessage` |
| `ui::ScopedConnection` | 需要"作用域结束自动断开"时用它（`Connection` 的 RAII 版），两者可互相转换 |

### 布局容器（5c 落地：Column / Row / ScrollView / Overlay / Spacer）

嵌套容器归 facade 树，`App` 只把**根 Container** 交给宿主；host 不知道 Column/Row 的区别
（裁定见 `docs/ARCHITECTURE_V2.md` §13.1）。子容器用 `form.Add<ui::Row>({...})` 这类重载创建，
返回它自己的 `Container&`；控件仍然是 `Add<ui::TextBlock>(...)`。

```cpp
auto& root = app.Root(ui::Column{ .gap = 12, .padding = 16 });

auto& top = root.Add<ui::Row>({ .gap = 12 });   // 顶条
top.preferredHeight = 48.0f;
top.Add<ui::TextBlock>({ .text = L"标题" }).stretch = 1.0f;   // 吃掉剩余宽度
top.Add<ui::Button>({ .text = L"运行" }).preferredWidth = 96.0f;

auto& body = root.Add<ui::Row>({ .gap = 16 });
body.stretch = 1.0f;                          // 吃掉剩余高度
auto& list = body.Add<ui::ScrollView>({ .gap = 6 });
list.stretch = 1.0f;  list.minWidth = 200.0f; // 左列表：滚轮滚动、内容裁剪
auto& content = body.Add<ui::ScrollView>({ .gap = 10 });
content.stretch = 2.0f;                       // 右内容：权重 2

auto& overlay = root.Add<ui::Overlay>({});      // 层内绝对定位 + BringToFront
auto& toast = overlay.Add<ui::Button>({ .text = L"浮层" });
toast.bounds = D2D1::RectF(560, 440, 760, 486);
overlay.BringToFront(toast);                  // 移到子项末尾 = 最高 z
```

规则（R29：尺寸/权重也是属性，不是 `SetXxx`）：

- `preferredWidth` / `preferredHeight`：期望尺寸；`0` = 不指定。
- **SizeHint（v2 第 8 步）**：没有显式写 `preferredHeight` 时，高度由内容算：
  `TextBlock` 按排版行数（`DWRITE_TEXT_METRICS.height`，跟随 format 的 WRAP/NO_WRAP）、
  `TextInput` 多行按内容排版高度、`ImageFrame` 按 `contentWidth:contentHeight`（0 = 未指定，沿用默认高度）。
  `UIComponent::ContentSize(availableWidth)` / facade `ContentSize()` 返回**内容实际宽高**；
  `TextBlock/TextInput/Button/ImageFrame` 都有实现。
  显式 `preferredWidth/Height` 永远优先；`Column/Row/ScrollView` 调 `PreferredHeight(availableWidth)`
  时把可用宽度传下去，换行类内容按真实宽度排版；Row 在没有显式宽度且不 stretch 时用内容宽度落位。
  内容变化（含运行期改 `text`、TSF 编辑）只投递一次"请求重排"，在帧首合并。
  ScrollView 的 `MaxScrollY()` / `ContentHeight()` 跟随重排更新（长文本换行 → 内容高变高 → 滚动范围变大）。
- `stretch`：>0 参与父容器剩余空间按权重分配（Column 分高度、Row 分宽度）。
  ScrollView 建议配合 `stretch` 使用，否则它会按内容高度撑开。
- `minWidth` / `maxWidth` / `minHeight` / `maxHeight`：约束；`0` = 该方向不限制。
- `ScrollView.scrollOffset`：可读可写（写会被夹到 `[0, 内容高度 - 视口]`）；
  滚轮仍由内部 `ScrollArea` 的 `OnMouseWheel` 处理。
- `Spacer`：`form.Add<ui::Spacer>({ .height = 8, .width = 0, .grow = 0 })`，
  没有底层组件，只占布局空间。
- `Overlay`：子项写 `bounds` 绝对定位；不写则填满层。
  z 序 = 子项加入顺序（vector 末尾最高）；`BringToFront(child)` 挪到末尾、`SendToBack(child)`
  挪到开头、`HitTest(point)` 按**当前组件 z**（不是 vector 下标）从上到下命中，用 `VisualBounds()`
  与逆变换后的本地坐标（动画中的 translate/scale 与渲染同帧，R15）。
  写 `bounds` 会请求**重排**（不只是重绘），所以拖拽中逐帧改 `bounds` 能跟手。
  不做跨层搬家。z 变化会让 `hitIndex` 同帧失效并重建一次（探针断 `delta=1`）。
- **z 契约（层内）**：卡片表面 0 / 容器表面 1 / 普通控件 2 / Overlay 子项 3 起 /
  诊断浮层 1000 / Popup lane 2000（菜单弹层必须压过诊断）。宿主按 `zIndex` 从上到下派发
  命中，第一个消费即止；跨层再由 Layer 的 `z` 决定合成顺序（见 `docs/LAYERS.md`）。
  Overlay 的 `BringToFront/SendToBack` 只在层内改序，`popupLane=true` 的子项恒为 2000，
  因此不会被压到弹层下面。

### 窗口边框与系统外观是 `App` 的职责，不是各 app 的

`DwmExtendFrameIntoClientArea` / 深色模式 / 标题栏与边框颜色，全部由 `ui::App` 统一处理，
对外同样是**属性**（R29），不是 `SetFrame()` 之类的方法：

```cpp
ui::App app({ .title = L"Hello", .size = { 520, 360 } });

// 默认：有边框窗口。标题栏与三键由 DWM 画，我们只管调色，绝不自绘。
app.frame = ui::FrameStyle{
    .window               = ui::WindowFrame::System,
    .darkMode             = true,                   // DWMWA_USE_IMMERSIVE_DARK_MODE
    .captionColor         = ui::rgb(0x202020),      // DWMWA_CAPTION_COLOR
    .borderColor          = ui::rgb(0x2A2A2A),      // DWMWA_BORDER_COLOR
};

// 无边框窗口（例如启动器/播放器/自绘标题栏的专用程序）才自绘三键：
app.frame = ui::FrameStyle{
    .window               = ui::WindowFrame::Frameless,
    .extendIntoClientArea = true,   // DWM 边框扩进客户区（自绘标题栏的前提）
    .customCaption        = true,   // 由 ui::TitleBar 提供标题栏与三键
    .darkMode             = true,
};
```

**铁律**：`WindowFrame::System` 下**绝不自绘**最小化/最大化/关闭三键，也不画假标题栏；
`WM_NCHITTEST` 原样交回 `DefWindowProc`，尊重 DWM 的绘制与命中。只有在
`WindowFrame::Frameless` 下才允许 `ui::TitleBar` 与内建三键（`TitleBar` 构造时断言）。

规则：

- **唯一入口**：所有 DWM 调用收在 `platform/dwm.hpp`，只有 `App` 调它；
  `demo.cpp` / `gallery.cpp` 里**不许**再出现 `DwmExtendFrameIntoClientArea` /
  `DwmSetWindowAttribute`。
- **可不可以**把控件放到非客户区是另一件事（见 `customCaption` 的扩展点）；
  **想不想**用它由用户通过 `app.frame` 决定，默认关（系统标题栏 + 系统三键）。
- 运行期改 `app.frame` 也要生效：DWM 调用在窗口线程执行（帧边界提交，R27），
  属性写本身仍是原子/无锁。
- 命中测试（`HTCLOSE`/`HTMAXBUTTON`/`HTLEFT`…）由 `platform` 层根据
  `app.frame.customCaption` 统一返回，不许每个 app 各写一份 `WM_NCHITTEST`。
- `demo` 是 `customCaption = true` 的第一个使用方；`gallery` 用默认（系统边框）。
  两者都必须经 `ui::App` 建窗，这是 v2 第 3 步的验收项。

### 属性 vs 方法（硬边界）

- **状态 = 属性成员**：`widget.text`、`widget.accentColor`、`app.title`。
  写 `w.text = L"x"`、读 `std::wstring s = w.text`、比 `w.text == L"x"`、
  格式化 `std::format(L"{}", w.text)`（`Property<std::wstring>` 提供 `std::formatter` 特化）。
- **动作 = 方法**：`Add<T>(...)`、`Run()`、`Quit()`、`Post<E>(...)`、`Disconnect()`。
- 判断标准一句话：只读写一个值的 → 属性；触发行为的 → 方法。
- 禁止：`SetText()`/`Text()`/`SetTitle()`/`SetColor()` 这类存取器出现在公开 API 里。

**`Connection` 析构为什么不断开**（与 Qt 一致的取舍）：`ok.OnClick([]{...})` 这种
"订阅完就走"的写法最顺手，返回的临时对象在语句结束就析构；若析构即断开，
这类调用等于白订阅。所以规则写死：

- `Connection`：**句柄语义**，析构不断开，需要时显式 `Disconnect()`；
- `ScopedConnection`：**RAII 语义**，析构自动断开（成员/局部作用域用）；
- 控件销毁时，所有指向它的 `Connection` 自动变为失效（`Connected()==false`），
  再次 `Disconnect()` 是无害的 no-op。

`host.hpp` / `ui_window.hpp` / `gallery_scene.hpp` 全部缩进 `detail::`；`demo`/`gallery` 改为
**使用方**（第一个客户端 + 17 页回归集）。

## 3. 线程模型（终审：两层，不是"属性整体 seqlock 化"）

B 稿指出的硬伤：`Property<T>::Get()` 返回 `const T&`、`ValueRef()` 返回 `T&`，
全仓 150+ 处绑引用，直接把它 seqlock 化**改不动**。因此采用两层：

```
任意线程                     场景线程（帧首）                  渲染线程（帧内）
w.text = L"x"  ──►  WidgetCell<T>  ──commit──►  Property<T>  ──►  读引用（零原子）
(无锁，seqlock/atomic）          (每帧一次，O(脏数))            (与今天完全一样)
```

- **`WidgetCell<T>`（跨线程 inbox，无锁）**
  - ≤8 字节 POD：`std::atomic<T>`。
  - >8 字节或非平凡：seqlock 双槽（预分配），写 `seq` 奇数→写槽→偶数；读 `s1`→槽→`s2`。
  - **多写者**：写前用 `seq` 的 CAS 竞争"写者令牌"（`compare_exchange` 从偶数 id 到奇数 id），
    抢不到就重试；**禁止**两个写者同时进奇数区（B 稿指出的混合值 + `s1==s2` 假通过）。
  - **读者有界重试**：最多 3 次；仍失败则返回**上一次成功快照**（绝不无界自旋 —— 写者被抢占时
    自旋会计入 R15 帧预算，这是 B 稿点出的顶穿点）。
  - 写后 `dirty.store(true, release)`，并 `RequestRedraw()`。
- **帧首 commit**：场景线程每帧把脏 cell 写入现有 `Property<T>`（一次赋值），
  然后清脏。渲染线程读的还是普通引用 —— **每帧零原子读**，3ms 不受影响。
- **可见性语义**：写后**下一帧**生效；同线程连续写最后一次生效；两线程竞争写 =
  最后完成发布的生效。文档写死。
- 文本 `TextInput::text_` 仍走 `textMutex_`（R23 单副本，渲染线程等待 ≤ 一次读写替换量级）。

同步原语顺序：`std::atomic` → seqlock/双缓冲 → `binary/counting_semaphore`（必须真挂起时才用）
→ `mutex/shared_mutex/condvar`（仅 `textMutex_` 与 TSF `callMutex_`，注释必须写理由）。

## 4. 结构变更

- `SceneInbox` 用 **MPSC**（现有 `concurrency.hpp` 的 SPSC 不能复用），`Add` 返回 `Pending` 句柄。
- 帧首 drain：Live 帧最多 64 op（预算 0.25ms），**warmup 帧必须 drain-all 且不被截断**
  （B 稿核实：17 页在首帧前的 warmup 里全量构建）。
- `Push` 必须 `RequestRedraw()`，否则自检首帧少控件。
- 切页的滚动归零必须**同步可见**（B 稿指出唯一会红的是 `gallery.cpp:1010-1016` 的
  `scroll-not-reset`，允许只改这一处）。
- **删除** A 稿里的 `FlushSceneForTest` / Pending-aware 自检：窗口线程等场景线程，违反 R27。

## 5. 事件

- 默认在**触发线程**执行回调（`Click` 在输入线程、`TextChanged` 在 TSF 线程）；不持任何锁。
- 订阅表无锁（原子链表 + 世代号，`Connection` 原子取消、节点延迟回收）。
- 跨线程派发显式：`ui::Post<E>(handle, args...)`，默认投帧线程，和用户手动 `PostMessage` 说再见。
- `TextInput::NotifyChanged` 必须改成**锁外派发**（R27 点名）。

## 6. 迁移 6 步（每步独立编译 + 自检）

1. 影子层：`ui/api/app.hpp`、`theme.hpp`、`widgets.hpp`、`events.hpp` + `src/hello_app.cpp`（target `ui_hello`），
   复用 `RunUiWindow`，最小 `SceneHost`；
2. 抽 `gallery:catalog`（17 页数据 + 控件工厂），gallery 行为不变；
3. 接 `App`：gallery 与 demo 各改一处入口，全部 17 页 + demo 自检绿；
4. `WidgetCell` 落地 + 帧首 commit（先只覆盖 `text` / `accentColor` 两个属性）；
5. 全量 24 控件的属性/事件 facade；
6. 删旧入口（`GalleryHost`/`UiWindowHooks` 收进 `detail`），文档收尾。

每步验收：`cmake --build` 绿；`FUSION_GALLERY_SELFTEST=1` → `pages=17 failures=0`、
`peakMs` Release ≤1.93 / Debug ≤2.58、`over=0`；demo `verify.ps1 -Mode Native` 绿。

### 6.1 「hello 那种写法」必须真的出现在 demo 与 gallery 里（可见验收）

用户明确要求：**最终必须看到** demo 与 gallery 的页面代码就是
`app.Root().Add<...>` 这种形式，而不是"入口换成 App、页面还是老写法"。
所以本项拆成两个可验收的里程碑，写死在计划里：

**M1（第 5 步结束时）—— demo 全量重写**
- `src/demo.cpp` 里**所有**控件创建都改成 `App` + facade：
  `auto& form = app.Root(ui::Column{...}); auto& btn = form.Add<ui::Button>({...});`
- `demo.cpp` 里**不许**再出现 `std::make_unique<ui_detail::Xxx>` / `detail::Xxx` 直接构造
  （TSF 绑定、标题栏、调试面板内部实现除外，且必须限定在 platform/detail 层）。
- 验收：`Select-String -Path src\demo.cpp -Pattern 'ui_detail::|detail::[A-Z]\w+>'` 为空
  （允许 `platform::detail`、`gallery::detail` 这类非控件构造）；
  截图 demo 主界面，行为与迁移前一致（控件数量/文案/交互）。

**M1b（与 M1 同一步交付）—— 自绘标题栏 + 菜单栏必须换成库控件**

> **审查要点（用户点名，复核重点）**：**demo 是有边框窗口**
> （`platform` 用 `WS_OVERLAPPEDWINDOW` / `WS_POPUP|WS_CAPTION|WS_THICKFRAME|WS_MINIMIZEBOX|...` 建窗，
> 见 `include/platform/ui_window.hpp`）。所以：
> - demo 必须走 `WindowFrame::System`，**标题栏与三键归 DWM**；
> - demo **不许**用 `ui::TitleBar`（那是 `Frameless` 专用，构造即断言失败）；
> - demo 现在那套 `IsPointInCaptionButtons` / `compute_sector_of_window`（返回 `HTCAPTION`）
>   属于"自己实现非客户区命中"，必须整体收进 `platform/dwm.hpp`，demo 里不许再出现；
> - demo 真正要换成库控件的是**菜单栏**（`g_MenuItems`/`g_MenuStartX` 手绘那套）→ `ui::MenuBar`，
>   位置在客户区顶部（DWM 标题栏之下），背景/分隔线走 `SurfaceStyle`；
> - `Frameless + ui::TitleBar` 的组合由一个**单独的示例**演示（例如 `ui_hello` 的 frameless 变体），
>   不要拿 demo 去证明它。



demo 现在的标题栏（`g_CaptionHeight`、`GetCaptionButtonBounds`、`HTCLOSE/HTMAXBUTTON` 判定）
和菜单（`g_MenuItems`/`g_MenuStartX` 手绘 + 手算命中）全部是**自己画的**。
迁移后必须由库控件承担，且**功能完全一致**：

| 现在的行为 | 迁移后由谁提供 |
| --- | --- |
| 标题栏高度/DPI/深色 | `ui::TitleBar`（属性：`title`/`height`/`darkMode`，内部读 `platform::CaptionButtonBounds`） |
| 最小化/最大化/关闭三键 + 悬停/按下态 | **仅 `WindowFrame::Frameless`**：`ui::TitleBar` 内建三个 `ImageButton`（`OnMinimize/OnMaximize/OnClose`）；`WindowFrame::System` 下**不出现**这三个键（DWM 画） |
| 拖拽移动、双击最大化、边缘 resize、系统菜单(Alt+Space) | `TitleBar` 通过 `platform/dwm.hpp` 的命中契约（`app.frame.customCaption`）统一返回，不在 demo 里写 `WM_NCHITTEST` |
| 菜单栏（文件/编辑/视图/帮助） | `ui::MenuBar` + `ui::Menu`（数据驱动：`MenuBar::items = { {L"文件(F)", {...}}, ... }`） |
| 菜单展开/收起、悬停切换、键盘导航、加速键 | `MenuBar` 负责（事件：`OnMenuOpened/Closed/Triggered`），demo 只处理 `OnTriggered` 的业务 |
| 标题栏与菜单栏二合一（共处一行） | **仅 `Frameless`**：`ui::TitleBar` 允许内嵌 `MenuBar`（`titlebar.Add<ui::MenuBar>(...)`）；`System` 模式用 `ui::MenuBar` 单独一条（系统标题栏下面） |

验收：
1. `src/demo.cpp` 里不再出现 `g_MenuItems`/`g_MenuStartX`/`GetCaptionButtonBounds`/
   `HTCLOSE`/`HTMAXBUTTON`/`WM_NCHITTEST`（全部收进 `platform/dwm.hpp` 与 `ui/api/title_bar.hpp`）；
2. 功能逐条对拍：拖拽、双击最大化、三键、边缘 resize、四个菜单、加速键、Alt+Space、
   深色/DPI 缩放；每一项都要有截图或消息探针取证（例如发 `WM_NCHITTEST` 断言命中 `HTCLOSE`）；
3. `TitleBar`/`MenuBar` 只能用公开 API 组合现有控件（`ImageButton`/`TextBlock`/`Popup`），
   不许在控件内部再写一套 D2D 手绘；标题栏背景/分隔线走 `SurfaceStyle`（已有）。
4. **有边框窗口不许出现自绘三键**：`demo` 用 `Frameless` 才允许 `TitleBar`；
   另外造一个 `System` 模式的示例（gallery 或 hello_app）验证"系统标题栏 + DWM 三键"路径，
   并断言在 `System` 下创建 `TitleBar` 会失败（`aver::verify`）；`WM_NCHITTEST` 在 `System`
   下必须返回 `DefWindowProc` 的结果（探针验证）。

**M2（第 6 步结束时）—— gallery 页面走 catalog + facade**
- `catalog.hpp` 的 `make` 里不再直接 `std::make_unique<ui_detail::...>`，
  改成 `RowSpec` 描述 + `App` 侧工厂：`rows = { { ui::Button{}, {.text=L"…"} }, … }`，
  由 `App` 按 `RowSpec` 创建（facade 的 `Add` 复用同一套构造路径，不出现两套）。
- `gallery.catalog` 保留为"页面数据"，`gallery_scene` 只做 `App` 的装配消费。
- 验收：`src/gallery.cpp` 与 `include/gallery/gallery_scene.hpp` 里不出现控件构造；
  17 页自检 `pages=17 failures=0 over=0` 且 pixel-diff 与 v1 对齐（除有意变更）；
  截图 page 0 / page 13 证明外观一致。

**共同验收（M1/M2 都要）**：
- `grep -rn "RunUiWindow\|UiWindowHooks\|GalleryHost" src/ include/gallery/`
  只允许命中 `detail::` 内部（`ui/api/app.hpp`、`platform/ui_window.hpp`）；
- `hello_app.cpp` 与新 demo 的写法同构（同一套 `App`/`Add`/属性/事件），
  不允许 demo 有"只有它自己能用的后门 API"。

**顺序**：第 3 步只做"入口统一"（现在这一步）；**M1 在第 5 步**做；**M2 在第 6 步**做。
第 3 步交付时我会明确说明"M1/M2 尚未完成"，不会拿入口统一冒充页面迁移。

### 6.2 两个终极验收（都必须用公开 API 拼）

1. **Markdown 渲染编辑器** —— `docs/MARKDOWN_ACCEPTANCE.md`；
2. **空当接龙 (FreeCell)** —— `docs/FREECELL_ACCEPTANCE.md`。

两者都是"库能力不够就改库"的判定项，都要求 `grep detail::` 为空。
FreeCell 额外要求补 **拖拽事件（pointer capture + OnDragStart/OnDrag/OnDragEnd）**
与 **自由布局/Overlay + z-order**（见 `EVENTS.md` §2.5、`FREECELL_ACCEPTANCE.md` §2）。

## 7. 终审判定（决定性结论）

- **A 稿：不过。** ① 仍用 `atomic<shared_ptr>`（MSVC 为锁）且把 16B `D2D1_COLOR_F` 归到 ≤8B 档；
  ② seqlock 无多写者串行化、`wstring` 槽在 `s2` 校验前可 UAF；③ 缺 8 项测量；④ 写者被抢占时读者自旋计入帧预算。
- **改法即本文件 §3**（两层 + 写者令牌 + 读者有界重试 + 帧首 commit），A 稿其余骨架保留。
- **B 稿：通过，带三条框架义务**：`Push` 必须唤醒重绘；warmup 必须 drain-all 且布局在 `DrawLayer` 前；
  切页滚动归零同步可见。做到这三条，**不动自检，17 页全绿**（B 已按真实代码核实 200ms/拍 > 一帧）。
- **必须实测（进实现后第一件事）**：
  1. `WidgetCell` 写 p50/p99（单线程 / 4 线程争抢同一属性）；
  2. 帧首 commit 每帧耗时（脏数 1/10/100）与 `peakMs` 涨幅（判据 ≤0.15ms）；
  3. seqlock 读者重试 p50/p99/max（判据 p99 ≤4，超了分批/降频）；
  4. 静态段重录码分布（`ids` 里不许出现成片 `#3`/`#4`）；
  5. 多线程压测：8 worker 60Hz 写属性 + 结构变更 + TSF 输入，`aver::verify` 不触发、`over=0`。

### 7.1 第 4 步 WidgetCell 实测（`ui_cellbench`，真实机器，Release / Debug）

| 测量项 | Release | Debug | 判据 |
| --- | --- | --- | --- |
| `WidgetCell<wstring>` 写，单线程 p50 / p99 | 74.5 / 99.8 ns | 556.0 / 1409.5 ns | 记录，无硬上限 |
| `WidgetCell<wstring>` 写，4 线程争抢 p50 / p99 | 547.9 / 1762.5 ns | 6597.8 / 9188.8 ns | 第 5 步铺开后 p99 >5µs 要做合并写 |
| `WidgetCell<uint32>`（atomic 路径）写，单线程 p50 / p99 | 5.5 / 7.7 ns | 11.6 / 56.1 ns | 记录 |
| `WidgetCell<uint32>` 写，4 线程争抢 p50 / p99 | 53.3 / 136.0 ns | 160.9 / 256.9 ns | 记录 |
| 帧首 commit（100 cell）脏 1 / 10 / 100，p50 | 0.10 / 0.30 / 2.9 µs | 2.4 / 11.4 / 86.3 µs | 真实页面典型脏数 1~10：Release ≤20µs、Debug ≤50µs |
| 帧首 commit（100 cell）脏 1 / 10 / 100，p99 | 0.20 / 0.60 / 3.6 µs | 2.8 / 16.9 / 226.5 µs | 同上；超了先做"按控件合并 + 单帧上限" |
| seqlock 读者重试 p50 / p99 / max | 0 / 3 / 3 | 0 / 3 / 3 | p99 ≤4；有界 3 次回落，读失败不推进版本（不丢更新） |

> 同一次提交（`v2(4/6)`）的真实窗口自检：Release `peakMs=1.52 / wallPeakMs=1.55 / over=0`，
> Debug `peakMs=1.87 / over=0`；对照第 3b 步的 1.38 / 2.43，未发生退化。
> 测量方法：`src/widget_cell_bench.cpp`（控制台 target `ui_cellbench`），批量计时，
> 单线程 200×1000 次、4 线程各 50×1000 次；commit 2000 帧 × 100 cell。

## 9. 库能力补齐清单（5f-2d）

R35 要求 `WindowFrame::System` 的 caption 带里用 `TextBlock` 画标题；补齐三项能力后才做到 band 与 v1 逐像素 0：

1. **`TextBlock::Options.fontFamily` / `italic`**：`CreateWidgetTextFormat` 不再硬编码
   `Segoe UI`。为什么需要：v1 标题用 `NONCLIENTMETRICS` 的 caption face；硬编码时
   整段字形不一致（实测 band diff 4246px，非平移）。验收：band 与 v1 逐像素 0
   （仅 y=0..1 顶边 AA，归 R33 附则二外壳环）。
2. **`TextBlock::Options.verticalAlign` / `lineSpacing`**：format 的 paragraph 对齐会被
   布局重建的 `TextStyle.verticalAlign` 覆盖，必须同步进 TextStyle；否则 CENTER 不生效
   （实测文字整体高 13 物理像素）。验收：标题文字 bbox `(479,17)-(862,39)` 与 v1
   完全相同（n=1905）。
3. **`platform::dwm::CaptionFontMetrics` + `QueryCaptionFontMetrics(hwnd)`**：
   `NONCLIENTMETRICS` + `SystemParametersInfoForDpi`。caption 字体随 DPI/系统主题变化，
   必须在窗口创建与 `WM_DPICHANGED` 时重新取，不许缓存成常量。验收：band diff 0，
   后续 Markdown 编辑器的富文本也复用 `fontFamily`/行距。

4. **`Theme.fontFamily`（6a'-0a，M2 前置）**：`Theme` 增加 `fontFamily`（默认
   `Segoe UI`），所有 facade 的文本格式统一走
   `detail::CreateWidgetTextFormat(const WidgetContext&, ...)`，字体族取
   `Theme.fontFamily`（空串回退 `Segoe UI`）。`ui/api/widgets.hpp`、`ui/api/facades.hpp`、
   `ui/api/menu_bar.hpp` 里不再有 `L"Segoe UI"` 的控件级字面量；
   `TextBlock::Options.fontFamily` 只作为显式覆盖（空 = 跟随主题）。
   为什么先做：gallery 第 0 页用 `Microsoft YaHei UI`，facade 硬编码 `Segoe UI`
   会让字宽/行高整体不同，R33 的像素 diff 永远清不到 0；先把字体来源对齐，
   6a'-1 的逐页迁移才有可比基线。验收：`ui_hello`/`ui_menu_test`/`ui_frameless`
   双配置构建与截图不回归；同一份 `ui_hello` 在主题换成 `Microsoft YaHei UI`
   后字形/字宽改变（截图 diff 非 0），默认主题仍是 `Segoe UI`。
   证据：`artifacts/m1_visual/6a0/`（`hello_sego.png` / `hello_yahei.png` / `hello_simsun.png`、
   `font_diff_yahei.png` / `font_diff_simsun.png`；实测 diff 26731 / 55476 像素）。

**控件命中语义（通用规则）**：只读文本（`TextBlock`）默认应在命中链里让位给下层的
交互控件——把 `TextBlock` 的 `enabled` 置 false（只显示、不参与命中）是正当用法，
不是绕 bug；命中顺序为 交互控件 > 只读文本。

证据：`artifacts/m1_visual/5f2/REPORT.md`（5f-2d）、`band_v1.png`/`band_default.png`、
`hittest_band.txt`。
