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
- [ ] **框够不够高**：一行字 + 滚动条带子 + 上下内缩。算出来比一行字还矮，
      文字就会被裁（见第 6 节）。
- [ ] 新窗口壳（不是 demo 那个窗口过程）有没有把 `WM_KEYDOWN` 送进
      `UiHost::HandleKeyDown`？漏了就是"能打字、方向键全废"（见第 8 节）。
- [ ] 共用同一份 `IDWriteTextFormat` 时，修改它会不会影响其他控件？
      会的话必须复制。

---

## 5. 为什么 demo 曾经「看起来没问题」

demo 给输入框单独建了 `fieldFormat_` 并显式设了 `NEAR`
（`ui/core/host.hpp:1214`），所以四道防线一道都没被触发。
`ui_gallery` 把通用的 `bodyFormat_`（`CENTER`）直接传进去，问题立刻暴露。

**这正是要把它收进控件的原因**：正确性不能依赖调用者恰好传对了格式。

---

## 6. 高度不够时，滚动条带子会把文字吃掉

**症状**：搜索框里的文字下半截被切掉，一条横滚动条正压在字上，
看上去像"内容被遮盖"。加高到 demo 的尺寸就好了——于是更容易被当成"布局没给够"。

**根因**：单行输入框的内容矩形是「框内缩 6px」，出现横向滚动时再从底部
扣掉 `kSingleLineScrollGutter = 12px` 给滚动条让位。框只有 36px 高时，
内容区 24px 扣掉 12px 只剩 12px，而一行字要 21px——glyph 被外层的
`PushAxisAlignedClip(visual.content)` 裁掉，滚动条正好落在剩下的空间里。

**改法**：给滚动条让位**不能动文字的行高**。`SingleLineContentRect()` 先算出
"至少留 `EstimateLineHeight()`"，剩下的空间才给滚动条：

```cpp
const float available = content.bottom - content.top;
const float lineHeight = (std::max)(detail::kLineHeight, EstimateLineHeight());
content.bottom -= (std::clamp)(available - lineHeight, 0.0f, kSingleLineScrollGutter);
```

**顺带**：`ui_gallery` 的搜索框高度从 56 调到 64（label 18 + 一行字 + 滚动条带子），
和 demo 的单行输入框取同一个比例。控件侧有兜底，但别指望它把 40px 的框变好看。

## 7. 第 10 个颜色参数是「强调色」，不是柔和底色

`TextInput(surface, outline, text, muted, accent, multiline, onChanged)` 里
第 5 个颜色同时用于**选区高亮**和**滚动条滑块**（滚动条内部拿它当 accent）。

`ui_gallery` 当初传的是 `accentSoftColor_`（14% 透明度的那种柔和底色），
结果滚动条滑块几乎看不见，看着像"颜色不对全局"。传 `accentColor_` 就和
demo、和页面里其他控件一致了。

## 8. 打字能用、方向键没用：平台层漏了 WM_KEYDOWN

**症状**：输入框里能正常打字，但左右方向键不动光标、Home/End/Delete 全无反应。
demo 里一切正常。

**根因**：`WM_CHAR` 和 `WM_KEYDOWN` 走的是两条不同的路。
前者在宿主里直接进 `focused_->OnChar()`；后者要靠**窗口层**把
`WM_KEYDOWN` 翻译成 `KeyModifiers` 再调 `UiHost::HandleKeyDown()`。
`platform/ui_window.hpp`（画廊用的窗口壳）当初只做了 `ForwardToUi`，
而宿主的消息分发里没有 `WM_KEYDOWN` 分支——按键到宿主就断了。
demo 有自己的窗口过程、自己调 `HandleKeyDown`，所以没暴露。

**改法**：窗口壳的 `WM_KEYDOWN` 分支里补齐：

```cpp
if (msg == WM_KEYDOWN && State().host) {
    const fusion::ui::KeyModifiers modifiers{
        (GetKeyState(VK_CONTROL) & 0x8000) != 0,
        (GetKeyState(VK_SHIFT)   & 0x8000) != 0,
        (GetKeyState(VK_MENU)    & 0x8000) != 0 };
    State().host->HandleKeyDown(wParam, modifiers);
}
```

注意别顺手 `return 0`：IME/TSF 还要靠 `DefWindowProcW` 做默认处理（见第 9 条）。

**防回归**：画廊自检现在每页都用 `SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, 0)`
走真实窗口过程，断言焦点确实换了；焦点落在输入框上时还会再打三个字符、
按两次 `VK_LEFT`，断言 `TextCaret()` 正好减 2。失败会报
`reason=keys-not-dispatched`。

## 9. TSF 合成状态：从「进程级原子」搬进 TextInput

### 症状

两个输入框（或两个窗口）各自用中文输入法打字时，下划线会跑到另一个框里：
A 框正在拼 `nihao`，B 框的字符下面也冒出虚线下划线；A 框结束合成，B 框的
下划线才消失。单框单窗口复现不出来，所以这个残留挂了两轮都没人认领。

