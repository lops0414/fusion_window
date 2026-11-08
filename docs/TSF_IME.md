# TSF / IME 候选框正常工作条件

自绘窗口里让中文输入法出候选框、能选字上屏，需要同时满足**一整套**条件。
缺任何一条，症状都是「能打字但没候选框」或「字母直通」——而且**全程不报任何错**，
`HRESULT` 全 `S_OK`，日志里也看不出异常。这份清单是从「demo 能打、画廊打不出」
的逐项对拍中总结出来的，按顺序照做即可。

参考实现：`platform/text_service.hpp`（TextStore 与 TSF 生命周期）、
`platform/ui_window.hpp`（消息层与焦点时序）。

---

## 0. 先记住这条：三个条件必须同时成立

| 条件 | 由谁提供 | 缺失表现 |
|---|---|---|
| 窗口持有 IMM32 上下文 | `ImmAssociateContextEx(hwnd, nullptr, IACE_DEFAULT)` | 字母直通，输入法完全不介入 |
| 窗口持有 TSF 文档焦点 | `ITfThreadMgr::SetFocus(docMgr)` | 无组合、无候选窗 |
| TextStore 能回答光标屏幕坐标 | `ITextStoreACP::GetTextExt` | 有组合串，但候选窗位置错乱或不显示 |

**最容易漏、也最难查的是第一条。** 它缺失时 TSF 侧看起来完全正常
（`ImmGetOpenStatus` 为真、`ImmGetConversionStatus` 是中文模式、`GetTextExt`
返回合理坐标），但输入法就是不进入组合——因为它拿不到完整的 IMM32 上下文。

---

## 1. 进程与窗口创建

```cpp
// 1) 线程必须是 STA，否则 TSF 接口全部拿不到
CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

// 2) 创建窗口、ShowWindow / UpdateWindow 之后
platform::InitTextService(hwnd);   // 内部：detail::TextService::Instance().Init(hwnd)
platform::AttachTextServiceHost(/* host 提供 ImeCaret() 的读取口 */);

// 3) 退出前配对释放
platform::ShutDownTextService();
CoUninitialize();
```

第 2 步在 `manageTextService=true` 时由窗口层替你做（`ui_window.hpp:1121`）；
第 1 步它**不做**——宿主线程没初始化 COM 时 `Init` 会失败并打出
`ime ready=false err=0x800401F0`（`CO_E_NOTINITIALIZED`），这条诊断就是为抓它。

`TextService::Init(hwnd)`（`text_service.hpp:617`）内部要做完这几步，顺序固定：

```cpp
CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&threadMgr_));
threadMgr_->Activate(&clientId_);
threadMgr_->CreateDocumentMgr(&docMgr_);
textStore_.Attach(new SimpleTextStore(hwnd));   // 传 ITextStoreACP 作为 punk
docMgr_->CreateContext(clientId_, 0, static_cast<ITextStoreACP*>(textStore_.Get()),
                       &context_, &editCookie_);   // ← 出参是编辑 cookie
docMgr_->Push(context_.Get());   // 少这一句：GetText/GetSelection/GetTextExt 不会被调
// 订阅组合 sink —— 不订阅时 OnStartComposition 永远不会被调用
if (SUCCEEDED(context_->QueryInterface(IID_PPV_ARGS(&source)))) {
    source->AdviseSink(IID_ITfContextOwnerCompositionSink,
                       static_cast<ITfContextOwnerCompositionSink*>(textStore_.Get()),
                       &compositionCookie_);   // ← 这是组合 cookie，两个 cookie 别混用
}
threadMgr_->AssociateFocus(hwnd, docMgr_.Get(), &prev);
```

**状态收进单例，不要文件作用域全局量。** 现在所有 TSF 状态都是
`detail::TextService` 的成员（`threadMgr_` / `clientId_` / `docMgr_` / `context_` /
`editCookie_` / `compositionCookie_` / `textStore_`，见 `text_service.hpp:296-313`），
单例是函数内 `static TextService service;`（`:249-252`）。

历史坑：头文件库若用普通 `static` 全局量，每个翻译单元各有一份，
`Init` 设的那份和 `BindTextInput` 读的那份不是同一个对象，症状是
`ime ready=false`、`BindTextInput` 收到 `ti=0x0`。收进单例后这类"每 TU 一份"
的问题从结构上消失了——`inline` 变量是当年的修法，现在是更好的修法。

---

## 2. 焦点进入文本控件时（顺序不能变）

这是整条链路最关键的一段。宿主在「某个 `TextInput` 拿到焦点」的回调里，
必须按下面顺序执行三步：

```cpp
// 1) 恢复 IMM32 上下文。输入法靠它才肯接管键盘。
ImmAssociateContextEx(hwnd, nullptr, IACE_DEFAULT);

// 2) 建立 TSF 文档焦点。GetText / GetSelection / GetTextExt 都挂在文档焦点上。
// 实际是 TextService::RequestFocus()（text_service.hpp:700 附近），内部：
if (threadMgr_ && docMgr_) {
    threadMgr_->SetFocus(docMgr_.Get());   // 文档焦点：GetText/GetSelection/GetTextExt 都挂在它上面
}

// 3) 告诉输入法「选区与光标布局已就绪」，它据此决定候选窗位置。
NotifyTextServiceSelectionChanged();
NotifyTextServiceLayoutChanged();
```

要点：

- **三步都要有，顺序不能换。** 先关联上下文再设文档焦点，最后才发通知。
- **不要**把 `ImmAssociateContextEx` 放进 `WM_SETFOCUS`。那样每次窗口焦点变化都会重建
  上下文，时机与「用户点进输入框」对不上。它属于**文本控件聚焦**这一步，不属于窗口聚焦。
