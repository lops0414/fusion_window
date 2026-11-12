# Fusion UI 库移植指南

这个目录（`ui/`）是一套自绘 UI 库：Direct2D 1.1 + DirectWrite 渲染，Win32 窗口承载，
控件全部自绘、自带焦点/动画/裁剪/命中索引。目标是当作其他项目的界面基底使用。

移植时唯一需要你写的是**宿主（host）与窗口层**；控件、布局、场景图、命中索引、动画系统都已在库内。

---

## 1. 依赖

| 类别 | 要求 |
|---|---|
| 语言 | C++20，MSVC（`/utf-8`，源码 UTF-8 无 BOM） |
| 图形 | Direct2D 1.1、DirectWrite、DirectComposition、D3D11（`d2d1.lib dwrite.lib dcomp.lib d3d11.lib dxgi.lib`） |
| 动画 | UIAnimation（`uianimation.lib`） |
| 输入 | IMM32（`imm32.lib`）、TSF（`ITextStoreACP`，仅多行/单行输入需要） |
| 平台 | `platform/ui_window.hpp` 是可选的一层现成窗口封装；不用它也可以，只要满足第 3 节 |

## 2. 文件结构

```
ui/api/native_ui.hpp          聚合头（一行一个 include，按依赖排序）
ui/core/                  ui_component.hpp  组件基类 / Property / 动画槽 / 虚接口
                          layout.hpp        垂直/水平/对齐布局
                          scene_graph.hpp   场景图（lane）+ 四叉树命中索引
                          host.hpp          UiHost（场景装配/布局/事件/渲染循环）
                          default_host.hpp  DefaultUiHost（演示场景，**不在聚合头里**）
ui/components/            common.hpp + 一个控件一个文件
```

`ui/api/native_ui.hpp` 只聚合同库本体（组件 + 宿主），**不包含
`default_host.hpp`**。那约 300 行是 demo 的具体控件组合，放进聚合头会让每个
消费者都被迫编译它（`ui_gallery` 一度就是这样）。想去掉自己的场景、只留空壳时
不必删代码，只要不 include 它。

需要那套演示场景就显式 `#include "ui/core/default_host.hpp"`（`src/demo.cpp` 就是这么做的）。

新控件放 `ui/components/`，然后在 `ui/api/native_ui.hpp` 按依赖顺序追加一行。

## 3. 最小集成（照着做就能跑起来）

```cpp
#include "ui/api/native_ui.hpp"

// 1) 自己派生一个宿主；构造里必须 InitializeScene() 之后再搭场景。
class MyHost final : public fusion::ui::UiHost {
public:
    MyHost(fusion::ui::GraphicsContext g, fusion::ui::HostCallbacks cb)
        : UiHost(g, std::move(cb)) {
        InitializeScene();   // = BuildScene() + RebuildSceneGraph()
        BuildGallery();      // 之后才能 AddSceneComponent
    }
protected:
    void BuildScene() override {}   // 场景在这之后手工搭
};

// 2) 每帧：SetTarget → Clear → UpdateViewport → Render
host->UpdateViewport(D2D1::RectF(0, 0, logicalW, logicalH), dpiScale);
host->Render(d2dContext);
```

要点：

- `AddSceneComponent(id, component, lane, focusable)` 里的 **lane 决定它进哪张卡片的布局**
  （`LeftCard` / `RightCard` / `Floating`）。卡片本身必须是 `Floating`，否则布局会把它自己排进去。
- 初始可见、之后要隐藏的占位组件，创建时就设 `visible = false`，否则会留下悬垂的裁剪归属（崩 0xC0000005）。
- 组件增删会置"结构脏"，会让 `TryApplyFastSizeLayout` 退回完整重排；**不要**在结构变化后走快路径。
- 窗口尺寸变化后必须重新 `UpdateViewport` 并立即渲染一次，否则画面会停在旧尺寸的布局上。

## 4. 必须转发的消息

