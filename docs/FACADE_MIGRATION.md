# Facade 迁移手册（阶段 3/4 用）

> 两个已完成的样板：`ui::TextBlock`（有文本/字体/rich text）、`ui::Separator`（最简）。
> 目标：47 个 facade 全部收敛成"Options 是基类、组件持引用、外壳只做转发"。

## 0. 先分类（决定能不能迁）

| 类型 | 特征 | 处理 |
|---|---|---|
| **有组件的 Leaf**（27 个） | `ReleaseComponent()` 返回 `unique_ptr<UIComponent>` | 按本文迁移 |
| **无组件的 Leaf**（如 `Spacer`） | `ReleaseComponent()` 返回 `nullptr`，只占布局 | **不迁**（没有组件可挂三件套，`width/height/grow` 本来就是布局规格） |
| **Component**（容器，18 个） | `ComponentFacade` + 内嵌 `Container` | 阶段 4：`T::kAcceptsChildren = true` + 外壳转发 `Add` |
| **直连 WidgetFacade**（11 个） | 没有 Options | 阶段 4 收口 |

## 1. 组件侧（`include/fusion/ui/components/**`）

1. 在组件类里加三件套：

```cpp
struct Options {
    // 可写 + 下一帧可见 → Property<T>
    Property<std::wstring> text{};
    Property<D2D1_COLOR_F> color{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };  // a==0 = 跟随主题
    Property<Size> width{};      // 一等尺寸必须是 Options 直接成员（C++20 指定初始化）
    Property<Size> height{};
    // 构造期常量 → 裸值，**顺序必须与改造前一致**（指定初始化按声明顺序写）
    float fontSize = 0.0f;
    bool bold = false;
    DWRITE_WORD_WRAPPING wrap = DWRITE_WORD_WRAPPING_WRAP;
};
struct Slots {};
struct Events { /* 交互信号，如 Signal<std::wstring,std::size_t> linkClicked; */ };
static constexpr bool kAcceptsChildren = false;
```

2. 存储成员改成**对 Options 字段的引用**（同一对象，不是副本）：
   `Property<std::wstring>& text_ = options.text;` 之类 —— 组件内部原有代码不用改。

3. 声明顺序铁律（否则引用绑到未构造对象 = 崩溃）：
   ```
   Options& options_;            // 最先
   ...其余依赖...
   TextStyleProperty textStyle_; // 派生状态
   Property<T>& xxx_;            // 对 options 的引用
   public: Property<T>& xxx;     // 对外名（如果旧 facade 暴露过）
   ```
   引用一律在**被引对象之后**声明；构造初始化表按同一顺序写。

4. 构造统一成：
   ```cpp
   template <class Context>
   Xxx(Options& options, Slots&, Events&, const Context& context)
       : options_(options), ... { WireProperties(); }
   ```
   （`context` 用模板推导：组件在 `widgets.hpp` 之前编译，不能命名 `WidgetContext`。）

5. `WireProperties()`：**只做组件内部反应**（`MarkContentChanged()` / 派生状态同步）。
   `requestLayout` / `requestRedraw` 的决策在**外壳**——组件拿不到它们。

6. 需要 format / 主题色等 facade 侧解析结果时，加一个引导函数：
   ```cpp
   void InitializeLook(ComPtr<IDWriteTextFormat> format, /* 主题色 */ ...);
   ```
   由 facade 构造后立刻调一次。

## 2. 外壳侧（`include/fusion/ui/api/*.hpp`）

```cpp
class Xxx final
    : public fusion::ui::FacadeBase<Xxx, fusion::ui::detail::Xxx, LeafFacade> {
    using Base = fusion::ui::FacadeBase<Xxx, fusion::ui::detail::Xxx, LeafFacade>;
public:
    using Options = fusion::ui::detail::Xxx::Options;
    using Slots   = fusion::ui::detail::Xxx::Slots;
    using Events  = fusion::ui::detail::Xxx::Events;

    Xxx(const detail::WidgetContext& context, Options options)
        : Base(std::move(options), context) {
        GetImpl().InitializeLook(detail::CreateWidgetTextFormat(context, ...), context.tokens.xxx);
        InitPreferredHeight(context, 24.0f);   // 若原来有
        // 布局决策（如文本变化）在这里挂：
        this->text.AddOnDirty([this] { /* RequestLayoutAfterPropertyChange / RequestRedrawOnly */ });
    }
};
```

