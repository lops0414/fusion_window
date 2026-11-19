# facade 一等尺寸：`width` / `height`（R62）

`WidgetFacade` 上有一对一等的尺寸属性，任何控件都能直接指定自己占多大：

```cpp
auto& a = page.Add<ui::Button>({ .text = L"固定", .width = 200, .height = 120 });
auto& b = page.Add<ui::Button>({ .text = L"撑满", .width = ui::Size::Auto });
auto& c = page.Add<ui::Button>({ .text = L"跟父级", .width = ui::Size::Inherit });

a.width = 240;                  // 运行期照旧可写（属性路径 R4，写后重排）
b.height = ui::Size::Auto;
```

类型定义在 `include/fusion/ui/core/align.hpp`（`ui::Size`，与 `ui::Align` 同宿主）；属性在
`WidgetFacade`（`include/fusion/ui/api/widgets.hpp`）；布局消费在
`include/fusion/ui/api/app.hpp` 的 `ColumnLayout` / `RowLayout` / `OverlayLayout`。

## 0. 只有一个名字：`ui::Size`

尺寸类型**只有一个**：`ui::Size`（内部定义在 `fusion::ui`，`::ui` 里 `using` 暴露，
两者是同一个类型，`static_assert` 锁在 `ui_facade_size_test` 里）。取值也**只有一套**
类内静态常量，全部首字母大写：

| 唯一写法 | 含义 |
|---|---|
| `ui::Size::Unset`（= `ui::Size{}` / 不写 / `0`） | 走 preferred → 内容 → 默认 |
| 数字（`200.0f`） | 显式固定 DIP |
| `ui::Size::Auto` | 撑满父级同轴可用内尺寸 |
| `ui::Size::Inherit` | 取父容器同轴外框尺寸 |

**不存在** `ui::size::unset` / `ui::size::autoSize` / `ui::size::inherit` 这类小写别名，
也没有 `SizeKind` 之类的第二个枚举入口——要写尺寸就写 `ui::Size::Xxx`。

```cpp
b.width = ui::Size::Auto;        // ✅
b.width = ui::Size::Unset;       // ✅ 显式回到"按内容"
b.width = 200.0f;                // ✅ 数字隐式构造
b.width = ui::size::unset;       // ❌ 编译失败：没有这个命名空间
```

## 1. 尺寸语义表

| `width` / `height` 取值 | 主轴上怎么排 | 交叉轴上怎么排 | 典型用途 |
|---|---|---|---|
| 数字（DIP，`> 0`） | 固定尺寸，**不参与**弹性分配（即使 `stretch > 0`） | 同上，先按 min/max 夹紧 | 图标按钮、定宽输入框 |
| `ui::Size::Auto` | 撑满父级**可用内尺寸**（父 padding 已扣），等价于 `stretch = 1` | 同上 | 满宽卡片、撑满按钮 |
| `ui::Size::Inherit` | 取父容器**同轴外框尺寸**（含父 padding；父级自己是 auto 时它已在 rect 里解析完） | 同上 | 与父面板等宽的分栏 |
| `0` / 不写（`Unset`） | 走 `preferred*` → 内容 SizeHint → 控件默认高度 | 走 `preferredWidth` / 内容宽 / 撑满 | 绝大多数控件 |

两个轴向**各自独立解析**，互不影响（`width=Auto` 且 `height=120` 完全合法）。

## 2. 优先级（严格按序）

1. **数字**：显式固定值先于一切；
2. **`minWidth/maxWidth`、`minHeight/maxHeight` 夹紧**：`width=100` + `minWidth=150` → 150；
   `width=200` + `maxWidth=180` → 180（先 max 后 min，min 赢，与 CSS 一致）；
3. **`Inherit` / `Auto`**：按父级尺寸解析；
4. **`preferred*` / 内容 SizeHint（`ContentWidth/ContentHeight`）**；
5. **控件默认高度**（`InitPreferredHeight` 登记的兜底，如 Button 44）。

容器侧的 `stretch`（= 布局 `grow`）与 `align` **不再覆盖显式尺寸**：
`stretch=1` 的按钮写了 `width=120` 就是 120px，不会被拉伸。
想让它被拉伸就**不要**写 `width`（或写 `width = ui::Size::Auto`）。

## 3. 与其它布局语义的关系

- 主轴分配仍是标准 Flexbox（`docs/LAYOUT_FLEX.md`）：显式尺寸的项按**固定项**处理
  （`grow` 被强制清零），剩余空间留给 `grow > 0` 的项；
- `Auto` 在 Row 里等价 `stretch = 1`（多个 Auto 子项按权重分剩余）；在 Column 里等价
  "吃掉剩余高"。纵向默认仍然**不推断**，`Auto` 是唯一让纵向撑满的声明式写法；
- Overlay 层：子项没写 `bounds` 时，`width/height` 直接决定矩形（左上角保持容器原点）；
  写了 `bounds` 则 `bounds` 优先（绝对定位覆盖尺寸声明）。