- **不要**因为「担心把中文模式重置成英文」就删掉它。实测 `ImmAssociateContextEx`
  不会重置打开状态；缺了它输入法才真的不工作。判断依据要看
  `ImmGetOpenStatus` / `ImmGetConversionStatus` 的实际返回值，不要凭直觉。
- 同时需要把当前 `TextInput` 绑到 TextStore：`BindTextInput(ti)`，并在 `ti` 为空时解绑。
  **解绑时绝对不要触碰旧指针**——`TextInput` 在切页时已析构，那是悬垂访问，会直接破坏堆。

---

## 3. 消息层：哪些必须转发，哪些必须别吞

```cpp
// 按键与 IME 消息：先给宿主，再交回系统，绝不能 return 0
case WM_CHAR:
case WM_KEYDOWN:
case WM_KEYUP:
case WM_IME_STARTCOMPOSITION:
case WM_IME_COMPOSITION:
case WM_IME_ENDCOMPOSITION:
case WM_IME_NOTIFY:
    if (ShouldForwardToHost(msg)) {   // ui_window.hpp 的白名单
        PushCommand(FrameCommand{FrameCommand::Kind::Win32Message, hwnd, msg, wParam, lParam});
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
```

- **`WM_IME_SETCONTEXT` 单独处理**，保留系统的组合窗与候选窗：

```cpp
case WM_IME_SETCONTEXT:
    lParam &= ~ISC_SHOWUICOMPOSITIONWINDOW;   // 自绘组合串，不要系统组合窗
    lParam |= ISC_SHOWUIALLCANDIDATEWINDOW;   // 但候选窗必须让系统画
    return DefWindowProcW(hwnd, msg, wParam, lParam);
```

- **`WM_APP + 0x4C`（`kWmAppSyncTextStoreState`）必须转发。** TextStore 写完文本后
  靠这条消息通知宿主同步；漏了它，输入法写进存储的内容永远到不了输入框。

- **不要在 `WM_CHAR` 里把字母吃掉。** 输入框内部常有一个
  `ShouldDeferCharToIme()` 之类的判断：当 TextStore 处于活动状态时必须返回 `false`
  （即不拦截），否则 `WM_CHAR` 被输入框自己消费，输入法拿不到键入，
  组合根本不会开始。

- **`TranslateMessage` 必须有。** 缺了它 IME 的消息转换不执行，输入法等于不存在。

---

## 4. 光标与候选窗：系统插入符 + 事件驱动定位

自绘光标不会产生系统插入符，而 IMM32 定位候选窗**正是以系统插入符为基准**。
所以只在 caret 矩形**变化**时（`PublishCaret` 比对 `lastCaretX_/lastCaretY_/lastCaretHeight_`，变了才 `PostMessage(kSyncCaretMessage)`；不是每帧都发）：

```cpp
// 建一次即可，高度变化时重建
if (!caretCreated || caretHeight != h) {
    DestroyCaret();
    if (CreateCaret(hwnd, nullptr, 1, h)) {
        ShowCaret(hwnd);
        HideCaret(hwnd);
        caretCreated = true;
        caretHeight = h;
    }
}
if (caretCreated) {
    SetCaretPos(caret.clientX, caret.clientY);
}
```

候选窗位置用 `ImmSetCandidateWindow` 锚到光标下方，**但只能在插入符真正移动时调一次**：

```cpp
static int lastX = -1, lastY = -1, lastH = -1;
if (caret.clientX == lastX && caret.clientY == lastY && caret.lineHeight == lastH) {
    return;   // 没动就不调
}
lastX = caret.clientX; lastY = caret.clientY; lastH = caret.lineHeight;

if (HIMC himc = ImmGetContext(hwnd)) {
    CANDIDATEFORM form{};
    form.dwIndex = 0;
    form.dwStyle = CFS_CANDIDATEPOS;
    form.ptCurrentPos.x = caret.clientX;
    form.ptCurrentPos.y = caret.clientY + h + 4;
    ImmSetCandidateWindow(himc, &form);
    ImmReleaseContext(hwnd, himc);
}
```

**每帧调用 `ImmSetCandidateWindow` 会把候选窗不停重置，候选框根本显示不出来。**
这个错误很隐蔽：它还会触发 `IMN_SETCANDIDATEPOS` 回调，让日志看起来像
「输入法正在组合」，实际是自己造出来的假信号。

---

## 5. `SimpleTextStore` 必须实现什么

```cpp
class SimpleTextStore final : public ITextStoreACP, public ITfContextOwnerCompositionSink
```

- `QueryInterface` 必须能返回 `IID_ITextStoreACP`、`IID_IUnknown`、
  `IID_ITfContextOwnerCompositionSink`。第三个缺失时输入法不组合。
- `OnStartComposition` 里把 `*pfOk` 置 **`TRUE`**，并记录合成起点；
  `OnEndComposition` 里把整段合成为一条撤销记录。
- 所有读写方法都要以 `locked_` 为准（文档锁只在
  `RequestLock → sink_->OnLockGranted` 期间持有），未持锁时返回 `TS_E_NOLOCK`。
- `GetTextExt` 返回光标的**屏幕**坐标。注意分工：换算不在 `GetTextExt` 里做——
  它只把 `caretProvider_` 已经算好的 `screenX/screenY` 原样返回（`text_service.hpp:535-555`）；
  "逻辑坐标 × `dpiScale` + `ClientToScreen`"发生在发布侧
  `TextInput::CalculateAndPublishImeCaretImmediate()`（`text_input.hpp:1140-1146`）。
  返回 DIP 或漏乘缩放比会让候选窗贴错位置。
