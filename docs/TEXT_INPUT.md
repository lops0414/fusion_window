# TextInput 格式契约与垂直对齐

`ui/components/inputs/text_input.hpp` 是 demo 和 `ui_gallery` 共用的控件。它的
caret、选区、placeholder、正文四者必须落在**同一个行框**上，否则视觉上
就是「光标和选区没垂直对齐文字」。

这份文档记录该不变式、它为什么会破，以及控件如何自己保证它——新增类似控件时照抄。

---

## 1. 一句话契约

**调用者传任何 `IDWriteTextFormat` 都可以：控件**不复制**这份格式，而是在建 layout 时
统一把段落对齐设成 `DWRITE_PARAGRAPH_ALIGNMENT_NEAR`。** 不需要为输入框专门准备格式
（为什么不复制见 §3.1：BYTE/FLOW 取向不对时文字会"半截在框外"）。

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
（创建在 `ui/core/host.hpp:2166`、设 `NEAR` 在 `:2171`），所以四道防线一道都没被触发。
历史情况：`ui_gallery` 当时把通用的 `bodyFormat_`（`CENTER`）直接传进去，问题立刻暴露；
现在 gallery 传的是自己的 `fieldFormat_`（`gallery_scene.hpp:324-326` 里设成 `NEAR`）。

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

## 7. 第 5 个颜色参数（全参第 10 个）是「强调色」，不是柔和底色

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
`platform/ui_window.hpp`（画廊用的窗口壳）当初只把 `WM_KEYDOWN` 原样入队
（白名单 `ShouldForwardToHost`），而宿主的消息分发里没有 `WM_KEYDOWN` 分支——
按键到宿主就断了。demo 有自己的窗口过程、自己调 `HandleKeyDown`，所以没暴露。

**改法**：不是"在窗口过程里直接调 `HandleKeyDown`"。窗口过程在 **UI 线程**，
`UiHost` 只能在**渲染线程**碰，所以分两步：

```cpp
// 1) UI 线程：取修饰键快照并打包成命令入队（GetKeyState 只能在这里取）
if (msg == WM_KEYDOWN) {
    auto& state = State();
    state.ctrlDown  = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    state.shiftDown = (GetKeyState(VK_SHIFT)   & 0x8000) != 0;
    state.altDown   = (GetKeyState(VK_MENU)    & 0x8000) != 0;
    PushCommand(FrameCommand::Win32Message(...));   // 见 ui_window.hpp 的 WM_KEYDOWN 分支
}
// 2) 渲染线程：DispatchCommand 里用快照组 KeyModifiers，再调 host->HandleKeyDown(...)
```

修饰键必须在 UI 线程取：渲染线程里 `GetKeyState` 恒为 0（线程输入队列不同），
这也是当初"TAB 能走、Ctrl+A 不生效"的第二层原因。

注意别顺手 `return 0`：IME/TSF 还要靠 `DefWindowProcW` 做默认处理（见第 9 条）。

