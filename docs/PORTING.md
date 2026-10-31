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
ui/native_ui.hpp          聚合头（一行一个 include，按依赖排序）
ui/core/                  ui_component.hpp  组件基类 / Property / 动画槽 / 虚接口
                          layout.hpp        垂直/水平/对齐布局
                          scene_graph.hpp   场景图（lane）+ 四叉树命中索引
                          host.hpp          UiHost（场景装配/布局/事件/渲染循环）
                          default_host.hpp  DefaultUiHost（演示场景，**不在聚合头里**）
ui/components/            common.hpp + 一个控件一个文件
```

`ui/native_ui.hpp` 只聚合同库本体（组件 + 宿主），**不包含
`default_host.hpp`**。那 260 行是 demo 的具体控件组合，放进聚合头会让每个
消费者都被迫编译它（`ui_gallery` 一度就是这样）。想去掉自己的场景、只留空壳时
不必删代码，只要不 include 它。

需要那套演示场景就显式 `#include "ui/core/default_host.hpp"`（`main.cpp` 就是这么做的）。

新控件放 `ui/components/`，然后在 `ui/native_ui.hpp` 按依赖顺序追加一行。

## 3. 最小集成（照着做就能跑起来）

```cpp
#include "ui/native_ui.hpp"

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
| `WM_PAINT` / `WM_TIMER` | 渲染（`NeedsContinuousRedraw()` 为真才需要定时器） |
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

`artifacts/selftest_native_ui.ps1` 与 `ui_gallery` 的自检（`FUSION_GALLERY_SELFTEST=1`）都在用这套断言。

## 7. 已知限制

- `ui/core/default_host.hpp` 里的 `DefaultUiHost` 是**演示场景**，正式项目不要继承它，继承 `UiHost` 即可。它不在 `ui/native_ui.hpp` 里，不 include 就不会被编译。
- `UiHost` 这个名字带 "Demo"，但它是**通用宿主**（场景装配 + 布局 + 事件 + 渲染循环）；场景内容靠重写 `BuildScene()` 提供，库里不含任何默认场景。
- 静态渲染缓存按组件粒度；`SupportsCachedRendering()` 返回 `true` 的控件在内容变化时必须 `MarkCacheDirty()`。
- 弹层（ComboBox 下拉）靠 `HasOpenPopup()` 浮到最上层，自定义弹层控件必须重写它并正确实现 `PopupHitTest`。
