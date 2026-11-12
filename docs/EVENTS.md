# 事件与订阅（对齐 Web DOM 的命名与语义）

> 命名、语义、参数顺序照 Web DOM Events 来；调用风格统一为
> `widget.OnXxx(handler)`（动作 → 括号，R29），任意线程订阅/退订（R27）。

## 1. 订阅形态

```cpp
ui::Connection c = btn.OnClick([&](const ui::MouseEvent& e) { ... });   // 句柄语义，析构不断开
ui::ScopedConnection s = btn.OnClick([](const ui::MouseEvent&) { ... }); // 作用域语义
btn.OnKeyDown([&](const ui::KeyEvent& e) { return e.key == 'S' && e.ctrl; });
```

- 回调**不持任何 GUI 锁**，默认在**触发事件的线程**执行（点击=输入线程、文本通知=TSF 线程）。
  需要"投到帧线程"就用 `ui::Post<E>(handle, args...)`，不许用户自己 `PostMessage`（R27）。
- 返回 `bool` 的事件 = 可消费（等价 Web 的 `preventDefault()`），返回 `true` 表示已处理、
  不再向上冒泡；其余事件返回 `void`。
- 事件对象按值传递，字段与 Web 对齐（`clientX/clientY`、`offsetX/offsetY`、`button`、`buttons`、
  `ctrlKey/shiftKey/altKey/metaKey`、`deltaX/deltaY/deltaMode`、`key`/`code`/`repeat`）。

## 2. 事件清单（第一阶段必须全有）

### 指针

| Web | 这里 | 参数 | 说明 |
| --- | --- | --- | --- |
| `click` | `OnClick` | `MouseEvent` | 左键单击（按下+抬起在同一控件） |
| `contextmenu` | `OnContextMenu` | `MouseEvent` → `bool` | 右键菜单；返回 `true` 表示自己处理（不弹系统菜单） |
| `dblclick` | `OnDoubleClick` | `MouseEvent` | 200~500ms 内两次左键（用系统 `GetDoubleClickTime`） |
| `pointerdown` / `pointerup` | `OnPointerDown` / `OnPointerUp` | `MouseEvent` | 含右键（`button` 区分） |
| `pointermove` | `OnPointerMove` | `MouseEvent` | 仅在控件内移动时派发 |
| `pointerover` | `OnPointerOver` | `MouseEvent` | 进入控件（含子控件冒泡语义） |
| `pointerout` | `OnPointerOut` | `MouseEvent` | 离开控件 |
| `pointerenter` | `OnPointerEnter` | `MouseEvent` | 进入本控件（不冒泡） |
| `pointerleave` | `OnPointerLeave` | `MouseEvent` | 离开本控件（不冒泡） |
| `mouseenter` / `mouseleave` | 同 `pointerenter/leave` 的别名 | `MouseEvent` | 与 Web 一致保留别名 |
| （属性）`hovered` | `hovered` 属性 | `bool` | 只读状态，等价 `:hover` |

### 焦点

| Web | 这里 | 参数 | 说明 |
| --- | --- | --- | --- |
| `focus` | `OnFocus` | `FocusEvent` | 获得焦点（不冒泡） |
| `blur` | `OnBlur` | `FocusEvent` | 失去焦点（不冒泡） |
| `focusin`/`focusout` | 别名（冒泡版） | `FocusEvent` | 需要冒泡时用 |
| （属性）`focused` | `focused` 属性 | `bool` | 只读 |

### 键盘

| Web | 这里 | 参数 | 说明 |
| --- | --- | --- | --- |
| `keydown` | `OnKeyDown` | `KeyEvent` → `bool` | `key`（字符/`"Enter"`/`"ArrowLeft"`…）、`code`（`"KeyA"`）、`repeat`、修饰键 |
| `keyup` | `OnKeyUp` | `KeyEvent` → `bool` | 同上 |
| `input` | `OnInput` | `TextEvent` | 文本值变化（含 IME 提交后），`data` 为本次插入的串 |
| `compositionstart/update/end` | `OnCompositionStart/Update/End` | `CompositionEvent` | IME 合成过程（`data` 为当前候选串） |