**防回归**：画廊自检在**所有页面跑完之后**（不是每页）用一次
`SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, 1 | (扫描码 << 16))` 走真实窗口过程，
并配发 `WM_KEYUP`，断言焦点确实换了；焦点落在输入框上时还会再打三个字符、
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
后进 `SyncFromSharedTextStore`，那里本来就有 `MarkContentChanged()`（它自己置 `dirty_`；`MarkDirty()` 是宿主在 `host.hpp` 里另外补的，不在这个函数里）。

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
  at [text_input.hpp:250 ...]`——测试不是摆设。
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

## 10. caret 闪烁：靠"到点唤醒"，不靠每帧要帧

**症状**（修之前）：demo 的输入框聚焦后 caret 稳定翻转；画廊里同样聚焦一个
`TextInput`，caret 亮着不动，移动鼠标（产生脏区）才翻一下，鼠标一停又定住。

**根因**：闪烁是"到点做一次动作"，两次翻转之间 530ms 什么都不用画。旧实现只在
"翻转时刻已到"时让 `WantsFrameTick()` 为真，翻完立刻变假；渲染线程据此睡到
`HybridWait(INFINITE)`，下一帧只能等鼠标移动产生的脏区。demo 里被 Spinner /
ProgressBar 的持续要帧掩盖了。

**现在的时间参数**（`text_input.hpp`）：

| 事件 | 时长 | 说明 |
|---|---|---|
| 聚焦 / 每次打字重置 | 700ms | `ResetCaretBlink()`，caret 立即显示并重新计时 |
| 正常翻转间隔 | 530ms | `UpdateCaretBlink()` 里 `nextCaretBlinkToggle_ = now + 530ms` |
| 淡入 / 淡出 | 120ms（重置时 60ms） | `AnimateLinear(caretOpacityAnimation_, …)`，唯一走 UIAnimation 的部分 |

**驱动方式**：状态变化时把"下一次翻转的绝对时刻"登记给宿主，而不是让自己恒真：

```cpp
void PublishCaretDeadline() {
    if (!frameScheduler_) return;
    if (focused_) frameScheduler_->ScheduleFrameAt(this, nextCaretBlinkToggle_);
    else          frameScheduler_->CancelFrameAt(this);
}
```

调用点只有三处：`ResetCaretBlink()`（聚焦/打字）、`UpdateCaretBlink()` 翻转之后、
`OnFocus(false)` 失焦撤销。宿主侧是一张 `std::multimap<time_point, 组件*>`
（O(log n) 登记、O(1) 取最早），详见 `docs/FRAME_SCHEDULING.md` §4。

**为什么不能写成"聚焦就逐帧要帧"**：那样能闪，但整机在聚焦期间 60fps 空转
（实测 2s 空转 64 帧 vs 现在 18–28 帧），而且和别的动画挤在同一个帧预算里。
闪烁本质是"周期事件"，不是"连续动画"。

**自检**（`FUSION_GALLERY_SELFTEST=1`）：聚焦后什么都**不做**睡 2s，数渲染帧与翻转次数——
刻意不伪造输入，伪造输入会自己造脏区，正好把这个 bug 掩盖掉。

```
gallery: caret blink frames=27 toggles=3 framesOk=true togglesOk=true (2s idle)
gallery: caret blink schedule focused=1 afterBlur=0 ok=true
```

判据是 `toggles >= 3`（530ms 一翻，2s 至少 3 次）与调度表 `1 → 0`（失焦不残留）。

## 11. 滚动视区不得搬动 caret（对齐 VS Code）

**症状**：多行输入框里贴一段大文本（`artifacts/samples/候补圣女.txt` 前 6000 字就够），
用滚轮往下滚，文字在滚，caret 也跟着动：每滚一格先横着跳一段，两格之后被钉在视口
上沿，甚至叠在第一行文字的字头上（看起来像一根"贴着行首走"的假光标）。用户录像
`artifacts/records/WinUI 3 Gallery Dev · Fusion UI 2026-11-05 23-45-39.mp4` 拍到的就是它。
demo 的输入框有一模一样的现象——不是两处 bug，demo 和画廊用的是同一个
`ui/components/inputs/text_input.hpp`。

**根因**：`OnMouseWheel` 的多行分支在**没有选区**时，会按滚动锚点的位移把 caret
"平移"同样的字符数：

```cpp
// 旧代码（640794c 引入，本次删除）
const std::ptrdiff_t shift = static_cast<std::ptrdiff_t>(scrollAnchor_) - static_cast<std::ptrdiff_t>(before);
const size_t nextCaret = static_cast<size_t>((std::clamp)(shifted, 0, total));
caret_ = nextCaret;              // ← 光标被推着走
selectionAnchor_ = nextCaret;
```

它想解决的问题是真的（光标被留在可视区外，打字时视图猛跳回去），但位移量取的是
`scrollAnchor_` 的**字符差**，而 anchor 是 `AnchorForScrollOffset()` 按「字符 ↔ 像素」
估算出来的：一次滚轮 120 单位 ≈ 3 行，估算出的字符增量与 caret 真实应该移动的字符数
不是同源量，两个量一错位，caret 就被推着单向漂移，最后被 `LayoutCaret()` 夹到分片
起点，钉在视口上沿。

同一假设还有第二个出口：`ClampCaretToScrollAnchor()`——"点轨道 / 拖滚动条"时直接把
caret 设成 anchor，保证"看得见的内容就是打字落点"。它同样把 caret 当成视图的从属量。

第三个放大因素：`LayoutCaret()` 在 `caret_ < multilineLayoutOffset_` 时返回 0，
越界的光标会被当成"分片第 0 个字符"画出来——那根假光标于是正好落在第一行字头上，
而不是被裁掉。

**改法**：

1. `OnMouseWheel` 无选区时**只改** `scrollAnchor_`，`caret_` / `selectionAnchor_` 一个
   字段都不碰；有选区时保持 VS Code 语义：锚点不动、活动端贴到滚动方向的视口边缘
   （`ExtendSelectionToEdge`），选区只增不减。
2. 删掉 `ClampCaretToScrollAnchor()` 及两处调用（点轨道、拖滚动条）——滚动条只挪视图。
3. 新增 `CaretVisibleInLayout()`：caret 必须落在当前排版分片内，**并且**它的行框与
   内容矩形有交叠，才算"看得见"。`Render` 里 `DrawCaret` 与
   `CalculateAndPublishImeCaretImmediate` 都先过这一关；IME 那侧在不可见时发布空矩形，
   免得候选窗被夹到框的上边缘。
4. 打字仍然会把视图拉回光标（`MoveCaretInternal` → `ensureCaretVisible_` →
   `SyncScrollOffsets`），这是 VS Code 的行为，不是要修的 bug。
5. 单行输入框不动：它横向滚动本来就是靠 `MoveCaret(caret_ ± step)`，没有"视图与光标
   各自独立"这回事；拖拽出框的自动滚动（`AdvanceDragAutoScroll`）也不动，它本来就该
   延长选区。

**证据**（`FUSION_UI_TEST_DUMP` 探针，6000 字文本，滚轮 2 格；`屏上y = content.top -
scrollY + caretY`）：

| 时刻 | 修复前 caret | 修复前 屏上y | 修复后 caret | 修复后 屏上y |
|---|---|---|---|---|
| 粘贴完 | 6011 | 312.64 | 6011 | 312.64 |
| 滚 1 格 | **5886**（-125） | **260.00**（=content.top） | 6011（±0） | 326.04（+13.4） |
| 滚 2 格 | **5797**（-89） | **260.00**（钉死） | 6011（±0） | 392.08 → 超出 content.bottom(348)，不画 |

修好的那两行是关键：caret 的**字符偏移不动**、屏上位置**跟着文字一起平移**（Δ屏上y 与
ΔscrollY 严格相等），滚出可视区后就不画。修前则是字符偏移在变、屏上 y 钉在视口上沿。

- 帧对照图：`artifacts/frames_bug/ab/grid.png`（同一位移、同一时刻抽帧：上排坏版
  在第一行行首有一根假光标，下排修好版没有）。
- 录像：`artifacts/records/caret_scroll_buggy.mp4` 与 `caret_scroll_fixed.mp4`
  （同一个 `artifacts/tmp/record_scroll.ps1` 跑两遍，18s，脚本会打印探针末行）。
- 自检断言（Release 与 Debug 都过，失败会进 `failures` 让整轮非零退出）：

  ```
  gallery: wheel keeps caret before=1730 after=1730 paintedAfterScroll=false ok=true
  ```

  它造 60 行文本、聚焦、连滚 3 格，断言 `TextCaret()` 不变且
  `CaretVisibleInViewport()` 为假。这条断言的判据是"偏移没变"，不是以前那种
  "光标还在可视带里"——后者正是 bug 的产物。
- `artifacts/selftest/tests/NativeUi.Tests.ps1` 里拖滚动条那项的判据已从
  `caretInside` 改成 `caretStay=前->后`，否则它会把"光标跟着滚动条走"当成正确行为。

## 12. 逐行输入顶出视口却没有滚动条：显隐/量程不能按字符数估算

**症状**：多行输入框里一行一行敲（或一行一行粘）出新行，内容早就溢出——实测
`layoutH=280.67px` 对 `viewH=88px`——右侧却不出现滚动条；滚轮同样没反应。反过来，
一次性粘贴 6000 字却能看到滚动条。用户报的就是这个"打字不给条、粘贴给条"。

**根因**：滚动条**存不存在、量程多大**用的是字符数模型：

```cpp
const bool needsScroll = static_cast<float>(text_.size()) > VisibleCharsFor(viewH) + 1.0f;
state.maxScrollY = needsScroll ? 1.0f : 0.0f;   // 只是个标志位，不是像素距离
```

`VisibleCharsFor(viewH)` = `viewH / EstimateLineHeight() * EstimateCharsPerLine()`，即
**假设每行固定 `EstimateCharsPerLine()` 个字符**。逐行输入的空行文本字符数极少
（14 行只有 127 字），估算却认为"一屏放得下 ≈200 字"，于是 `needsScroll=false`。
雪上加霜的是 `OnMouseWheel` 的第一句就是 `if (!visual.showVerticalScroll) return false;`，
滚动条没了，滚轮跟着一起失效——用户看到的是"既没有条、也滚不动"。

同一个字符数模型还决定滑块的**长度与位置**（`contentExtent = 视口 × 总字数/一屏字数`、
`offset = 视口 × 锚点/一屏字数`）和拖拽映射（`AnchorForScrollOffset` 是它的反函数）。
所以只把 `needsScroll` 改对，滑块会变准吗？不会——滑块会把 127 字的文档算成"一屏多一点点"，
拇指几乎占满整条轨道，拖到底还差一大截。必须四处一起换量纲。

**改法**（`include/ui/components/inputs/text_input.hpp`）：

1. `ComputeVisualState` 多行分支改用**当前分片实测的像素密度**外推全文高度：

   ```cpp
   const float sliceChars = static_cast<float>((std::max)(size_t(1), state.renderText.size()));
   density = (state.metrics.height > 0.0f) ? (state.metrics.height / sliceChars) : 0.0f;
   contentHeight = density * static_cast<float>(text_.size());
   needsScroll = contentHeight > viewH + 0.5f;
   measuredPxPerChar_ = density;                       // 后面三处复用
   state.maxScrollY = needsScroll ? (std::max)(0.0f, contentHeight - viewH) : 0.0f;
   ```

   分片覆盖全文时它就是精确高度；被切片时是同一密度下的线性外推，仍随锚点连续变化，
   所以第 11 节之前的担心（"分片判断会让滚动条、滚轮在文档某些位置突然失效"）不会回来。
   滚动条出现/消失会缩窄内容宽度、改变行数，因此仍保留"发现状态翻转就按新宽度重排一次"的两遍循环。

2. `MakeVerticalScrollState(box, maxScrollY, offsetPx)` 与单行统一成像素量纲：
   `contentExtent = 视口高 + maxScrollY`、`offset = 锚点字符数 × measuredPxPerChar_`。
3. `AnchorForScrollOffset` 反解：`anchor = offsetPx / measuredPxPerChar_`（密度为 0 时退回旧估算，避免除零）。
4. `ScrollByLines` 换成 `charsPerPx = 1 / measuredPxPerChar_`，一屏字数与每行字数都从像素推。

**证据**（`FUSION_UI_TEST_DUMP` 探针；逐行输入用真实 Ctrl+V 一次一行，14 行）：

| 场景 | 修复前 | 修复后 |
|---|---|---|
| 14 行输入后 `layoutH / viewH` | 280.67 / 88 | 280.67 / 88 |
| `showV` / `maxScrollY` | **0 / 0** | **1 / 192.67** |
| 滚动条 track / thumb | `-10,10,-2,-10`（隐藏） | `1074,260,1082,348` / `1074,292.6,1082,324.9` |
| 滚轮往上 2 格后 `anchor` | 118（不动，被 `return false` 拒掉） | 102 → 51（`scrollY` 115.57） |
| 粘贴 6011 字 `showV` / `maxScrollY` | 1 / 1（只是个标志位） | 1 / 5649.49（真像素） |

- 截图对照：`artifacts/frames_scrollbar/ab_typed_scrollbar.png`（上：修复前，同样 14 行、
  右侧空无一物；下：修复后，滚动条出现，视图停在 caret 所在行）。
  单帧原图 `buggy2_A2_typed_14_lines.png` / `fixed4_A2_typed_14_lines.png`。
- demo 同样验证过（同一个 `TextInput`）：`artifacts/frames_scrollbar/demo_multiline_scrollbar.png`
  （上：初始 3 行不需要条；下：逐行输入 14 行后出现条并滚到 caret）。
- 自检断言（Release 与 Debug 都过）：

  ```
  gallery: typed overflow scrollbar chars=60 visible=true maxOffset=423.8 ok=true
  ```

  它造 30 行、每行一个汉字的文本（**字符数只有 60**，老的"每行固定字数"估算必然判放得下），
  断言 `VerticalScrollVisibleForTest()` 为真且 `VerticalScrollMaxOffsetForTest() > 0`。
  失败进 `failures` → `FAIL reason=typed-overflow-no-scrollbar`。
- R15 数字（同一轮自检）：Release `peakMs=1.86 wallPeakMs=2.06 over=0`，
  Debug `peakMs=2.20 wallPeakMs=2.16 over=0`，`failures=0`。

**取证时的两个坑（写脚本的同学别再踩）**：

1. `PrintWindow(hwnd, hdc, 2)` 抓 DComp 换链窗口会拿到**重定向表面**，实测比当前帧晚十几帧，
   截出来的图会"穿越"到几秒前；改用屏幕抓取（`ImageGrab.grab(bbox=窗口矩形)`，
   进程先 `SetProcessDpiAwareness(2)`）。
2. 用 `PostMessage(WM_CHAR)` 洪泛模拟打字时，窗口画面会落后十几帧不再更新（消息灌满了输入队列），
   截图看起来像"只打到第 4 行"。模拟"逐行输入"要么走真实消息队列（`keybd_event` + `Ctrl+V`），
   要么就别用截图做判据。另外 `keybd_event` 敲字母后用 `Enter` 会被输入法当合成提交吃掉，
   新行根本进不去——别拿它证明"输入无响应"。

## 多行输入的竖直滚动偏移（2026-11 修）

- **现象**：多行输入里连续打字/回车，文本整体被顶上去太多，文字下面出现整块空白
  （实测文档末尾 18.85px ≈ 1.1 行；光标在文档中部时 51.87px ≈ 3.1 行）。
- **根因**：`SyncScrollOffsets()` 里
  `maxScrollY = textMetrics.height + EstimateLineHeight() - visibleHeight`
  给文档末尾**多留了一整行**的可滚动空间；而 `scrollY_ = anchorY` 又把锚点行顶到
  视区顶端。两者叠加：既滚得过界（dump 里 `scrollY > maxScrollY`），底部还空一行。
- **改法**：`maxScrollY = max(0, textMetrics.height - visibleHeight)`。
  滚动上限就是"最后一行刚好贴住视区下沿"。
- **排版方向（R24）**：多行文本一律**自顶向下**——第一行行顶 = 内容视区 top。
  中途曾试过"内容贴底"（`content.top = content.bottom - 文本高度`），
  结果是文字上方堆出整块空白（截图实测顶端留白 56 DIP），已被否决并删除。
  那次"改完没效果"的真正原因是**二进制没重编**（只改了源码没重建），
  教训：改完先确认 `ui_gallery.exe` 的时间戳晚于头文件，再截图。
- **证据**：`artifacts/frames_ime/memo_gap_ab.png`（上=改前 下=改后）、
  `memo_gap_before.png` / `memo_gap_c1.png`。dump 读数：
  改前 `scrollY=244.545 > maxScrollY=225.695`、底部 gap=18.85px；
  改后 `scrollY=133.144 == maxScrollY=133.144`、底部 gap=0.00px、`caretVis=1`。
- **别踩**：不要为了"最小滚动"把锚点从"跟住光标"改成"只在滚轮时变"——
  多行分片窗口是按 `scrollAnchor_` 切片的，锚点不再跟光标时窗口停在文档开头，
  巨量文本下 caret 会被判成不在窗口内（`caretVis=0`，压测 L 阶段变红）。
  锚点继续跟光标，滚动过界由 `maxScrollY` 收口。