把窗口消息原样转给宿主：`host->HandleWin32Message(hwnd, msg, wParam, lParam)`。其中：

| 消息 | 用途 |
|---|---|
| `WM_SIZE` / `WM_DPICHANGED` | 重建后备缓冲 + 更新视口 |
| `WM_PAINT` / `WM_TIMER` | 转给宿主后由渲染线程决定画不画：`NeedsContinuousRedraw()` 为真按 16ms 一帧，否则睡到 `NextScheduledFrame()`（caret 翻转就靠它）；**没有渲染定时器** |
| `WM_CHAR` / `WM_KEYDOWN` / `WM_IME_*` | 文本输入、TSF 组合串 |
| `fusion::ui::kWmAppSyncTextStoreState`（= `WM_APP + 0x4C`） | 让当前 TextInput 同步 TextStore 状态 |

`GetActiveWindow()` 之类全局兜底**不在库内使用**：IME 绑定必须来自宿主注入的回调或显式绑定。

自绘窗口里让中文输入法的候选框正常工作，需要一整套条件同时成立（IMM32 上下文、
TSF 文档焦点、`GetTextExt` 光标坐标、消息转发、系统插入符、候选窗定位时机），
缺任何一条的症状都是"能打字但没候选框"且不报错。完整清单与排查手册见
[`TSF_IME.md`](TSF_IME.md)。

`TextInput` 的格式契约（caret / 选区 / placeholder / 正文必须落在同一行框）
见 [`TEXT_INPUT.md`](TEXT_INPUT.md)：调用者传任何 `IDWriteTextFormat` 都可以，
控件内部所有绘字都走 layout 并统一成段落顶部对齐，不需要为输入框专门准备格式。

Debug 构建右上角那行 `Dirty redraws N / M` 的来历、`IsDynamic()` /
`SupportsCachedRendering()` 的正确写法、以及怎么用 `FUSION_DIRTY_TRACE`
定位"到底是谁在每帧重绘"，见 [`RENDER_CACHE.md`](RENDER_CACHE.md)。

## 5. 控件清单

TextBlock、ExpandableNote、ScrollArea/ScrollBar、Button、ImageButton、ImageFrame、Checkbox、
RadioButton、Slider、ProgressBar、TextInput（单行/多行）、ListBox、ChipStrip、ComboBox、
Knob、Switch、Badge、Separator、Tabs、Spinner、Avatar、ToggleButton、Table。

约定（新控件照抄即可）：

```cpp
ColorProperty color_ = MakeColorProperty(color, [this] { MarkContentChanged(); });
TextStyleProperty textStyle_ = MakeTextStyleProperty(CaptureTextStyle(format, color), [this] { MarkContentChanged(); });
auto* brush = PrepareSharedBrush(ctx, SharedBrushSlot::Primary, color_);
Animate(anim, target, 0.12f);          // UIAnimation 槽
bool IsAnimating() const override { return anim.IsAnimating(); }
```

## 6. 契约自检（迁移后先跑这个）

宿主里已经带了只读的控件契约检查，用来抓"控件画出来了但点不到"这类集成缺陷：

```cpp
for (const auto& check : host->RunFocusContractCheck()) {
    // check.hit      : 点该组件 bounds 中心能否命中它
    // check.focused  : 它是否声明可聚焦
    // 两者都为 false 的项就是迁移后坏掉的控件
}
```

`artifacts/selftest/tests/NativeUi.Tests.ps1`（入口 `artifacts/selftest/entrypoint/verify.ps1`）与 `ui_gallery` 的自检（`FUSION_GALLERY_SELFTEST=1`）都在用这套断言。

## 7. 已知限制