修饰键统一在事件里给 `ctrl/shift/alt/meta` 四个布尔，**不要**让用户自己查 `GetKeyState`。

### 滚轮
### 拖拽（本次新增，FreeCell 需要）

Web 上"拖动元素"有两套：HTML5 DnD（`dragstart/drag/dragend` + `DataTransfer`）与
Pointer Events + `setPointerCapture`。我们采用**后者**（更适合游戏/画布），
并把两个阶段性的语义暴露出来：

| Web | 这里 | 参数 | 说明 |
| --- | --- | --- | --- |
| `pointerdown` + `setPointerCapture` | `widget.CapturePointer()` / `CapturePointer(pointerId)` + `ReleasePointer(...)` | `pointerId` 可省（=当前指针） | 动作（方法，允许括号）；捕获后该指针的所有 move/up 都发给该控件 |
| （阈值后开始拖） | `OnDragStart` | `DragEvent` → `bool` | 按下后位移超过 4 DIP 才触发（可配置 `dragThreshold`），返回 `false` 取消本次拖拽；**越过阈值后本次按下不再触发 OnClick** |
| `drag` | `OnDrag` | `DragEvent` → `bool` | 拖拽中每个 move 一次，`delta` 为相对上一次的增量 |
| `dragend` | `OnDragEnd` | `DragEvent` | `cancelled=true` 表示被 `Esc`/捕获丢失/控件销毁终止 |
| `dragover`/`drop` | `OnDropTarget`（可选扩展） | `DragEvent` | 第一阶段只做"自己拖自己"，跨控件投放留到第二阶段 |

`DragEvent` 字段（与 PointerEvent 对齐）：`position/startPosition/delta`（`D2D1_POINT_2F`，客户端 DIP）、
`clientX/clientY`、`offsetX/offsetY`（相对本控件当前可视几何）、`startX/startY`（按下点）、
`deltaX/deltaY`（相对上一次）、`totalX/totalY`（相对起点）、`pointerId`、
`button`、`buttons`、`ctrlKey/shiftKey/altKey/metaKey`、`cancelled`、`captureLost`。

规则：

- 捕获期间即使指针移出控件，`OnDrag` 仍发给捕获者（这就是 FreeCell 拖牌能跟手的原因）；
- 捕获是**每指针**的：左键拖拽中右键按下不会打断（`button` 区分）；
- `ReleasePointer()` 或 `OnDragEnd` 后自动释放；控件销毁时自动释放并给一次
  `OnDragEnd{ cancelled=true }`。若捕获者在自己被销毁的同一帧里还要 `Remove` 自己，
  先 `ReleasePointer(pointerId)` 再投递 Remove：宿主在本次派发结束时先派发 cancelled 的
  OnDragEnd，再在帧边界销毁组件，不留悬垂 target；
- 拖拽不产生隐式重排：`OnDrag` 里改属性/位置只置脏，帧边界统一生效（R27）。

> **实现状态（v2 第 8 步 8a）**：`WidgetFacade` 已提供 `CapturePointer()/ReleasePointer()`、
> `OnDragStart/OnDrag/OnDragEnd`、`dragThreshold`、只读 `pointerCaptured`；
> 宿主 `UiHost` 用 3 个独立槽位（左/右/中，`pointerId = 1/2/3`）路由，槽位互不打断；
> `CapturePointer/ReleasePointer` 也带 `pointerId` 重载，捕获状态按指针独立。
> `DragEvent` 字段与上文一致；`pointerId` 明确写出，`offset` 用 `LocalPoint()` 逆变换后
> 相对组件 `bounds`（拖动中 translate/scale 动画仍跟手，R15）。
> 事件顺序：`WM_LBUTTONDOWN` → 阈值后 `OnDragStart` → 每次 move `OnDrag` →
> `WM_LBUTTONUP` 时 `OnDragEnd`（在 `OnPointerUp` 之前）；`Esc` 取消 = `OnDragEnd{cancelled=true}`。
> 验收：`src/ui_step8_test.cpp` + `tools/probes/step8_probe.ps1`（未超阈值=点击、超阈值=拖拽且不点击、
> 双指针独立、拖动中动画仍跟手、捕获者销毁 cancelled=1，全部数值 trace）。