- `GetSelection` / `GetText` / `SetText` / `InsertTextAtSelection` 都要实现，
  输入法在不同阶段会分别调用它们。
- **宿主自己改的文本必须补 `OnTextChange`**。输入法只在 TSF 自己写文本时"自动知道"，
  宿主走 `TextInput::ReplaceRange` / 退格 / 撤销改的它一概不知，影子副本会漂移，
  合成会被挂起（见第 10 节）。补通知只能在**锁之外**做：文档写明
  `ITextStoreACPSink::OnTextChange` 不能在别的 `ITextStoreACP` 方法里调用，
  否则返回 `TS_E_NOLOCK`；塞进 `RequestLock` 里回推会让 TSF 直接 fail-fast。

---

## 6. 排查手册

开一个日志开关（例如环境变量 `FUSION_TSF_LOG`），把这些点记下来：

| 记录点 | 期望 | 说明 |
|---|---|---|
| `ime ready=` / `initError_` | `true` / `0x0` | `Init` 自己不写日志，别在 TSF 日志里找"步骤 HRESULT"；只有失败才有 `ime ready=false err=…` |
| `BindTextInput ti=<非 0>` | 拿到指针 | `ti=0x0` 说明绑定链路断了 |
| 聚焦后 `ImmGetOpenStatus` | `1` | `0` 表示输入法在本窗口是关的 |
| 聚焦后 `ImmGetConversionStatus` | 含 `IME_CMODE_NATIVE` | 纯 `ALPHANUMERIC` 是英文模式 |
| `WM_IME_SETCONTEXT wParam` | `1` | `0` 表示没拿到 IME 焦点；**这一条只有 demo 的 IME trace（`AppendImeTrace`）能看，`FUSION_TSF_LOG` 不记 IME 消息** |
| 首次按键后 `WM_IME_STARTCOMPOSITION` | 出现 | 不出现 = 输入法没开始组合 |
| `RequestLock` flags | 出现含写位的值（如 `0x6`） | 只有 `0x2` 说明输入法没打算编辑 |
| `GetText` | 被调用 | 从不调用通常意味着组合没起来 |

**日志里出现某条消息，不代表它是输入法发的。** 例如 `IMN_SETCANDIDATEPOS`
也可能由你自己调用 `ImmSetCandidateWindow` 触发。判断「输入法是否在组合」，
只认 `WM_IME_STARTCOMPOSITION` 和 `GetText` 这类它主动发起的调用。

---

## 7. 踩过的坑（附成因）

| 症状 | 成因 | 修法 |
|---|---|---|
| 完全无 TSF，`ime ready=false` | 漏 `CoInitializeEx`，或全局量是每 TU 一份 | 补 STA；全局量改 `inline` |
| `BindTextInput ti=0x0` | 聚焦回调只存在于 demo 入口，窗口层没装 | 装到窗口层 |
| 字母直通、没候选框 | 缺 `ImmAssociateContextEx` | 在文本控件聚焦回调里补，位置见第 2 节 |
| 有组合、候选框不出现 | 每帧 `ImmSetCandidateWindow` 反复重置 | 按 caret 去重 |
| 输入法写进去但输入框不显示 | 漏转发 `WM_APP + 0x4C` | 加 case 转发 |
| 打不了中文且 `imeFocus=false` | 日志用文本流 + `fputs` 触发 CRT 断言，进程已死 | 改成函数内静态 `std::ofstream`（`binary | app`）+ `utils::console` 异步投递（R16 禁止 `fwrite`） |
| 切页后崩溃 / 自检大面积失败 | 解绑时访问了已析构的旧 `TextInput*` | 只清指针，不碰旧对象 |
| 自动化测不出中文 | 注入键带 `LLKHF_INJECTED`，**部分**输入法/版本会直接忽略；`SendInput` 带扫描码在本机连字符都进不去 | 本机实测 `keybd_event(vk, scan, …)` 能触发微软拼音合成，可用来复现/录屏；换机器不保证，真机手打仍是最终判据 |

---

## 8. 验证方式

**自动化能覆盖的**：字母输入、光标位置、`GetTextExt` 坐标、自检断言
（`FUSION_GALLERY_SELFTEST=1`，17 页 `failures=0`）。

**中文组合与候选框**：本机（Win11 22621 + 微软拼音）实测 `keybd_event` 注入
可以被输入法接受，因此「回车后连打 nihao」能自动跑通并录屏；
但这条不可移植（有的输入法按设计丢弃注入事件），最终仍要真机手打一次。
截图要用**全屏**（`ImageGrab(all_screens=True)` / `CopyFromScreen`）；
候选框是独立的系统窗口，`PrintWindow` 只截应用客户区，截不到它。

## 9. 已知限制：多窗口接入（与本次修掉的「状态串台」是两件事）

两个问题容易被混为一谈，性质完全不同。先说清楚各自的载体：

- **合成状态**：`TextInput::compositionUndo_`（`tsfComposing` / `start` / `end`），一个输入框一份；
  原先那组进程级原子 `g_TextStoreComposition{Active,Start,End}` 已删除，
  `grep g_TextStoreComposition` 在 `include/`、`src/` 里 **0 命中**；
- **TSF 通道**：`TextService` 单例 + 一份 `textStore_` + 一个 `associatedHwnd_`，仍是进程级。

| 问题 | 性质 | 现状 |
|---|---|---|
| 窗口 A 的合成状态覆盖窗口 B | 状态污染：隐蔽、难查 | **已修**：合成状态是 `TextInput::compositionUndo_`，一个输入框一份 |
| 第二个窗口收不到 TSF 消息（打不了中文） | 功能缺失：明确、可观测 | 仍存在：`TextService::Init` 早退，只接入第一个 HWND |