- `ui/core/default_host.hpp` 里的 `DefaultUiHost` 是**演示场景**，正式项目不要继承它，继承 `UiHost` 即可。它不在 `ui/api/native_ui.hpp` 里，不 include 就不会被编译。
- `UiHost` 本身是**通用宿主**（名字里没有 Demo；带 Demo 的是 `DefaultUiHost`）（场景装配 + 布局 + 事件 + 渲染循环）；场景内容靠重写 `BuildScene()` 提供，库里不含任何默认场景。
- 静态渲染缓存按组件粒度；`SupportsCachedRendering()` 返回 `true` 的控件在内容变化时必须 `MarkCacheDirty()`。
- 弹层（ComboBox 下拉）靠 `HasOpenPopup()` 浮到最上层，自定义弹层控件必须重写它并正确实现 `PopupHitTest`。

## 窗口层迁移的三条硬伤（P1 实测，2026-11）

按基线 `4e2f3b8:main.cpp` 的语义对齐移植版时，这三处一定会踩，且症状互不相同：

### 1. 窗口默认跑到左上角
`CreateWindowEx` 用了 `CW_USEDEFAULT` 也会跑偏——真正的元凶是创建后
`onCreated` 里的 `SetWindowPos(hwnd, NULL, 0, 0, w, h, SWP_NOZORDER | SWP_NOACTIVATE)`
**没有 `SWP_NOMOVE`**，把窗口硬移到 `(0,0)`。
改法：补 `SWP_NOMOVE`，位置完全交给 `CW_USEDEFAULT`。
验收：连续启动 3 次 `GetWindowRect` 的 `(left,top)` 两两不同且非 `(0,0)`。

### 2. 缩放光标消失（可缩放但光标是箭头）
不是 `WM_NCHITTEST` 的错——拖拽真能放大说明 HT 码是对的。
真因在 `WM_SETCURSOR`：平台层把非 `HTCLIENT` 的 `WM_SETCURSOR` 当普通消息
转发给宿主后 `return 0`，`DefWindowProcW` 从未收到，系统便没机会按
`HTLEFT/HTTOP/...` 设置 `IDC_SIZEWE/IDC_SIZENS`。
改法：非 `HTCLIENT` 显式 `return DefWindowProcW(...)`。
验收（R19：**非客户区必须用窗口相对坐标**，客户区坐标指不到边框）：
外框相对 8 个点各取 `GetCursorInfo().hCursor`，与
`LoadCursorW(NULL, IDC_SIZEWE...)` 的**句柄**比较（不是资源 ID！）。

### 3. 点关闭后窗口没了但进程不退
`WM_DESTROY` 里先 `renderThread.join()` 再 `PostQuitMessage(0)`：一旦渲染线程
没退干净，消息线程永远停在 join 上，`WM_QUIT` 投不出去，进程和调试控制台窗口
一起挂着。
改法：`PostQuitMessage(0)` 放在 `Quit()`/`Notify()` 之后、`join()` 之前；
同时补"捕获后再查一次 quitRequested"防丢失唤醒。
验收：真实点击关闭按钮后 6 秒内**进程退出**（判断进程，不要判断窗口句柄——
窗口销毁后 `MainWindowHandle` 会落到控制台窗口上，看起来"窗口还在"）。

### 方法论教训
这四条"量具错误"会连续误导判断，全部踩过：
资源 ID 当句柄 / 客户区坐标指边框 / 最大化或拖动后用旧矩形算按钮点 /
用 `MainWindowHandle` 判断窗口存活。
规矩：**每次点击前重新取 `GetWindowRect` + `DWMWA_CAPTION_BUTTON_BOUNDS`；
存活一律查进程。**

---

## 10. 诊断浮层（`ui.diagnostics`）为什么在 demo 里会“跑位”或“看不见”

右上角那块 `Dirty redraws N / M  draw … cpu … max …` 是库自带的诊断浮层，
**默认开启，Debug 和 Release 都会绘制**（`host.hpp:1125-1130` 无条件装配，
`Render` 里没有 `#ifndef NDEBUG`）。要关掉用公开 API `UiHost::SetCacheDiagnostics(false)`；
`showCacheDiagnostics_` 是私有成员，外部改不到。所以"Release 截图里没有面板"先怀疑被关掉了。