**必须钉住尺寸**（D3.2）：`Options` 里若有 `width/height`，句柄上必须只有一个、且指向
`WidgetFacade` 那份视图属性。**`using ::ui::WidgetFacade::width;` 不能用**（原因见下），
必须用同名引用成员遮蔽：

```cpp
Property<Size&>& width;    // = WidgetFacade::width
Property<Size&>& height;
// ctor: , width(::ui::WidgetFacade::width), height(::ui::WidgetFacade::height)
```

**`using` 失败的真实机制（2026-12-01 查明，纠正旧说法）**：不是"解析到 Options 的同名成员"。
实测（HEAD `58604d8`，Release，临时探针已回退）：

- `cdb dt -v ui_facade_size_test!fusion::ui::Button`：`WidgetFacade::width` **全类只有一份**，
  位于 `WidgetFacade` 内 `+0xB28`（绝对 `+0xB30`）；`sizeof(Button)=9112 < 2×sizeof(WidgetFacade)=15616`
  → **不存在两份基类子对象**；
- 但 `&b.width` 算出来是 `b+0xB28`，比正确地址**少 8 字节**（= `WidgetFacade` 相对 `Button` 的基类偏移）；
- 于是写入落到 `idealHeight` 尾部：`WidthSpec()` 保持 0、布局不动、**静默踩内存**；
- 对照：`&b.bounds`（非 `using` 引入的普通继承成员）地址正确（`sameBounds=1`）；
  显式 `static_cast<WidgetFacade&>(b).width = 300` 后 `WidthSpec()=300`（基类路径可用）；
- 最小复现（单 TU、同样的多重继承链 + 同名遮蔽者）：`&b.width == &base.width`，偏移**正确**
  → 差异只在**模块化 TU**。

结论：这是 MSVC 在模块化 TU 下对「`using` 引入中间基类数据成员」的**地址生成缺陷**（漏加基类偏移），
不是继承结构写错。**不要为了省 16 字节去试 `using`**；`virtual` 继承方案尚未验证（见 `docs/TODO.md` 第 18 条）。

**判据（两道，缺一不可）**：

1. 编译期（`facade_skeleton_test`；当前实现是引用成员，所以 `decltype` 是 `Property<Size&>&`）：

```cpp
static_assert(std::is_same_v<decltype(std::declval<ui::Xxx&>().width),
    common::Property<fusion::ui::Size&>&>, "x.width 必须解析到 WidgetFacade::width");
```

2. 运行时（`ui_facade_size_test` 的 `width_identity`）：`&b.width == &static_cast<WidgetFacade&>(b).width`
   —— 这条才能抓到"类型对、地址错"的 codegen 缺陷，编译期判据抓不到。

**必须删掉**：手写 `Property<...&>` 视图、`WidgetCell<>` 成员、`CommitFrame()` override、
`Options options_` 副本、`Raw()`。

**保留**：`ContentHeight/ContentWidth/BaselineOffset` 等度量的转发、组件专属方法
（`SetRuns`/`HitTestText`/... 一行转发到 `GetImpl()`）。

## 3. Add 侧

具名 facade 走既有 `App::AddWidget<T>`（ctor 仍是 `(ctx, Options)`），**不需要**新代码。
没有具名 facade 的裸组件走 `App::AddComponent<T>`（阶段 2a 已加）。

## 4. 验收（每个都要过）

**不作为判据的测试**（本机既有抖动，同一提交两次跑结论不同，已用对照实验确认）：
- `ui_lifecycle_test`：动画 owner 悬空崩溃（session 起点 `7eb3f70` 同样 1/10 崩）；
- `ui_split_view_test` 的 `split_drag maxErr`（80ms 采样窗口，基线也 1/3 失败）；
- `ui_primitives_test` 的 `over=1 (peak ~3ms)`（贴着预算抖）；
- `ui_step8_test` / `ui_theme_window_test`：交互式，不解析 `--auto`。

替代验证方式：`ui_gallery --auto`（含截图基线）、`ui_facade_size_test`、
`ui_primitives_test` 的**功能判据**（pass 行里除 over 之外的项）。