### 富文本 run 命中与链接（v2 第 8 步 8c）

| 能力 | API | 说明 |
| --- | --- | --- |
| 命中 | `TextBlock.HitTestText(point)` → `TextHitResult{runIndex, charOffset}` | 客户端 DIP；`runIndex` 是 `styledRanges` 下标，-1 = 不在任何 run 内 |
| 区间矩形 | `TextBlock.RunRect(runIndex)` / `RunRect(start, length)` | 返回客户端坐标外接矩形（多行取并集），链接下划线/命中标记/选区都用它 |
| 链接 | `TextBlock.OnLinkClicked(cb(link, charOffset))` | `styledRanges` 里 `link` 非空的区间可点击；按 3 DIP 手抖容错 |

实现只做 `IDWriteTextLayout::HitTestPoint` / `HitTestTextRange` + 区间查表，**不复制正文**（R23）。
run 级颜色走 `IDWriteTextLayout::SetDrawingEffect(ID2D1Brush*)`（画完即清，避免缓存 layout 持有
已释放 brush）；`RunRect` 与渲染同帧同 `bounds`，滚动容器里也是客户端 DIP，下划线/命中区直接复用。



| Web | 这里 | 参数 | 说明 |
| --- | --- | --- | --- |
| `wheel` | `OnWheel` | `WheelEvent` → `bool` | `deltaX/deltaY/deltaMode`（`pixel`/`line`/`page`，与 Web 相同）、`clientX/clientY` |
| `scroll` | `OnScroll` | `ScrollEvent` | 容器滚动时派发（`scrollLeft/scrollTop` 属性同步） |

### 其它（第一阶段）

| Web | 这里 | 说明 |
| --- | --- | --- |
| `resize` | `OnResize` | 控件尺寸变化（`SizeEvent{ width, height }`） |
| `animationframe` | `OnFrame` | 每帧回调（等价 `requestAnimationFrame`，用于动画/Canvas 自绘） |
| `pointercancel` | `OnPointerCancel` | 捕获丢失（例如别人抢了鼠标） |

## 3. 冒泡与捕获

- 与 Web 一致：`pointerdown/up/move`、`wheel`、`keydown/up`、`contextmenu` 会**从目标向上冒泡**；
  `enter/leave`、`focus/blur` 不冒泡。
- 冒泡顺序：目标 → 父容器 → … → 根容器；任一层返回 `true` 即停止（等价 `stopPropagation`）。
- **不实现**捕获阶段与 `stopImmediatePropagation`（写进"明确不实现"，避免以后返工）。

## 4. 线程与生命周期（R27）

- 订阅/退订任意线程安全：订阅表是原子链表 + 世代号，`Connection::Disconnect()` 只做原子标记，
  节点延迟回收（在帧边界回收，绝不在回调里析构正在遍历的节点）。
- 控件销毁后，指向它的 `Connection` 自动失效（`Connected() == false`），再 `Disconnect()` 是 no-op。
- 回调里可以安全地：销毁别的控件、改属性、`Disconnect()` 自己（自毁安全，靠延迟回收）。
- 回调**不许**在持有 `textMutex_` 的情况下派发（现状 `TextInput::NotifyChanged` 是已知缺陷，
  移到锁外是第 5 步的必做项）。

## 5. 验收

1. 每个事件都要有可执行测试（发送真实/合成输入，断言回调被调用、参数正确、消费语义正确）；
2. `dblclick` 用 `GetDoubleClickTime()` 判窗口期；右键通过 `button == 2` 区分
   （`OnPointerDown` 也会收到右键，`OnContextMenu` 在其后触发）；
3. `OnWheel` 的 `deltaMode` 与 Web 一致（鼠标滚轮通常是 `line`，高精度触摸板是 `pixel`）；
4. 多线程压测：一个线程狂发事件、另一个线程改属性、渲染线程出帧，
   固定轮次不触发 `aver::verify` 且 `over=0`。