它只有一份实现（`ui/core/host.hpp` 的 `detail::DiagnosticsOverlay`），gallery 与
demo 共用。但两边宿主装配方式不同，踩过两个坑：

### 症状

1. demo 的浮层画在**左侧卡片的位置**，压住 “Command Surface”，不在右上角；
2. 位置改对之后**整块消失**，连 `FillRectangle` 画的红块都不出现。

### 根因

**坑一：浮层被场景重建销毁，指针与卡片复用同一地址。**

`default_host.hpp` 的 `BuildDefaultScene()` 当年第一步是 `components_.clear()`（现在改成 `ClearSceneComponents()`，保留 `ui.diagnostics`），
而诊断浮层的 `unique_ptr` 就在 `components_` 里——一起被销毁，
`diagnosticsOverlay_` 变悬空。随后新建的左卡片分配在同一地址，于是
`ApplyArrangedBounds(leftCard_, leftCardBounds)` 实际写的是浮层对象的 `bounds`。
探针实测：

```
ov=0x14187edb310  lc=0x14187edb310     ← 浮层指针 == 左卡片指针
bounds=(224,52)-(561.5,569.5)          ← 浮层拿着卡片的矩形在画
```

**坑二：宿主层裁剪框（`hostBounds`）够不到浮层。**

`ui_window.hpp` 用 `layer.spec.hostBounds` 作为宿主层的 `PushAxisAlignedClip`。
demo 原来把它设成 `VisibleUiBounds()`（所有卡片的并集，上沿从卡片开始），
而浮层贴在**视口**顶部 `viewport.top + 4`，整块落在裁剪框外被裁掉。
gallery 的裁剪框与视口本来就是一个矩形，所以那边一直正常。
竖条探针能直接看到裁剪边缘：同一根红条 `y=300` 可见、`y=30` 不可见。

### 改法

| 位置 | 改法 |
|---|---|
| `ui/core/host.hpp` + `ui/core/default_host.hpp` | 新增 `ClearSceneComponents()`：清场景时只移除普通组件、保留 `ui.diagnostics`；`BuildDefaultScene()` 用它替换 `components_.clear()` |
| 应用侧 `hostLayer.hostBounds` | 返回**整个 UI 视口** `(panelWidth, captionHeight, clientW, clientH)`，不要用卡片并集 |

两条缺一不可：只修第一条 → 位置对了但被裁掉；只修第二条 → 位置仍跟着卡片走。

### 证据

- `artifacts/pic/dbg_head_top.png`：改前，浮层在卡片位置；
- `artifacts/pic/clipfix2_top.png`：改后，浮层回到右上角、折叠态一行、▸ 按钮可见；
- `artifacts/pic/gal_dbg_top.png`：gallery 不受影响。

### 附带结论

- 浮层是**悬浮组件**，位置只由 `SyncViewport()` 写 `bounds`；不要指望它在卡片
  排版里被正确摆放，也不要在 `ApplyArrangedBounds()` 里对它做特殊判断——
  指针混叠时那等于在改卡片本身，会把整个布局带乱。
- 场景重建接口凡是会 `components_.clear()` 的，都必须走宿主提供的保留式清空，
  否则任何“宿主自有组件”都会重蹈这个覆辙。
---

## 11. 经典子控件 + DWM 扩展帧三键：caption 带的「黑底 hack」

demo 左边那排控件是**经典 Win32 子窗口**（`PanelClass` + 单选/下拉/按钮），
所以顶层窗口**不能**设 `WS_EX_NOREDIRECTIONBITMAP`——一设，子控件整块不绘制
（实测：面板区域变透明，露出后面的资源管理器窗口）。保留重定向表面的代价是：
顶层同时又要用 DWM 扩展帧（caption 带里画标题/图标，三键交给 DWM），
而 **DWM 的最小化/最大化/关闭是透明合成，caption 带下面必须有一层不透明底**。

