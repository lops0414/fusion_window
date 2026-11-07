# SurfaceStyle：控件的"表面"（边框 / 圆角 / 内边距）

> 头文件：`include/ui/core/surface_style.hpp`
> 关键词：逐边边框、逐角圆角、逐边内边距、`SurfaceViewport`、`FillSurface`、`DrawSurfaceBorder`

## 为什么要这一层

在此之前每个控件都是自己写一套常量：

```cpp
auto rounded = D2D1::RoundedRect(bounds_, 12.0f, 12.0f);     // 圆角写死
context->FillRoundedRectangle(rounded, fill);
context->DrawRoundedRectangle(rounded, outlineBrush, 1.0f);  // 边框宽度写死
```

问题有三个：

1. **四边不能分开设**：想只画下边框（Tabs 的基线）、或让上边框比下边框粗，就只能另写一套 `DrawLine`。
2. **圆角四角不能分开设**：底部内侧贴边的卡片要"上圆下方"，做不到。
3. **内容视区和边框是两套数**：控件算内容矩形时自己写 `box.left + 12, box.top + 6`，
   和边框宽度、圆角毫无关系，改一处就错一处。

所以把它拆成纯数据 + 三个自由函数。

## 数据结构

| 类型 | 字段 | 说明 |
| --- | --- | --- |
| `BorderEdge` | `width` / `color` / `visible` | 一侧边框。`Draws()` = `visible && width > 0` |
| `CornerRadius` | `topLeft` / `topRight` / `bottomRight` / `bottomLeft` | 四角半径，按外框坐标 |
| `EdgeInsets` | `top` / `right` / `bottom` / `left` | 视区到**边框内侧**的间隔 |
| `SurfaceStyle` | `std::array<BorderEdge,4> edges` + `radius` + `padding` | 四边顺序见 `kBorderTop/Right/Bottom/Left` |

`SurfaceStyle` 上的辅助：

- `SurfaceStyle::Uniform(width, color, cornerRadius, EdgeInsets)` —— 四边同宽同色（等于旧外观）。
- `EdgesUniform()` —— 四边宽度/颜色/可见性全同，绘制可走一条圆角矩形的快路径。
- `Scaled(widthScale, alphaScale)` —— 焦点/悬停/按下调制时**在副本上**缩放宽度与透明度，
  不覆盖控件保存的静态外观，也不抹掉各边差异。
- `WithEdgeWidth(w)` —— 只改四边宽度。

## 三个自由函数

```cpp
// 内容视区 = 外框 - 该边"实际画出来的"边框宽度 - 该边 padding（四边各自算）
D2D1_RECT_F SurfaceViewport(const D2D1_RECT_F& bounds, const SurfaceStyle& style);

// 填充：四角半径一致时画圆角矩形（与旧外观逐像素一致），否则退化为矩形
void FillSurface(ID2D1DeviceContext*, const D2D1_RECT_F& bounds,
                 const SurfaceStyle&, ID2D1Brush*);

// 描边：四边一致 -> 一条圆角矩形描边；不一致 -> 逐边画线（各自宽度/颜色）
void DrawSurfaceBorder(ID2D1DeviceContext*, const D2D1_RECT_F& bounds,
                       const SurfaceStyle&, ID2D1SolidColorBrush*);

// 边框颜色跟随控件的颜色属性；**仅在四边一致时**生效（逐边定制过的颜色被固定，不被覆盖）
void SyncSurfaceColor(SurfaceStyle& style, D2D1_COLOR_F color);
```

`DrawSurfaceBorder` 内部会 `brush->SetColor()` 逐边改色，所以透明度必须**烘进样式**：

```cpp
DrawSurfaceBorder(context, bounds_,
    frame.Scaled(focused_ ? 1.8f : 1.0f, 0.58f + FocusProgress() * 0.42f),
    PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f));
```

（brush 用不透明，宽度与 alpha 都来自 `Scaled`。）

