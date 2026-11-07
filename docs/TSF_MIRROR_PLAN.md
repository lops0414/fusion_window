# 单所有者镜像改造（三步走施工计划）

> 目标：把「文档」的所有权从 `TextInput`（渲染线程）搬到 `SimpleTextStore`（TSF 线程），
> 渲染线程只发 op、收快照；`textMutex_` 从"文档锁"退化为"显示副本锁"。
> 每步都必须跑同一套 `artifacts/selftest/torture_input.ps1`（含 L:巨量文本caret，caretVis=0 即 FAIL）
> 与画廊自检（R15，Release+Debug 都要 `over=0`），每步单独提交、可回滚。

## 现状（起点）

- `TextInput::text_` 是唯一文档；`textMutex_` 同时保护文档与显示状态。
- TSF 线程通过 `LockRead()/TsfReplaceRange()/TsfSetSelection()` 读写它。
- 宿主编辑在渲染线程入队，由 TSF 线程在锁外 `ApplyPendingHostEdits()` 落地。
- 通知：`ReportHostEdits()` 做 diff，`NotifyNow()` 在 TSF 线程、锁外发三条 sink 通知。
- `Render()` 已改成"短锁快照 + 锁外绘制"。

## 进度

| 步骤 | 状态 | 提交 | 证据 |
|---|---|---|---|
| 1 镜像 | **已完成** | `2baeda7`、`e733347` | TSF 读路径全部读 `storeText_`；压测 3 launches、自检 over=0 |
| 2 快照发布 | **已完成**（发布 + 消费接线） | `775218e`、`1e72b44`、`1493af2` | 压测 2 launches（含 L）、Release/两种配置 over=0 |
| 3 撤销栈收编 | **已完成** | `d8a740f`、`93c67ff`、`58940a4`、`2653322` | 撤销栈与合成合并状态归 store；压测/双配置自检全绿 |
| 回退 | **镜像与快照已删** | 见 TSF_IME.md §11 | 每键 2×O(N) 拷贝清零；文档回到单一副本 |

## 第 1 步：镜像（`storeText_` + op 信箱）

**数据**
```cpp
// 仅 TSF 线程可读写
std::wstring storeText_;
size_t storeAnchor_ = 0, storeCaret_ = 0;
uint64_t storeRevision_ = 0;

// 渲染线程 -> TSF 线程，单生产者/单消费者，有界
std::deque<ui_detail::TextInput::HostEdit> ownerOps_;   // 已有 pendingHostEdits_，改成 store 侧
std::atomic<bool> ownerOpsPosted_{ false };
```

**规则**
1. 只有 TSF 线程写 `storeText_`：TSF 自己的写入（`SetText/InsertTextAtSelection/SetSelection`）
   与宿主 op 的应用都在这里发生。
2. `GetText / GetSelection / GetEndACP / QueryInsert / GetACPFromPoint` **只读镜像**，
   不再 `LockRead()`（这一步的主要收益：IME 的读不再和渲染线程抢锁）。
3. 渲染线程的 `TextInput` 退回"显示副本"：它照旧自己改 `text_` 用于即时反馈，
   但**不再被 TSF 读**；两边的一致性由第 2 步的快照发布保证（本步先用断言校验）。

**同步点（本步的验收）**
- 绑定/换绑：`BindTextInput` 时把镜像初值取自控件。
- 每次 TSF 写入 / 每次 op 应用 / 每次 `SetSelection` 之后：更新 `storeRevision_`。
- 调试校验：dump 增加 `mirrorOk=`，比较"镜像长度 == 控件长度"，不一致直接 FAIL（压测判据）。

**验收**：压测全绿（含 L）、R15 两个配置 `over=0`、`mirrorOk` 恒为 1。

## 第 2 步：快照发布（渲染线程收不可变快照）

**数据**
```cpp
struct DocumentSnapshot {   // immutable，shared_ptr 发布
    std::wstring text;
    size_t anchor = 0, caret = 0;
    size_t compositionStart = 0, compositionEnd = 0;
    bool composing = false;
    uint64_t revision = 0;
};
std::atomic<std::shared_ptr<const DocumentSnapshot>> published_;
```