1. `cmake --build build --config Release` 与 `--config Debug` 都是 0 error、44/44 exe；
2. 该控件相关的测试 `rc=0`（`ui_gallery --auto --exit-after-tests` 必跑）；
3. `git grep -c "WidgetCell"` / 手写视图计数**只减不增**；
4. `ui_hello` 关窗 < 2s，`python tools/probes/close_ms_probe.py build/Release/ui_hello.exe`。

## 4.5 已知坑（更新：暗礁清单）

- **替换构造时最容易丢成员**：`Tooltip` 的 `showDriver_`/`hoverDriver_` 被整段漏掉后，
  `Property<float&>` 默认构造 = 空 getter/setter，`ui::animate_for` 一写值就
  `std::bad_function_call` → 进程 0xC0000409 快速失败、**连证据文件都不写**。
  自检方式：`grep -c "成员名(" 组件文件`，新老构造各应出现一次。
- **GUI 子系统 exe 的退出码别信 MSYS**：`ui_primitives_test` 崩溃时 bash 报 127
  （看起来像"命令找不到"）。用 `cmd /c "start /wait ... & echo EXITCODE=%ERRORLEVEL%"`
  看真实值：`-1073740791` = 0xC0000409 = 快速失败。


- **别把相邻的成员初始化合并**：`Tooltip` 的 `showDriver_(a, b), hoverDriver_(a, b, {过渡})`
  是两个成员；我一度把 `hoverDriver_` 的 `{ .duration, .easing }` 并进了 `showDriver_`，
  编译报"Property<float&> 不接受 3 个参数"——不是缺能力，是我拼错了。改组件构造时
  先按行确认每个 `成员名(` 的边界。
- **迁移时容易漏掉 facade 上的测试探针**（`AppearProgress`/`CloseRect`/`ExitProgress` 等）：
  `ui_primitives_test` 会立刻抓到（`failure=Alert close count=0`）。迁移前先
  `grep -rn "<控件>->" src/tests` 把用到的成员列全。


- `Property<T>` 的默认比较是 `std::equal_to`；`D2D1_COLOR_F` / `StyledTextRange` / `TextStyle`
  已补 `operator==`。新类型要么补 `operator==`，要么在声明点传比较器。
- 指定初始化必须按声明顺序；改 Options 字段顺序会让全仓调用点报 C5337/C2664。
- 文本变化的重排请求留在**外壳**（`text.AddOnDirty`），漏了会让拖动/布局慢一帧
  （split 的 1:1 跟随会出现稳定 47px 误差）。
- `FacadeBase` 用 `unique_ptr` 持组件 + `implRaw_` 存活指针：`ReleaseComponent()` 之后
  外壳仍要能度量（`*impl_` 会空指针崩溃）。


### 坑 6：在类中间插入 `private:` 会把后面的公开 API 一起关进去（踩了 3 次）

闭合方式固定为：私有成员块写完**立刻重开 `public:`**，并在动手前 `grep -n "public:\|private:" 文件`
看清后面还有哪些「外部要用的方法」（`ApplyScrollOffset` / `VerticalBar` / `SelectionKey` /
`PaintBounds` / `CheckAmount` …）——它们大多是被 app.hpp / gallery 直接调用的。


### 坑 7：成员初值只在“旧构造”里给过（Button 踩到）

`detail::Button` 用 `primary_` 选填充槽；旧构造由 facade 显式传 `true`，
我写在 Options 路径的新构造却没给初值 → 次要按钮会换到另一个颜色槽。
**对策**：迁移时把旧构造的**每一个**成员初值逐行对照一遍，不只看“字段是否搬全”。


### 坑 8：`Options` 必须写在**类内**（否则概念不满足）

`ComponentLike` 要求 `typename T::Options`。如果组件的 Options 写在命名空间作用域
（像老 Select 的 `SelectOptions`），`FacadeBase<..., T, ...>` 会直接报 C7602「关联约束未满足」。
搬进类内即可；需要过渡时在类内 `using OldName = Options;`。


### 坑 9：Options 字段类型必须与成员一致（颜色）

组件成员若是 `MakeColorProperty(...)`（`Property<D2D1_COLOR_F>`），Options 里对应字段
**也必须是 Property**。写成裸 `D2D1_COLOR_F` 会直接报「无法从 D2D1_COLOR_F 转换为
Property&」，而且更隐蔽的后果是：丢了运行期可写能力。


