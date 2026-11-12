# 视图分割与可拖拽间隔（SplitView / Resizable Panes）

> 规则 **R22**。对应 shadcn `Resizable`。用于主从布局、编辑器/预览、侧栏/内容、
> 上下分栏（日志/画布）、嵌套多栏。核心：**分隔条可拖、可键盘调、有最小尺寸、有持久化**。

## 1. 模型

```cpp
enum class SplitOrientation { Horizontal, Vertical };   // Horizontal = 左右分栏（分隔条竖直）

struct PaneSpec {
    std::wstring id;
    float size = 0.0f;        // 0 = 用 minSize；>0 固定 DIP
    float minSize = 120.0f;   // 拖拽硬下限
    float maxSize = 0.0f;     // 0 = 不限制（受容器约束）
    float weight = 1.0f;      // >0 表示弹性：剩余空间按 weight 分配
    bool collapsible = false; // 双击分隔条可折叠/展开
};

class SplitView : public Container {
public:
    SplitView(App& app, Container& parent, SplitOrientation, std::vector<PaneSpec>);
    Property<float> ratio;                 // 第一栏占比（0..1），拖拽写它
    Property<bool> paneCollapsed(int i);   // 可折叠栏
    void ResetToDefaults();                // 双击分隔条
    void AdjustBy(int pane, float delta);  // 键盘
};
```

- **尺寸求解顺序**：固定 `size` → 最小 `minSize` → 弹性 `weight` 分配剩余；
  总和不为容器时按 `weight` 归一化，并保证每栏 ≥ `minSize`；
- **分隔条**：视觉 1px 线（`border` token），**命中区 8 DIP**（`LocalPoint` + R15），
  hover 时线加粗到 2px + `ring` 色（90–120ms 过渡），光标 `IDC_SIZEWE`/`IDC_SIZENS`；
- **拖拽**：按下捕获指针（`CapturePointer`，R15 语义），拖动实时更新 `ratio`（帧内合并，不每像素重排），
  松开提交；拖动中另一栏 ≥ `minSize`，到界即停（不越界）；
- **双击**：恢复默认比例（或折叠/展开 `collapsible` 栏，150–250ms 高度/宽度动画）；
- **键盘**：焦点在分隔条时 ←→/↑↓ 调整 8 DIP，Shift ×4，Ctrl+Home 回到默认；
- **嵌套**：SplitView 可作为另一 SplitView 的子容器；每层独立 ratio；
- **持久化（可选）**：`SplitView::SaveState()/RestoreState()` 序列化各栏比例，App 负责存盘；
- **约束**：内容最小尺寸优先——若子控件内容宽度 > `minSize`，取内容宽度为下限（R16 SizeHint）；
- **RTL**：方向镜像留待 P2（`Direction` 未实现前按 LTR）。

## 2. 布局与性能

- 分隔条拖动时**只改 ratio**，`Column/Row` 按 weight 重排；一帧一次 `Arrange()`（不得每像素多次）；
- 拖拽帧预算：`layout ≤0.8ms`（Release），`over=0`；嵌套 3 层也要满足；
- 栏内滚动容器保持各自 `scrollY` 不因分割比例变化而重置；
- 分隔条 hover/拖动动画不触发栏内容重录（只重绘分隔条）。

## 3. 验收（真实窗口，逐条证据）

1. **拖拽**：左右分隔条从 50% 拖到 30%，左栏宽度变化 ≥ 预期 ±1px；释放后 `ratio=0.30±0.005`；
2. **下限**：左栏拖到 0 时停在 `minSize=120`，右栏不被挤到 0；
3. **双击**：恢复默认 50%，带动画 trace（150–250ms，中间值 ≥3）；
4. **键盘**：分隔条聚焦后 → 键一次左栏 +8DIP、Shift+→ +32DIP，Ctrl+Home 回默认；
5. **嵌套**：外层左右 + 内层上下，三层同时存在，各自拖拽互不影响；
6. **命中**：分隔条 8 DIP 命中区（线外 4px 仍可拖）、内容区不误触；滚动容器内坐标正确（R15）；
7. **性能**：拖动 5s，`p50/p99/dropRate/over`（`p99≤20ms`、`drop<1%`、`over=0`），`layout` 分段耗时；
8. **内容尺寸**：栏内放长文本（SizeHint 200px）时，`minSize` 自动抬到 200，拖不过去；
9. **持久化**（若实现）：保存/恢复后比例 ±0.5%；
10. 双配置 exit=0、关窗 <2s。

## 4. 与其它规则的关系

- **R15**：分隔条命中必须用当前几何（拖动中动画/布局变化）；
- **R18/R19**：分隔线用 `border` token、hover 用 `ring`，颜色不写死；
- **R1**：拖动期间的 layout 预算；
- **R21**：分栏内的列表各自虚拟化，不因分割而全量构建。

## 5. 记录

`artifacts/selftest/split_accept.txt`：
```
split drag from=0.50 to=0.30 actual=0.299 min=120 double=0.50 keyboard=+8/+32 nested=3 p99=.. drop=.. over=0 pass=1
```