基线（`7a3c497^:demo/main.cpp`）是靠三件事一起成立的，缺一条就复发：

1. **窗口类 `style = 0`**。基线 `WNDCLASSW wcMain = { 0 };`（第 1940 行），
   没有 `CS_HREDRAW/CS_VREDRAW`。这两个类风格会让系统在每次改宽高时
   把**整个客户区**标脏。
2. **首帧把 caption 带刷成不透明黑**。基线第 1885–1898 行：
   `static bool s_isFirstPaint` + `FillRect(rcCaption, BLACK_BRUSH)`。
   这块底是静态的，所以只刷一次——不是“忘了删的优化”。
3. **平台 `WM_PAINT` 只 `ValidateRect` + `RequestRedraw`，自己不重绘**
   （像素归 DComp/Present 管）。所以刷黑之后没人再动这块表面。

移植后这三条腿被拆了两条：平台的 `wc.style` 一度变成 `CS_HREDRAW | CS_VREDRAW`（现在已改回 `0`），
`hbrBackground` 变成 `nullptr`（基线是 `BLACK_BRUSH`）。于是失效链成立：

```
改宽高 → CS_* 把整块客户区标脏 → 平台 WM_PAINT 只 ValidateRect 不重绘
       → demo 的 s_isFirstPaint 已经翻过页，不再刷黑
       → caption 带的窗口表面作废且没人补画 → DWM 透明三键失去合成底 → 整块不画
```

最迷惑的地方：`DwmGetWindowAttribute(DWMWA_CAPTION_BUTTON_BOUNDS)` 仍返回正确矩形，
`DWMWA_EXTENDED_FRAME_BOUNDS` / `DWMWA_NCRENDERING_ENABLED` 也全正常，
`DwmExtendFrameIntoClientArea` 重设、`SWP_FRAMECHANGED`、`WM_NCPAINT`、
`RedrawWindow(RDW_FRAME)`、DWM cloak 全部救不回来——因为它们改的是**几何**，
坏的是**表面**。只有 `ShowWindow(SW_MINIMIZE)` + `SW_RESTORE` 能恢复，
因为那一下是系统重建 NC 表面。

**移植自查**：

- `wc.style` 必须是 `0`；谁把它加回 `CS_*`，三键就会在 resize 后消失。
- `s_isFirstPaint` 的守卫不要动：改成“每帧刷黑”也能工作，但那是拿 GDI 往
  每帧的红路里插一脚，没必要。
- 平台 `WM_PAINT` 若哪天真改成自己重绘，必须连带把 caption 带重刷黑底，
  否则一样失去合成底。
- `hbrBackground` 基线是 `BLACK_BRUSH`（兜底：万一真走到 `DefWindowProc`
  擦背景，也还是黑的）；移植后是 `nullptr`，这条兜底没了，所以第 1 条更重要。

**证据**：修复后真实拖顶边 3/3 次右上角关闭键深色像素 `112`（健康区间
112–264，坏的时候是 0）；截图见 `artifacts/pic/dragok_*_topdrag200.png`，
细节与交叉实验见 `docs/PERF_PITFALLS.md` 第十八条。

## 12. 构建期版本戳与并行编译（2026-11）

### 症状