### 坑 10：Options 字段顺序必须匹配**已有调用点的指定初始化顺序**（现有 9 处 C5337）

`Property` 化之后我调整过 Options 的字段顺序，但没有逐处核对调用点的
`{.a = ..., .b = ...}` 是否仍按新顺序书写。MSVC 给出 **C5337**（非标准扩展：
指示符出现在声明顺序之外，初始化程序按声明顺序运行）。

修前受影响（`build/Release` 全量构建 9 条，现为 0）：

| 组件 | 调用点 | 越序字段 |
|---|---|---|
| `TextInput::Options` | `gallery/catalog.hpp:454,457`、`demo/demo_scene.hpp:284,295` | `.text` 写在 `.label`/`.placeholder` 之后 |
| `Tabs::Options` | `gallery/catalog.hpp:764` | `.selected` 写在 `.items` 之前 |

**危险点**：一旦某个 designator 的表达式引用了另一个成员（`.x = y.z`），按声明顺序
执行就会读到**未初始化**的值——这类问题编译只给警告，跑起来是错值。

**已修（`af67d99`）**：`TextInput`（label/placeholder 提前）、`Tabs`（items 提前）、
`Skeleton`（width/height 提前）三处调完，Release 与 Debug 的 `grep -c C5337` **均为 0**。
今后任何 Options 变动，判据就是这条：**全量构建 0 条 C5337**。


### 坑 11：高度依赖文本布局的控件，format 必须**构造前**就在

`Textarea`/`Input` 这类控件的 `DesiredHeight()` 走 `inner.ContentSize()`，而内部文本布局
是在**构造期**用 `bodyFormat_` 建的。走"先构造、后 `SetFormats` 注入"会量到 0 高度
（`textarea.overflow` / `textarea.scroll` 失败）。

**做法**：让 Options 末尾带 `factory/bodyFormat/iconFormat` 三个 `ComPtr`，facade 在
`Base(FillFormats(std::move(options), context), context)` 里构造前填好。
追加在字段末尾可保持既有 designated-init 顺序（C5337 = 0）。

**对照**：`Combobox`/`Select` 用"事后 `SetFormats`"是可以的——它们的布局不依赖文本度量。
判据：**DesiredHeight/ContentSize 是否用到该 format**。


### 坑 12：`Property<D2D1_COLOR_F>` 的脏判定**恒为真**（✅ 已修，`860d97c`）

在 `DefaultEqual` 的 `else` 分支加 `static_assert` 试图强制"T 必须可比较"时，
编译器直接点名：**`Property<D2D1_COLOR_F>` 实例化失败**——`D2D1_COLOR_F` 没有
`operator==`，于是兜底分支 `return false` 生效，**每次写都判为"变了"**。

影响：颜色属性每次赋值都会触发脏回调（重绘/重捕样式）。因为颜色写入很稀疏
（主题切换才写），当前没有可观测问题，但它是**语义上的隐患**：`p = p` 也会标脏。

**已修（`860d97c`）**：
1. `gfx/color.hpp` 的**全局命名空间**加了三个自由 `operator==`
   （`D2D1_COLOR_F` / `D2D1_RECT_F` / `D2D1_SIZE_F`）——放全局是为了让
   `common::Property<T>` 里的非限定 `lhs == rhs` 通过 ADL 找到；
2. `DefaultEqual` 回填 `static_assert(always_false_v<T>, …)`：今后任何类型塞进
   `Property` 却没补 `operator==`，**编译期直接失败**，不再静默降级成"恒脏"。

全量构建 0 error 说明现有类型（`FontSpec`/`TextStyle`/`StyledTextRange`/`MenuEntry`…）
都已可比较——这条检查从此自动守住。

### 坑 13：迁移时把「主题色回退」一起丢了 → 控件整体透明（TextInput 全仓不可见）

`TextInput` 迁移到 FacadeBase 时，`InitializeLook(...)` 的颜色参数从
`context.tokens.background/border/foreground/mutedForeground/primary`
换成了 `Options::surfaceColor/outlineColor/...`，而这些 `D2D1_COLOR_F` 默认是**全 0（透明）**，
于是输入框其实在画，只是画成了透明——所有窗口（hello / app_scene / gallery）都看不到它。