## 4. 线程契约（R4）

`width` / `height` 是 `Property<Size>`：任意线程可写，写后只请求重排（下一帧生效），
不持任何 GUI 锁、不加 mutex。`Size` 是 8 字节平凡类型（`Kind` + `float`），
没有额外共享状态。

## 5. 在 Options 里写（聚合初始化）

所有 facade 的 `Options` 都带两个字段（放末尾，不影响既有 designated initializer 顺序）：

```cpp
page.Add<ui::Card>({ .title = L"卡片", .width = ui::Size::Auto, .height = 240 });
```

`Canvas` / `Skeleton` **不再有第二套 `width`/`height`**：它们曾经各自声明
`Property<float> width/height`（画布像素尺寸 / 骨架块尺寸），把基类那份**遮蔽**掉了——
C++ 名字隐藏，`canvas.width = ui::Size::Auto` 会直接编译失败（`Size` 塞不进
`Property<float>`）。现在这两个成员已删除，`.width` / `.height` 对**所有**控件只有
基类 `Property<Size>` 一个语义。

| 控件 | 原来的第二个 `width/height` | 现在 |
|---|---|---|
| `Canvas` | 画布后备缓冲的像素尺寸（改它不会动布局） | 像素尺寸 = 布局矩形，见 5.1 |
| `Skeleton` | 骨架块尺寸（setter 实际写 `preferredWidth/Height`） | 就是布局尺寸，没有第二份 |

### 5.1 Canvas 的像素尺寸 = 布局矩形

写 `width` / `height` 就是决定画布在页面里占多大，缓冲跟着这个矩形走：

```cpp
auto& canvas = page.Add<ui::Canvas>({ .width = ui::Size::Auto, .height = 40 });
canvas.height = 120;              // 运行时改：下一帧布局变高，缓冲随之重建
float w = canvas.PixelWidth();    // 只读口（逻辑像素，验收/DPI 换算用）
```

- `CanvasComponent::SyncSizeToBounds()` 在每次绘制前把逻辑尺寸对齐到 `Bounds()`，
  尺寸真变了才让缓存失效——静止帧尺寸不变，R48 零重绘不受影响；
- `Add` 时没写（`Unset`）或写 `Auto`/`Inherit`，初始尺寸用默认 `320×200`，
  布局第一帧就把它改过来——**不会**再出现"缓冲被建成 1×1 然后拉糊"的情况；
- `PixelWidth()/PixelHeight()` 是只读的，没有对应的可写属性（写了就又是第二套语义）。

这条顺带修掉一个既有 bug：`Canvas` 以前自己也声明了 `component_`，同样遮蔽基类成员，
导致 `WidgetFacade::Component()` 对 Canvas 永远返回 `nullptr`，布局和渲染都拿不到它。
现在只有基类那一份，Canvas 参与布局/命中/渲染与普通控件一致。


## 6. 验收

Target `ui_facade_size_test`（真实窗口、真实帧边界）。`--auto` 自退；证据
`artifacts/selftest/facade_size.txt`：

| criterion | 场景 | 实测 |
|---|---|---|
| `fixed` | `Add<Button>({.width=200,.height=120})` | `200.0x120.0` |
| `content` | `width = 0` → 内容宽 + 默认高 | `width=69.0`（= 内容 hint）`height=44.0` |
| `clamp_min` | `width=100` + `minWidth=150` | `150.0` |
| `clamp_max` | `width=200` + `maxWidth=180` | `180.0` |
| `stretch_keep` | Row 里 `width=120` + `stretch=1` + 右侧 Spacer | `120.0`（没被拉伸） |
| `auto` | `width=Auto`，父 Row padding=8 | `908.0` = 外框 924 − 2×8 |
| `inherit` | `width=Inherit`，父 Row padding=8 | `924.0`（比 Auto 正好宽 2×8） |
| `runtime_set` | Add 时不写 width（95 = 内容宽），拿句柄后 `b.width = 240` | `before=95.0 after=240.0` |
| `runtime_auto` | 同上再写 `b.width = ui::Size::Auto` | `924.0`（撑满所在行） |
| `canvas_auto` | `Add<Canvas>({.width=Auto,.height=40})` | `pixel=924.0x40.0`（缓冲 = 布局矩形，不是 1px） |
| `skeleton_runtime` | `Add<Skeleton>({.width=200})` 后 `sk.width = 120` | `before=200.0 after=120.0` |

汇总行：`facade_size fixed=200x120 auto=1 clampMin=150 clampMax=180 stretchKeep=1 pass=1`。

运行时写入是"本帧写、下一帧生效"：只存 `Size` + 请求重排，布局在帧尾跑。

回归：`ui_gallery --auto --exit-after-tests`、`ui_hello`（冒烟起窗/关窗）、
`ui_primitives_test`/`ui_split_view_test`（既有失败与 HEAD 基线一致）、
布局敏感 10 target 冒烟（`tools/probes/step8_smoke.ps1`）。