### 根因

合成状态被拆成了两半：

- 文本、选区早就是 pull 模型：`SimpleTextStore` 用 `textInput_->LockRead()` 拿快照；
- 合成状态却还是 push 模型：`SimpleTextStore` 在 `OnStartComposition` /
  `OnEndComposition` / `SetText` / `InsertTextAtSelection` 里写
  `fusion::ui::g_TextStoreComposition*` 三个**进程级** `std::atomic`，
  `TextInput::SyncFromSharedTextStore` 再把它们抄进 `tsfCompActive_/tsfCompStart_/
  tsfCompEnd_`，最后 `DrawImeUnderline` 读这三个成员画线。

进程级只有一个副本，后开始合成的窗口直接覆盖前一个窗口的区间——这就是串台。

### 改法

1. `CompositionUndoState` 加 `end`；`start` 由 `TsfCompositionStarted(start)` 写入，
   起点来自 `SimpleTextStore` 在 `LockRead()` 里取的**选区起点**，与
   `TsfReplaceRange` 首次写入记下的起点同源；
2. `TsfReplaceRange` 在合成中把 `end` 更新成 `newCaret`（TSF 每次都整段重写，
   所以「最后一次写入的 newEnd」就是合成终点）；`TsfCompositionEnded` 归零；
3. `DrawImeUnderline` 只认 `compositionUndo_`，不再看任何全局或同步字段；
4. `SimpleTextStore` 四处 `g_TextStoreComposition*` 写入全删（方法调用保留），
   `SyncFromSharedTextStore` 不再读全局，语义退化为「清 IMM32 状态 + 缓存失效」；
5. 删掉 `tsfCompActive_/tsfCompStart_/tsfCompEnd_/lastTsfComp*` 六个成员，
   三个全局原子先标 `[[deprecated]]`（让漏改的引用在编译期冒出来），确认 0 引用后
   连定义一起删除——现在 `grep g_TextStoreComposition` 在 `include/`、`src/` 里 0 命中。

下划线出现/消失的重绘没有额外加 `MarkContentChanged()`：`OnStartComposition` /
`OnEndComposition` 都调 `PostTextStoreSync()`，宿主收到 `kWmAppSyncTextStoreState`
后进 `SyncFromSharedTextStore`，那里本来就有 `MarkContentChanged()` + `MarkDirty()`。

### 顺手记下的两个坑

- `TsfCompositionStarted` 的起点必须取**选区起点**（`SelectionStart()`）而不是
  `Caret()`：合成一开始就会替换整个选区，用 caret 会让下划线从选区中间开始画。
- `TsfCompositionStarted` 故意不给参数默认值：给了默认值，漏改的调用点会静默编过，
  验收就变成看运气。

### 证据

- 自检入口：`FUSION_TSF_SELFTEST_LOG=<文件>`，`DefaultUiHost` 构建完场景立刻跑
  `TextInput::SelftestTsfCompositionState()`（没有 TSF 输入法的机器上
  `TextService::Store()` 是空的，`WM_APP+0x51/0x55` 那批探针消息进不到输入框）：
  ```
  tsf-selftest: composition lifecycle ok (start/end tracked, cancel keeps undo stack clean, two inputs isolated)
  ```
  三个场景：正常上屏（终点 0→5→2 随写入推进，结束时撤销栈只 +1，撤销一次回原文）、
  Esc 取消（`removed == inserted`，撤销栈深度不变）、两个 `TextInput` 同时合成互不影响。
- 反证：把 `TsfReplaceRange` 里 `compositionUndo_.end = ...` 那句注释掉，同一条自检立刻
  `[ASSERTION FAILED] 写入一段拼音后，合成终点必须等于写入后的 newEnd，否则下划线画不全
  at [text_input.hpp:246 ...]`——测试不是摆设。
- 回归：画廊自检 Debug `firstMs=1.27 peakMs=1.78 wallPeakMs=1.81 over=0`、
  Release `firstMs=1.11 peakMs=1.26 wallPeakMs=1.49 over=0`，两档都是
  `pages=17 navItems=17 failures=0`；`page-switch scroll reset before=36.0 after=0.0`。
- 作用域证据：`grep g_TextStoreComposition` 在 `include/`、`src/` 里 **0 命中**（连定义都删了），
  合成状态只剩 `TextInput::compositionUndo_` 这一个实例成员；删符号后 Debug/Release 双配置
  都能编过，等于反证没有任何漏网引用。

### 没有跟着动的

`textVersion_` 的九处递增点、`PublishSharedTextStoreText()` /
`PublishSharedTextStoreSelectionOnly()` 的调用点、`PostTextStoreSync()`、
IMM32 路径（`OnImeStart` / `OnImeComposition` / `OnImeEnd`）、
`compositionUndo_` 的撤销合并算法——一行没改。空实现的清理是后续任务。