**规则**
1. TSF 线程在每次"镜像变更 + 通知发出之后"构造新快照并 `published_.store(...)`，
   同时 `PostMessage(0x4C)` 唤醒渲染线程（沿用现有 `PostTextStoreSync`）。
2. 渲染线程 `Render()` 取 `published_` 的 `shared_ptr`，**不再持 `textMutex_`**：
   `textMutex_` 只保护还未发布完的显示状态（滚动、动画、悬停）。
3. `TextInput` 的编辑入口改为"只发 op + 本地乐观更新"，收到快照后以快照为准
   （乐观更新与快照冲突时，快照赢）。

**验收**：同上 + `mirrorOk` 恒 1 + 帧预算不回退（Release peakMs ≤ 2.0）。

## 第 3 步：撤销栈收编（待开工，拆成三个可独立验证的小步）

3a. **执行权确认**：`Ctrl+Z/Y` 已经是 `HostEdit::Kind::Undo/Redo` op，由 TSF 线程在
    `ApplyPendingHostEdits()` 里执行——本小步只补断言与轨迹（undo/redo 入口断言
    "当前线程 == TSF 线程"，非 TSF 线程调用直接停），把"只有 TSF 线程改撤销栈"变成不变量。

3b. **存储迁移**：`undoStack_/redoStack_/RecordEdit` 从 `TextInput` 搬进 store（`TextUndoStack`），
    `TextInput` 不再持有；`EditRecord` 结构保持（起点/删除/插入/光标），避免动语义。

    已锁定的施工点（`text_input.hpp` 当前行号，改动前重新 grep 一次核对）：

    | 行 | 现状 | 迁移后 |
    |---|---|---|
    | 2823/2824 | `std::vector<EditRecord> undoStack_/redoStack_` | 删除，改由 store 持有 |
    | 393-395 | `RecordEdit` 内 push+trim undo | `PushUndo(record)` sink |
    | 2571-2574 | 同上（第二处 RecordEdit） | 同上 |
    | 2596-2598 | Undo 里 push+trim redo | `PushRedo(record)` sink |
    | 2623-2625 | Redo 里 push+trim undo | `PushUndo(record)` sink |
    | 2585/2588-2589 | Undo 判空 + pop | `TakeUndo(record)` sink（返回是否拿到） |
    | 2612/2615-2616 | Redo 判空 + pop | `TakeRedo(record)` sink |
    | 392 / 585-586 | `clear()`（新编辑清 redo、整体赋值清空） | `ClearHistory()` / `ClearRedo()` sink |
    | 434 / 341 | `undoStack_.size()`（自检与 dump） | `UndoDepth()` sink |
    | 2822 | `kUndoLimit = 200` | 搬进 store 的 `TextUndoStack` |

    对应 store 侧新增 `TextUndoStack`（`Push/Pop/Take/Clear/Size` + 上限裁剪）与 5 个注入 sink。

3c. **合成合并迁移**：`CompositionUndoState` 与 `TsfCompositionEnded` 的合并逻辑搬到 store；
    `TextInput::IsComposing()` 改读快照的 `composing`。

验收（每小步）：压测（含 L，caretVis=0 即 FAIL）+ Release/Debug 自检 `over=0 failures=0` +
**自检与压测分开跑、确认窗口在前台**（否则 `scroll-not-swept` 会假失败，见 `1493af2` 提交信息）。

## 第 3 步：撤销栈收编

**数据**：`undoStack_/redoStack_` 从 `TextInput` 搬到 store（TSF 线程独占），
`TextInput` 只保留"显示用"的 caret/selection 与命中测试状态。

**规则**
1. 所有编辑（宿主 op、IME 写入）都在 TSF 线程产生 `EditRecord`；
2. `Ctrl+Z/Y` 变成 op（`HostEdit::Kind::Undo/Redo`），由 TSF 线程执行；
3. 合成的合并记录（`CompositionUndoState`）跟着搬，`TsfCompositionEnded` 在镜像侧合并；
4. `TextInput` 不再持有 `undoStack_`，`IsComposing()` 从快照读。

**验收**：压测全绿（含撤销相位 D、L）+ R15 + 文档 + 提交。

## 回滚策略

每步一个提交；回滚只需 `git revert` 该步。第 2 步的快照发布用 `#if` 或开关保持
"旧路径可切回"，直到压测连续 3 轮全绿再删旧路径。