### 9.1 当前实现为什么是「一个进程一套」

三处叠加，都在 `include/platform/text_service.hpp`：

1. `TextService::Instance()` 是函数内静态单例——不管多少窗口只有一份；
2. `Init(hwnd)` 开头 `if (threadMgr_) return true;`——第二个窗口直接早退，
   不会建自己的 `docMgr` / `context_` / `textStore_`；
3. `associatedHwnd_` 是单个 `HWND`，`AssociateFocus` 只对第一个窗口调用，
   `Shutdown()` 也只解绑这一个。

所以第二个窗口的表现是「输入法没反应」，而不是「把第一个窗口的状态改坏」。

### 9.2 这是实现收缩，不是 TSF 的架构约束

TSF 原生模型是**线程级**的：

```
ITfThreadMgr        每线程一个（CoCreateInstance(CLSID_TF_ThreadMgr) + Activate 绑当前线程）
  └─ ITfDocumentMgr   一个线程可以有多个
       └─ ITfContext    一个 docMgr 可以 push 多个
            └─ ITextStoreACP   每个 context 一个
```

`AssociateFocus(hwnd, docMgr)` 是 **HWND ↔ DocumentMgr** 的关联。因此平台支持：

- 同线程多窗口：一个 `ITfThreadMgr` + 多个 `ITfDocumentMgr`，各自 `AssociateFocus`；
- 多线程多窗口：每个 UI 线程各一个 `ITfThreadMgr`。

跨线程复用同一个 `ITfThreadMgr` 是未定义行为——这是唯一绕不开的硬约束。

### 9.3 真要支持多窗口，是两级改造

1. `Instance()` 从进程单例改成 `thread_local`（`ITfThreadMgr` 绑线程）；
2. `TextService` 内部从单槽改成 `std::unordered_map<HWND, WindowSlot>`，
   `Init` / `Shutdown` 按 HWND 管理，`AssociateFocus` 每窗口各调一次。

量级差别不在代码行数，在失败模式变多：窗口销毁时 TSF 回调还在路上、
`Deactivate` 的顺序、map 的锁竞争、`Shutdown` 与 `AssociateFocus` 的交叉。

### 9.4 「两个窗口同时用输入法」本身是伪需求

Windows 键盘焦点全局唯一，同一时刻只有一个窗口收键盘输入。真实需求是
「两个窗口都能用，切换时状态正确（不串台、不丢字、候选窗位置对）」：
状态这一半本次已经解决，剩下的是「第二个窗口还没接入 TSF」。

### 9.5 这段结论放在哪

- 本文档是这段判断的**唯一出处**。`include/platform/text_service.hpp` 文件头只留两行指针
  （「多窗口接入的已知限制 …… 见 docs/TSF_IME.md §9」），不再重复正文——
  代码注释写「为什么」，架构性结论归文档，避免两处各写一半、以后只改一处。
- 合成状态实例化的改法与证据：`docs/TEXT_INPUT.md` §9。

---

## 10. 踩坑：回车换行之后头一两键没有合成串（宿主侧编辑必须补通知）

### 症状

多行输入框里 `End` → 回车换行 → 敲拼音：头一两键**候选窗照弹，但合成串一个字都不出现**；
再敲一两键又恢复正常。英文直通不受影响，单行输入框也很难碰到（没有"宿主插换行"这个动作）。
demo 与画廊表现一致（同一个 `TextInput`）。

录屏对照：`artifacts/frames_ime/demo_ab.mp4`、`artifacts/frames_ime/gallery_ab.mp4`
（左半 = 修复前，右半 = 修复后，同一台机器、同一种注入键）；抽帧：
`demo_before.png` / `demo_after.png` / `gallery_before.png` / `gallery_after.png`（同目录）。

- demo：修复前第四行什么都不出现；修复后是 `ni'hao` + 候选窗「1 你好 2 你号 …」。
- 画廊：修复前只剩 `hao`（前面两键丢了），候选也是按 `hao` 出的；修复后是 `ni'hao`。

### 根因

回车换行是**宿主自己**插的（`host.hpp` 的 `WM_CHAR` → `TextInput::OnChar` →
`InsertText(L"\n")` → `ReplaceRange`），整条路不经过 TSF。而 TSF 文本存储原先只在
`SetText` / `InsertTextAtSelection`（都是输入法自己写）之后 `NotifyTextChange`，
宿主侧二十多个改文本的地方一个通知都没发。

输入法（微软拼音）自己维护一份文档影子副本：它按旧副本认为"光标在 76"，
开合成时发现存储里已经是 77，就**先把这次合成挂起等通知**；通知永远不来，
这一键就白按了。下一键它先把上一个合成 `OnEndComposition` 掉再重来，
于是看起来像"头一两键丢、之后又正常"。

轨迹证据（`artifacts/frames_ime/tsf_trace_before.txt`）：`OnStartComposition acp=77 len=77`
之后只有 `GetTextExt` 和一串空的 `RequestLock 0x6` / `OnLockGranted`，
最后 `OnEndComposition len=77`——**一次 `SetText` 都没有**。

同一个"不通知"还会带来两个副作用，一并记在这里：

- `ITextStoreACPSink::OnTextChange` 的文档明确要求"调用时应用必须能够授予文档锁"，
  并且**不能在另一个 `ITextStoreACP` 方法里**调用（那样返回 `TS_E_NOLOCK`）。
  所以补通知只能在锁外做。把补通知塞进 `RequestLock` 里回推 sink，本机实测
  会让 `textinputframework.dll` 直接 fail-fast：异常码 `0x675`，
  转储在 `%LOCALAPPDATA%\CrashDumps\fusion_window.exe.<pid>.dmp`（本次踩到过一次）。
