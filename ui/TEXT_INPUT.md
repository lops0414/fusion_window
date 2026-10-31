# TextInput 格式契约与垂直对齐

`ui/components/text_input.hpp` 是 demo 和 `ui_gallery` 共用的控件。它的
caret、选区、placeholder、正文四者必须落在**同一个行框**上，否则视觉上
就是「光标和选区没垂直对齐文字」。

这份文档记录该不变式、它为什么会破，以及控件如何自己保证它——新增类似控件时照抄。

---

## 1. 一句话契约

**调用者传任何 `IDWriteTextFormat` 都可以，控件内部会复制一份并强制
`DWRITE_PARAGRAPH_ALIGNMENT_NEAR`。** 不需要为输入框专门准备格式。

```cpp
// 两者都正确，效果一致：
new TextInput(..., bodyFormat_, ...);    // 即使 bodyFormat_ 是 PARAGRAPH_ALIGNMENT_CENTER
new TextInput(..., fieldFormat_, ...);   // NEAR
```

---

## 2. 为什么必须顶部对齐

`caret` 和选区的位置来自 `IDWriteTextLayout::HitTestTextPosition` /
`HitTestTextRange`，它们返回的 `metric.top` 是**行顶**——**不受
`PARAGRAPH_ALIGNMENT` 影响**。

而 glyph 的实际绘制位置**受**段落对齐影响：

| 格式的段落对齐 | glyph 位置 | caret 位置 | 结果 |
|---|---|---|---|
| `NEAR` | 行框顶部 | 行框顶部 | 对齐 ✓ |
| `CENTER` | 被下推到行框中下部 | 仍在行框顶部 | **光标戳在文字上方** ✗ |

单行的排版窗口高度等于可视高度，所以作者一度认为「单行居中无害」，
只对多行强制了 `NEAR`：

```cpp
// 曾经的写法：单行漏掉了
if (cachedTextLayout_ && multiline_) {
    cachedTextLayout_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
}
```

**单行一样会被推歪**，因为段落对齐影响的是 glyph，不是 hit test。

---

## 3. 控件现在怎么保证

四道防线，缺一道都会在某个组合下露馅：

### 3.1 所有 glyph 都走 layout，layout 一律 NEAR（保姆式的关键）

控件里**没有任何一处**用 `DrawTextW` 直接画字：正文、placeholder、label
全部走 `DrawTextLayout`，而它们的 layout 都出自 `CreateLayout`，在源头统一
`SetParagraphAlignment(NEAR)`：

```cpp
if (cachedTextLayout_) {
    cachedTextLayout_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
}
```

因此调用者共享的那份 `IDWriteTextFormat` 是什么段落对齐都无所谓。

> **不要**改成「复制一份 format 再强制 NEAR」。试过：在构造函数里用
> `GetFontFamilyName / GetFontWeight / GetFontSize` 重建 `CreateTextFormat`，
> 编译通过、画廊截图逐像素相同，但 demo 自检直接卡死
> （`process-alive=false`、`typed=0`）。重建格式在构造期多了一次 DWrite
> 往返，失败时还会静默退回错误分支。用 layout 兜底既够用又无副作用。
>
> 另外 `IDWriteTextFormat` 的 getter 是**无参返回值**，不是 out 参数：
> `DWRITE_FONT_WEIGHT GetFontWeight()`。写成 `HRESULT GetFontWeight(&w)` 会报 C2660。

### 3.2 建 layout 后统一设 NEAR

`CreateLayout` 对**单行和多行**都设 `NEAR`，作为规范化之外的兜底
（`styleOverride_` 等路径可能走到不同分支）。

### 3.3 caret 用 `originY` 的行框

```cpp
const float caretTop = multiline_ ? y : origin.y;
const float caretHeight = multiline_ ? std::max(metrics.height, 18.0f) : detail::kLineHeight;
```

单行不再用 `HitTest` 报的字体行高（微软雅黑 13pt 约 21），而是用
`kLineHeight`（18）——与 `originY`、placeholder 完全一致。

### 3.4 选区用同一个行框

```cpp
const float rTop = multiline_ ? (origin.y + metric.top) : origin.y;
const float rBottom = rTop + (multiline_ ? metric.height : detail::kLineHeight);
```

### 3.5 placeholder 的居中公式与 `originY` 逐字一致

```cpp
// originY（单行）
textHeight = std::max(visual.metrics.height, detail::kLineHeight);
originY = content.top + floor((visibleHeight - textHeight) * 0.5f) - scrollY_;

// DrawPlaceholder 必须用同一组数
textHeight = std::max(visual.metrics.height, detail::kLineHeight);
top = content.top + floor((contentHeight - textHeight) * 0.5f);
```

历史上这里是 `kLineHeight + 2.0f`，与 `originY` 差一档，字体行高一旦偏离
`kLineHeight` 就会错开。

算好矩形之后，placeholder 也是用 `DrawTextLayout` 画进去（矩形高度恰好是
一个行框，`NEAR` 对齐后字形落在行框顶部），**不能用 `DrawTextW`**——那会直接
吃调用者 format 的段落对齐，提示文字比正文低半行。

---

## 4. 新增控件时的检查清单

写任何「自绘光标 / 选区 / 命中位置」的控件时：

- [ ] 文本格式的**段落对齐**是否会影响 glyph，而不影响你用来定位的 hit test？
      会的话，把绘字统一走 layout，并在建 layout 时强制 `NEAR`，不要让调用者负责。
- [ ] 有没有哪条绘制路径还在用 `DrawTextW`（直接吃 format）？它和 layout 路径
      的行框基准不同，必须一并换掉。
- [ ] 单行和多行是否走了**不同分支**？两个分支都要检查，别只修一个。
- [ ] placeholder / 提示文字 / 装饰线是否用**和正文相同**的定位公式？
      公式抄错一档（比如 `+2.0f`）就会在特定字体下露馅。
- [ ] 光标高度用 `kLineHeight` 还是字体行高？两者不等，选错会上下戳出文字。
- [ ] 共用同一份 `IDWriteTextFormat` 时，修改它会不会影响其他控件？
      会的话必须复制。

---

## 5. 为什么 demo 曾经「看起来没问题」

demo 给输入框单独建了 `fieldFormat_` 并显式设了 `NEAR`
（`ui/core/host.hpp:1214`），所以四道防线一道都没被触发。
`ui_gallery` 把通用的 `bodyFormat_`（`CENTER`）直接传进去，问题立刻暴露。

**这正是要把它收进控件的原因**：正确性不能依赖调用者恰好传对了格式。