**判据**：控件的绘制颜色如果来自 `Options` 的 `D2D1_COLOR_F`，必须在 facade 构造里做
「a == 0 就回退到 `context.tokens.*`」；迁移时把 `context.tokens.X` 直接替换成
`Options::X` 是错的。

**回归检测**：迁移后至少截一张**默认 Options** 的窗口图，看控件是否可见（本轮就是这个漏网：
数值断言全绿，但控件透明）。修法见 `widgets.hpp` 的 TextInput 构造（`pick(custom, token)`）。

## 5. 例外清单（明确不套 FacadeBase 的控件）

套 FacadeBase 的前提是"**组件的 Options 就是用户写的 Options**"。以下控件不满足，
强行套会改掉公开字段名（= 需求变更，需用户批准），所以保留为预置包装：

| 控件 | 原因 | 处理 |
|---|---|---|
| `Icon` | 是 `TextBlock` 的**预置**：`glyph → text`、`size → fontSize`、`color → accentColor`，并固定 Segoe Fluent Icons 字体。若改用它自己的 FacadeBase，`Add<Icon>({.glyph=…})` 必须改成 `.text=…`。 | 保留包装；等"Icon 独立组件"进阶段 4 再收编 |
| `Spacer` | 没有组件（纯布局占位），无 Options 可托管 | 无需迁移 |
| `MenuBar` / `OverlayTrigger` / `Command` | 是 Component（宿主子控件/浮层），生命周期与 Leaf 不同 | 并入阶段 4 的 Component 批次 |

## 6. Component（可容纳子控件的）迁移配方

与 Leaf **完全同一套**，只有三处差异：

1. 基类第三参用 `ComponentFacade`（不是 `LeafFacade`）；
2. 组件的 `Options` 里写 `static constexpr bool kAcceptsChildren = true;`；
3. 主题令牌/多份 format 通常一起注入，`InitializeLook(tokens, f1, f2, f3, ...)` 里
   调一次 `SyncStyles()` 重新捕获所有 TextStyle。

**不要**自己做内嵌容器：`Add` / `AcceptsChildren` / `ArrangeInner` / `ContentHeight`
都由 `ComponentFacade` 提供，FacadeBase 继承它即可，行为与改造前完全一致。

样板：`Card`（阶段 4a，`c66f327`）。

**已验证的子控件路径**：`deps.Add<ui::Card>({...})` 的返回值仍是 `ComponentFacade&`，
后续 `card.Add<ui::Button>(...)` 照旧可用（继承而非替换）。

## 7. "组件自己也会改状态"的控件（TextInput 型）

前面所有样板都是**单向**的（facade 写 → 组件读）。TextInput 不是：TSF 线程会改文本。

配方（见 `8c85693`）：

1. **权威副本留在组件**（`text_` + `textMutex_`），`Options::text` 做**镜像属性**；
2. 外部写 → `onDirty` → `SetText()`（整段替换）；
3. 内部编辑 → 在**锁内** `StoreSilently` 把权威副本刷进 `Options::text`（不会递归）；
4. 用一个 `currentText_` 快照挡住"外部写回自己"造成的重复整段替换；
5. 构造期常量（label/placeholder/颜色）**不要**做成 Property——facade 没有写入口，
   做成 Property 只是多一层 `.Get()`。

判据：`ui_input_test`（`inputEcho=true typedLen=2 clear=true`）——它真的验了双向。

## 8. 浮层组件（Popover / Dialog / AlertDialog / DropdownMenu / ContextMenu）

与普通 Component 的两点差异（见 `989f9ab`，Popover 是模板）：

1. **外壳不钉 `width`/`height`**：浮层的 bounds 是整个视口，走 `popupLane = true`；
   面板宽度放在 `Options::width`（R62 口径），组件自己消费。
   所以浮层 facade 里**没有**那两行 `Property<Size&>& width/height`。
2. **样式后注入**：`OverlayBase` 的 `OverlayStyle` 由 facade 的
   `detail::MakeOverlayStyle(context)` 造，组件构造时还没有 → 先以空样式构造，
   再 `InitializeLook(style)` → `OverlayBase::SetStyle()`。

其余（Options 类内、三件套、旧构造过渡）与普通 Component 完全相同。
判据：`ui_overlay_test`（浮层专项，`pass=1`）。