- 通知区间如果按"多次宿主编辑合并后的范围"报，端点可能比 TSF 记的长度还大；
  整篇长度制永远合法，代价只是输入法多读一遍文本（实测它随后就 `GetText 0..-1`）。

### 改法

1. `TextInput` 记录宿主侧改动：`MarkHostTextEdit(start, oldEnd, newEnd)`，覆盖
   `ReplaceRange`、退格、Delete、删选区、`Undo` / `Redo`、`TsfSetState`（整体赋值）；
   `ConsumeTextStoreEdit()` 取走并清空。TSF 自己的写入（`TsfReplaceRange`）**不记**，
   否则等于把输入法的编辑原样回声给它自己，合成会反复重启。
2. 平台层在**每条消息派发之后**补通知：`ui_window.hpp` 的 `DispatchCommand` 末尾 →
   `SimpleTextStore::SyncHostEditsToSink()`。放这里的三个理由：此刻没有任何锁
   （既不在 TSF 会话里，也没握文本锁）；比下一次按键早，这才是"头一两键"能救回来的关键；
   所有宿主编辑都从这条派发路过。
3. 通知一律报整篇：`OnTextChange{0, 上次已知长度, 当前长度}`，并把"已同步长度"
   在 `SetText` / `InsertTextAtSelection`（输入法自己写）之后同步更新，避免回声。
4. 输入法自己 `SetSelection` 之后把"已同步选区"记下来，否则下一次派发会把
   它的选区原样回声回去（输入法可能当成"外部改了选区"而重启合成）。

### 证据

- 修复后轨迹（`artifacts/frames_ime/tsf_trace_after.txt`）：
  `host-edit OnTextChange 0-76-77` → `OnTextChange delivered (locked=0)` →
  `GetSelection 77/77` → `OnStartComposition acp=77` → `SetText start=77 end=77 len=1`
  → `OnUpdateComposition len=78`。
- 连打回归（`End → Enter → n i h a o`，3 轮 × 每次 5 键）：
  `N=1 I=1 H=1 A=1 O=1`，文本 77 → 83，逐键都真的写进了合成串。
- 压力：6 次冷启动 × 10 轮（每轮回车 + 5 键合成 + `Esc` + 退格 + `Ctrl+Z`），
  无崩溃、`Application` 日志无新的 APPCRASH。
- 画廊自检新增断言（功能项走 `failures` 计数）：
  `gallery: host edit notify start=0 oldEnd=60 newEnd=2 onceOnly=true ok=true`。
  `TextInput::SelftestTsfCompositionState()` 里也补了同样两条不变量
  （宿主编辑必须留下记录、TSF 自己的写入不许留下记录，走 `aver::verify`）。
- 帧预算未被这条改动影响（同一轮自检，预算 3.00ms）：
  Release `firstMs=0.46 peakMs=1.16 wallPeakMs=1.45 over=0`，
  Debug `firstMs=1.19 peakMs=1.87 wallPeakMs=2.08 over=0`；
  两套 17 页 `failures=0`。

### 是回归还是老 bug

**老 bug。** `git log --all -S 'NotifyTextChange'` 只在 TSF 文本存储落地的几次提交里出现，
调用点从 `f3c8c8d`（2026-10-31 抽出 `platform/text_service.hpp`）到今天一直只有
`SetText` / `InsertTextAtSelection` 两处；宿主侧补通知的代码在历史上**从未存在过**
（`git log --all -S 'SyncHostEditsToSink'`、`-S 'MarkHostTextEdit'` 均 0 条）。
换句话说：只要用单行输入框、不打回车，就一直碰不到它；多行输入框一按回车就必踩。

---

## 11. 输入链路 v2：锁协议 + 已知状态（对标 Chromium，附子代理对抗评审结论）

### 症状

多行输入框里连续退格/反复编辑：**输入链路停摆**——窗口还活着（ProgressBar 还在跑、`Dirty redraws` 还在涨），
但宿主再也收不到按键；用户录屏（`WinUI 3 Gallery Dev · Fusion UI 2026-11-07 13-18-14.mp4`）里
「第二行」删到「第」之后画面静止 2.5s。工程内同样可复现：同一脚本 8 次冷启动里 4 次只生效 3–4 次退格就停。

### 根因（两条硬 bug + 一条被放大的设计问题）

1. **写位判定错**。`TS_LF_READWRITE == 0x6`、`TS_LF_READ == 0x2`，而代码用 `flags & TS_LF_READWRITE` 判写位
   （`0x2 & 0x6` 非零）→ 输入法的**纯读**会话被当成写会话：既把 `0x6` 传给 `OnLockGranted`（多给了写权限），
   又在"绝不该改文档"的只读会话里执行宿主编辑落地。
2. **"TSF 已知长度"被写成了实时长度**。`SetText` / `InsertTextAtSelection` 原先在改完后
   `lastSyncedLength_ = TextLength()`；此刻的实时长度可能已经含一笔**还没上报**的宿主编辑，
   于是那笔编辑被记成"TSF 已知"，它的 `OnTextChange` 永久丢失 → TSF 的文档长度与真实文档差一段 →
   之后每次合成的 ACP 端点整体偏移。越界请求还被 clamp 成成功（契约应为 `TS_E_INVALIDPOS`）。