D2D 的 `RoundedRectangle` 不支持四角不同半径，所以"逐角"只影响
`DrawSurfaceBorder` 的快路径判定；`FillSurface` 在非一致时退化为直角矩形。
需要逐角填充时应当自己拼几何体，不要在这里加特例。

## 控件怎么接

```cpp
class Foo final : public UIComponent {
    SurfaceStyle surface_ = SurfaceStyle::Uniform(
        1.0f, D2D1::ColorF(0,0,0,0.12f), 12.0f, EdgeInsets{6, 14, 6, 14});
public:
    void SetSurfaceStyle(const SurfaceStyle& s) { surface_ = s; MarkContentChanged(); }
    [[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }

    void Render(ID2D1DeviceContext* context) override {
        SurfaceStyle frame = surface_;
        SyncSurfaceColor(frame, outlineColor_);       // 颜色属性改了要跟上
        FillSurface(context, bounds_, frame, PrepareSharedBrush(..., surfaceColor_, 1.0f));
        DrawSurfaceBorder(context, bounds_, frame.Scaled(1.0f, 0.85f), PrepareSharedBrush(..., outlineColor_, 1.0f));
        const D2D1_RECT_F inner = SurfaceViewport(bounds_, frame);   // 内容/文字矩形
        ...
    }
};
```

要点：

- 默认值必须等于迁移前的硬编码数字（圆角、边框宽度、内边距），否则外观就变了。
  唯一允许的差异是 `SurfaceViewport` 会把边框宽度也算进内缩（≤1px）。
- 真正不是"表面"的图元**保持硬编码**：滑杆 thumb、旋钮表盘/指针、进度条填充段、
  spinner 圆弧、勾选/单选指示器、Tabs 悬停 pill 与选中下划线、滚动条 thumb/track、
  表格行分隔线。它们没有四边/四角语义。
- 命中测试与子布局若依赖旧的常量内缩（例如 `ListBox` 的行栅格 `10/26/20`、
  `Table` 的 `10/6` 单元格沟槽），**不要**改成 `SurfaceViewport`：那是布局契约，
  不是表面外观。这类控件只把"绘制"迁进来，并新增 `ContentViewport()` 给外部使用。
- `Badge` 的圆角是 `height * 0.5`（药丸形），它在 `Render` 里每帧按高度算 `radius`，
  所以 `SetSurfaceStyle` 传入的 radius 对它无效（宽度/颜色/内边距仍然生效）。

## 迁移清单（一次性推平）

`button` / `checkbox` / `radio_button` / `switch_toggle` / `toggle_button` / `badge` /
`progress_bar` / `slider` / `combo_box`（闭合框）/ `list_box` / `tabs`（只留底边）/
`table` / `text_input` / `chip_strip` / `image_button` / `image_frame` /
`expandable_note` / `scroll_area` / `scroll_bar`。

`knob` / `spinner` / `separator` 没有矩形表面，整文件跳过（原因见上一条）。

## 描边居中 vs 内缩（`centerStroke`）

`DrawSurfaceBorder(context, bounds, style, brush, centerStroke = false)`

- `centerStroke = false`（默认）：描边**向内缩半个线宽**，整条边框落在框内。
  好处是边框不会超出 bounds（相邻控件不会互相压边）。
- `centerStroke = true`：描边**居中**在 bounds 上，等价于解耦前的
  `DrawRoundedRectangle(D2D1::RoundedRect(bounds, r, r), brush, width)`。

**输入框必须用居中**：它聚焦时线宽从 1.0 加粗到 1.8，内缩会把 1.8 整条塞进白底里，
圆角半径还会被 `radius - half` 削小，视觉上比原来"粗一圈"（用户实测反馈）。
居中描边与解耦前逐像素一致：路径就是 `bounds`、半径就是 `style.radius`、宽度就是
`edge.width`，没有半宽偏移。

以后迁移控件时：如果它在解耦前用 `DrawRoundedRectangle(box, r, r, brush, w)` 画边框，
就应该传 `centerStroke = true`；原来就画在 `bounds` 内缩位置（或本身是内嵌描边）的，
保持默认 `false`。