- 右键 `build\Release\fusion_window.exe` → 属性 → 详细信息，`FileDescription`
  写着 `fusion_window  baseline-4e2f3b8-38-g3d15bc3  3d15bc+dirty`，
  而 `git log` 的 HEAD 早就往前走了几十个提交；同一个 `build\` 里几个 exe
  的戳还各不相同，分不清哪个是这次编的。
- `build\*.vcxproj` 里搜不到 `/MP`：`AdditionalOptions` 只有 `%(AdditionalOptions) /utf-8`。

### 根因

两条独立的原因，都出在 CMakeLists：

1. **版本资源只在 configure 时生成一次**。原来用
   `execute_process(... -P cmake/gen_version.cmake)` 在 configure 阶段写
   `build\version_<target>.rc`，然后把它当源文件参与链接。之后无论提交多少次，
   只要不重新 configure，rc 就不会更新——它冻在 11-03 那次 configure 的哈希上。
2. **`add_compile_options` 只对"之后创建"的 target 生效**。`/MP` 那行原本写在
   文件末尾（`add_executable` 之后），于是两个工程一个都没吃到，
   vcxproj 里 `/MP` 出现 0 次，等于一直单线程编。

### 改法

版本戳改成构建期规则，并让依赖盯住"提交时真的会变"的 git 文件：

```cmake
add_custom_command(
    OUTPUT "${_version_rc}"
    COMMAND ${CMAKE_COMMAND} -DSRC=... -DOUT=${_version_rc}
            -DTARGET_NAME=... -DEXE_NAME=...
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/gen_version.cmake"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/gen_version.cmake"
            "${CMAKE_CURRENT_SOURCE_DIR}/.git/logs/HEAD"   # 每次提交/切分支都追加
            "${CMAKE_CURRENT_SOURCE_DIR}/.git/index"       # git add 会重写
            "${CMAKE_CURRENT_SOURCE_DIR}/.git/HEAD"        # 切分支
            "${CMAKE_CURRENT_SOURCE_DIR}/.git/packed-refs"
            "${CMAKE_CURRENT_SOURCE_DIR}/.git/refs/tags")  # tag 增删（目录 mtime）
    COMMENT "刷新版本资源（tag + 6 位哈希）"
    VERBATIM)
```

坑中坑：**别依赖 `.git/HEAD` 单独一项**。HEAD 里存的是
`ref: refs/heads/wip-next`，`git commit` 只改 `refs/heads/wip-next`，
HEAD 的内容和 mtime 都不动——第一版就是这么写的，实测提交后构建根本不跑，
exe 里还是旧哈希。`logs/HEAD` 才是每次提交都会追加的那个文件。
`gen_version.cmake` 里已有"内容相同就不写文件"的短路，所以 git 没动时
它不写 rc、也就不会触发重新编译和重链接。

`/MP` 挪到 `add_executable` 之前（目录属性在 target 创建时被复制，写晚了等于没写）：

```cmake
if(MSVC)
    cmake_host_system_information(RESULT FUSION_LOGICAL_CORES QUERY NUMBER_OF_LOGICAL_CORES)
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/MP${FUSION_LOGICAL_CORES}>")
endif()
```

注意 `/MP` 只并行**同一个工程内的多个 .cpp**；本工程每个 exe 只有 1 个 .cpp
（`src/demo.cpp`、`src/gallery.cpp`），所以今天它带来的加速是 0。
想同时编两个 exe 要用工程级并行：`cmake --build build --config Debug --parallel`
（转成 MSBuild `/m`）。/MP 仍然留着：以后一个工程拆出第二个 .cpp 时自动生效。

### 证据

- 生成的 vcxproj 里：`<MultiProcessorCompilation>true</MultiProcessorCompilation>`
  + `<ProcessorNumber>22</ProcessorNumber>`，两个工程 × 各配置都有（22 = 逻辑核数）；
- 提交 `110e0e9` 之后**不手动 configure**、直接 `cmake --build`，日志出现
  `刷新版本资源 fusion_window（tag + 6 位哈希）`，exe 属性里立刻变成
  `v0.4-caption-and-scroll-fixes-4-g110e0e9  110e0e`；再跑一次构建 exe 时间戳不变
  （rc 内容没变 → 不重编 rc、不重链接）；
- 内容没变时 rc 的 mtime 保持原值（实测停在 `21:06:32` 不动），确认没有引入无谓重链接；
- 参考耗时：Debug 全清重编（两个 target、含 rc 与链接）41.8 s。