3. **被放大的设计问题**：一次 `RequestLock` 里连授 N 个排队会话（消息泵停摆期间与死锁同形）、
   每条转发消息都做一次核对（鼠标移动也在抢渲染线程的文本锁）、通知没发出去就先推进 `lastSynced`。
   这三件事把上面两个 bug 从"偶发错乱"放大成"整条链路停摆"。

### 改法（对应对抗评审的 blocker）

| # | 改法 | 位置 |
|---|---|---|
| 1 | 写位判定改 `(flags & TS_LF_READWRITE) == TS_LF_READWRITE`；任何锁都含读位 | `RequestLock` |
| 2 | **一次 `RequestLock` 只授一个会话**；排队的锁走新消息 `WM_APP+0x57` 分批补授（每条最多 4 个） | `RequestLock` / `GrantQueuedLock` |
| 3 | 会话里**绝不改文档**；宿主编辑只在消息处理里、锁外落地 | `RequestLock` / `RunHostEditSession` |
| 4 | "已知长度"只按**本次替换**推进（`known - replaced + inserted`）；已知选区按已知长度钳位 | `SetText` / `InsertTextAtSelection` / `SetSelection` |
| 5 | 通知**发出成功之后**才提交 `lastSynced`（失败/延后不会让已知状态跑到前面） | `NotifyNow` |
| 6 | 合成期间宿主编辑在**控件锁内**丢弃并计数（Win32 输入框同语义）；换绑/失焦复位合成态 | `TextInput::RequestHostEditLocked` |
| 7 | 换绑**不**把已知长度归零（TSF 的文档是 per-context，不是 per-control），否则 `0..0..newLen` 会让它以为旧内容还在 | `BindTextInput` |
| 8 | 删掉"每条转发消息都核对"；编辑 / 选区 / 布局三个入口自己置脏（把原来空着的 `PublishSharedTextStore*` 实现成置脏） | `DispatchCommand` / `TextInput` |
| 9 | `SyncFromSharedTextStore` 不再 `++textVersion_`（它不改文本；动了就会造出幻影 `OnTextChange`，输入法当成外部改动重启合成） | `TextInput` |
| 10 | `NotifyNow` 加两条不变量断言：必须在 TSF 线程、必须不在锁内（R21） | `NotifyNow` |

对照 Chromium 的三条硬规矩（`TSFTextStore`）：通知只由 TSF 线程在锁外发（我们做到：`notifying_` 闸 + 消息驱动）；
`RequestLock` 只做锁管理（我们做到：只授一个会话 + 队列消息补授）；文档改动与通知不得互相递归（我们做到：
`aver::verify` + 延迟重投）。**应用侧不抢文档锁**：宿主编辑不需要 `RequestEditSession`——
本项目里 store 自己就是文档持有者，Chromium 同样是"文档线程改、TSF 线程报"。

### 证据

- `artifacts/frames_ime/delete_regression_16x.txt`：16 次冷启动 × (End + 6 次退格) **16/16 全部生效**；
  修复前同一脚本 8 次里 4 次停摆。
- demo 回车后连打 `nihao`：3 轮 `N=1 I=1 H=1 A=1 O=1`（合成链未被这些改动破坏）。
- 画廊自检（R15）：Release `firstMs=0.41 peakMs=1.33 wallPeakMs=1.52 over=0 failures=0`；
  Debug `firstMs=1.02 peakMs=2.07 wallPeakMs=2.18 over=0 failures=0`。
- 自检内的机制断言：`gallery: host edit queue queuedOnly=true appliedOk=true requests=3 ok=true`。
- 诊断：`FUSION_TSF_LOG` 里可见 `host-edit applied tid=… tsfTid=…`（同线程）、`queued OnLockGranted`（补授路径）
  与 `notify OnTextChange … tid==tsfTid`（通知线程正确）。

### 第二阶段（本轮施工）：生命周期 + 真实增量

**症状**：切页/换页重建输入框、或页面把控件销毁时，TSF 线程可能正在 `GetText/SetText` 里用
`SimpleTextStore::textInput_` 这个**裸指针**；解绑走的是"投递消息"，一定晚于渲染线程的析构 →
悬垂访问（UAF）。另外文本通知一律报整篇 `0..oldLen..newLen`，一次按键 O(N)，大文档下输入延迟随长度涨。

**根因**：①store 与控件之间没有所有权/代际约定；②控件不记录"这次到底改了哪一段"。

**改法**：
1. `SimpleTextStore` 增加一把**递归**调用锁 `callMutex_`，所有 `ITextStoreACP` / 合成回调 /
   报告路径入口都 `SerializeCalls()`；`TextInput` 析构时通过注入的 `DetachSink` **同步**调用
   `DetachInput(this)`（持同一把锁把裸指针置空）。之后进来的调用看到 `textInput_ == nullptr`
   直接走"未绑定"分支。递归是因为 `OnLockGranted` 会回调进 store（同线程重入）。
2. 控件侧记真实区间：退格/Delete/删选区/撤销/重做/整体替换都调 `RecordHostTextChange(start,oldEnd,newEnd)`；
   平台层核对时优先报**这个区间**，只有"合并了多次编辑"或"区间与 TSF 记的长度对不上"才退回整篇
   （越界区间会让 TSF fail-fast，这条回退是安全网）。

**证据**：
- 退格回归 16 次冷启动 × (End + 6 退格)：**16/16** 全部生效（`artifacts/frames_ime/delete_regression_16x.txt`）。
- 合成回归：demo 回车后连打 `nihao` 3 轮 `N=1 I=1 H=1 A=1 O=1`。
- 画廊自检（17 页切换 = 反复 bind/unbind/destroy）：Release `peakMs=1.24 wallPeakMs=1.40 over=0 failures=0`；
  Debug 两次 `2.32/4.08`（首次带编译后磁盘抖动）与 `2.14/2.17`，`over=0`。
- 诊断日志新增 `DetachInput (control destroyed)` 与 `host-edit exact s-old-new`，可确认走的是哪条路径。

### 第三阶段：「全折腾输入框」压测（交付门槛）

验收不再是"点几下没问题"，而是一套可复跑的折腾套件：

- 脚本：`artifacts/selftest/torture_input.ps1`（录屏用 `artifacts/selftest/record_torture.ps1`）。
- 每个 launch 依次跑 11 个相位：连打合成→合成中退格+Esc→退格风暴→撤销重做→连续回车→Ctrl+A 删除→
  粘贴 200 行→方向键/翻页→切页往返→失焦复焦→空闲 3s 后再输入。
- 每个相位后校验三条：进程活着、窗口 800ms 内响应、dump 自洽（`0<=caret<=text`、`focused==1`）；
  任一不满足即 FAIL 并以非零退出码结束（可直接接 CI）。
- 键注入用 `PostMessage(WM_KEYDOWN/WM_CHAR)`（不依赖前台焦点，结果可判定）；
  只有合成相位用真键 `keybd_event`（走 IME 真实链路）。

**实测（Release）**：gallery 5 launches（55 相位）+ gallery 1 launch（11）+ demo 3 launches（33）
= **99 个相位，0 FAIL、0 崩溃、0 卡死**。典型读数见 `artifacts/frames_ime/torture_report.txt`。

**录屏**：`artifacts/frames_ime/torture_gallery.mp4`、`torture_demo.mp4`：
合成→上屏→合成中退格→Esc→退格风暴→撤销重做→回车后再合成→切页往返再输入。

### 输入延迟实测（回答"锁是否还在挡输入"）

用 `PostMessage(WM_CHAR)` 发字符，2ms 轮询 dump 里 `text` 增长，记"按键 → 文本落地"的端到端时间
（含一帧派发 + 一次增量通知）：10 次采样 **1.3 / 10.9 / 11.1 / 12.2 / 13.1 / 13.8 / 17.9 / 21.8 / 24.9 / 26.5 ms**，
p50 ≈ **13.1ms**，max ≈ **26.5ms**。一帧（60Hz）本身就是 16.7ms，所以"`Render()` 整帧持 `textMutex_`"
在这台机器上最多再加一帧的等待，**不是当前的瓶颈**；把它当结构性优化排到后面（要拆 2400 行的绘制主函数，
风险大于收益）。

### 第四阶段（本轮）：`Render()` 短锁快照 + 选区颜色

**改法**
1. `Render()` 拆成"短锁快照 + 锁外绘制"：锁内只做 `UpdateCaretBlink / ComputeVisualState /
   SyncScrollOffsets / 发布 IME caret 矩形 / 生成 `RenderSnapshot`（选区、合成区间、光标、版本号）」，
   随后立刻释放；命令列表录制与所有 D2D 调用都在锁外。IME 的 `SetText/GetText` 因此不用等一整帧。
2. 绘制辅助函数改成只吃快照：`DrawSelection(…, snap)`、`DrawImeUnderline(…, snap)`、
   `DrawCaret(…, layoutCaret)`、`CaretVisibleInLayout(layout, caret, …)`；绘制阶段不再读
   `text_/caret_/selectionAnchor_/compositionUndo_`。代价是"最多一帧的视觉滞后"，可接受。
3. 选区颜色变淡：填充色改成 `accent` 往白混 55%，再乘原有的 `0.18 + FocusProgress*0.18` 不透明度；
   同时修掉一个隐蔽 bug：共享画刷被 `SetOpacity` 改过之后没有还原，会污染同一帧后续绘制。
   实测（由用户截图反推）：原来 fill ≈ `#ADB2C1`（accent≈#1B2953 @36%），现在 ≈ `#DADCE3`。
   对比图：`artifacts/frames_ime/selection_color_ab.png`。

**证据**
- 帧预算（R15）Release 三次：`peakMs=1.66/1.56/2.02，wallPeak=1.82/1.93/2.13，over=0`；
  Debug 两次：`2.69/2.79`、`2.47/3.01`（wall 3.01 是墙钟尖峰，CPU 口径仍在预算内），`over=0`。
- 「全折腾输入框」压测 2 launches × 11 相位全过（合成/退格/撤销/粘贴/切页/失焦都照常）。
- 画廊 17 页自检 `failures=0`（换绑/析构路径仍走 `DetachInput`）。

### 第五阶段：caret 在巨量文本下"莫名消失"（回归）+ 压测判据

**症状**：滚动/巨量文本下光标不再绘制（用户录屏 19:17 里可见）。小文本一切正常，所以早先的压测全绿。

**根因**：`Render()` 短锁快照时，`CaretVisibleInLayout` 的第二个参数原本收**绝对** `caret_`，
我误传了快照里的 `layoutCaret`（相对当前排版分片），函数内部再做 `caret - windowStart`
（windowStart 也是绝对偏移 `multilineLayoutOffset_`）→ 双重相减。文档大到必须分片（offset>0）时
判断恒为 false → 光标不画。offset==0 时相对==绝对，问题被掩盖。

**改法**：快照同时保留 `absoluteCaret` 与 `layoutCaret`，Render 传绝对值；dump 增加 `caretVis`
（本帧到底画不画光标）作为压测判据。

**证据**：
- 巨量文本专项（粘贴 3000 行 ≈ 20 万字符 → 连打 → 回车 → End）：`caretVis` 恒为 1。
- 压测新增 **L:巨量文本caret** 相位，三个判点（连打后/回车后/End 后）`caretVis` 必须为 1，
  为 0 直接 FAIL 并以非零退出码结束；2 launches 全绿。
- 录屏 `artifacts/frames_ime/torture_gallery.mp4`（40s）末段就是巨量文本段，
  抽帧 `torture_gallery_huge_t36.png` 可见第 3000 行之后的空行上有光标。

### 第六阶段：单所有者镜像（第 1 步、第 2 步、3a、3b 已落地）

目标：把"文档"的所有权从 `TextInput`（渲染线程）搬到 `SimpleTextStore`（TSF 线程），
渲染线程只投 op、收快照。施工计划与验收门槛见 [TSF_MIRROR_PLAN.md](TSF_MIRROR_PLAN.md)。

**已完成**

| 小步 | 提交 | 内容 |
|---|---|---|
| 1 镜像 | `2baeda7`、`e733347` | store 持 `storeText_/storeAnchor_/storeCaret_/storeRevision_`；`GetText/GetSelection/GetEndACP/QueryInsert/GetACPFromPoint` 全读镜像，TSF 读路径不再 `LockRead()` |
| 2 快照 | `775218e`、`1e72b44`、`1493af2` | 不可变 `DocumentSnapshot` 经原子 `shared_ptr` 发布；控件在 `0x4C` 后按 revision 消费，三道护栏（revision 单调 / 无待上报宿主编辑 / 非合成中） |
| 3a 线程断言 | `d8a740f` | `Undo()/Redo()` 入口 `aver::verify`：非 TSF 线程调用直接停 |
| 3b 撤销栈收编 | `93c67ff`、`58940a4` | `TextUndoStack` 归 store；`TextInput` 的 10 个调用点全部改走注入 sink，本地栈仅作无 TSF 兜底 |

**证据**：压测 2–3 launches × 12 相位全过（撤销相位 D 正常、L 三个判点 `caretVis=1`）；
Release `peakMs=1.24 wallPeakMs=1.37 over=0 failures=0`；Debug `peakMs=1.97 wallPeakMs=2.21 over=0 failures=0`。

**踩坑**：补丁顺序——"新增 helper 实现"必须放在调用点替换之后，否则 helper 里同样的
`push_back + trim` 文本会让锚点 count 变 2、静默不替换；`EditRecord` 作为 sink 参数类型
必须前移到声明之前。

| 3c 合成合并收编 | `2653322` | `CompositionUndoState` 唯一实例改由 store 持有；控件经 `compState()` 借用（绑定注入、解绑收回、无 TSF 回落本地），42 处引用统一 |

**3c 承重方式**：`SimpleTextStore::compositionState_` 是唯一实例；`TsfCompositionStarted/
TsfReplaceRange(合成分支)/TsfCompositionEnded` 都通过借用指针读写它，语义不变；
`DrawImeUnderline` 仍从已发布快照读 `composing/start/end`。

**回退：镜像与快照发布已删除（2026-11-07）**

第三步收口后发现：`SyncMirrorFromInput()` 每次同步都做一次 `storeText_.assign(...)` 整篇拷贝，
快照发布又做一次 `snapshot->text = storeText_`——**每次按键 2 次 O(N) 拷贝**
（20 万字符文档约 800KB/键），纯开销。已整体删除：

- 删掉 `storeText_/storeAnchor_/storeCaret_/storeRevision_`、`SyncMirrorFromInput()`、`PublishSnapshotLocked()`、
  `DocumentSnapshot`/`published_`，以及控件侧的 `SnapshotView`/`ApplyDocumentSnapshot()`/消费调用；
- `GetText/GetSelection/GetEndACP/QueryInsert/GetACPFromPoint` 回到**直接读唯一那份文档**
  （`LockRead()` 只覆盖这次读取，不再有任何常驻副本）；
- 保留的部分才是有价值的：锁队列/禁止递归授锁/同步锁拒绝、通知只在 TSF 线程锁外发、
  合成闸门、真实增量上报、**撤销栈与合成合并状态归 store**（这些是记录，不拷贝文本）。

结论：文档始终只有一份（`TextInput::text_`），TSF 侧只有"记录与视图"，没有影子副本。
实测输入延迟 p50 13.1ms → 13.4ms（探测粒度内无变化，说明延迟由一帧派发主导，不是拷贝）；
压测/自检全绿，且每键额外拷贝从 2×O(N) 降为 **0**。

**5d-1 补记（变更回调的 R23 修正）**：`NotifyChanged` 不再复制全文，只发布
`TextChange{start, removedLength, insertedLength, inserted≤64}`（`EditScope` 解锁后派发）。
实测 `PostMessage(WM_CHAR) → 回调落地`：10 次采样 **0.7 / 0.8 / 1.8 / 2.0 / 2.0 / 3.4 /
4.6 / 6.7 / 6.9 / 10.5 ms**，p50 ≈ **3.4ms**、max ≈ **10.5ms**；探测点在回调内打 QPC，
排除了旧方法 dump 轮询的粒度误差，与 13.1/13.4ms 基线相比没有退化。压测 12 相位全绿。

**至此三步走全部完成（含零拷贝回退）**：文档与选区快照归 store、撤销栈归 store、合成合并状态归 store；
`TextInput` 只保留显示副本、命中测试与版面缓存。

### 已知未完成（下一步，不混进本次）

- 单所有者镜像（TSF 线程独占 `storeText_`，渲染线程只发 op、收快照）：两个评审子代理都推荐，
  但需要改 `TextInput` 的撤销栈与版面缓存，属模型改造；当前"单写者 + 锁外差量通知 + 调用序列化"
  已满足全部压测。
