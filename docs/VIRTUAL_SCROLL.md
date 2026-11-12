# 虚拟滚动（Virtual Scrolling）

> 规则 **R21**。适用于一切"行/项数量可能很大"的控件：TreeView、ListBox、Table、Select/Combobox、
> MessageScroller、日志视图、命令面板结果列表、颜色/字体选择列表。
> 核心目标：**内存与耗时只与可见行相关（O(visible)），与总行数无关**。

## 1. 模型

```cpp
struct RowRange { int first; int count; };          // 当前实现的行区间（含 overscan）
struct RowSizeProvider {
    virtual float Height(int row) const = 0;        // 固定行高用常量实现
    virtual float TotalHeight(int rowCount) const;  // 变高：前缀和缓存
};
class VirtualListModel {                            // 数据源（由控件实现）
public:
    virtual int RowCount() const = 0;
    virtual float RowHeight(int row) const = 0;     // 或统一高度
    virtual void BindRow(int row, Control& host) = 0;   // 复用行控件，不新建
};
```

- **行控件复用池**：可见行数 + overscan（默认 4）个行控件循环使用；滚动时只 **re-bind** 数据，
  不创建/销毁控件（避免每帧分配与动画 owner 抖动）；
- **行高度**：固定行高走 O(1)；变高行走"测高缓存 + 前缀和树（Fenwick）"，未知行先估高、渲染后回填；
- **区间计算**：`first = floor(scrollY / h) - overscan`，`count = ceil(viewportH / h) + 2*overscan`，
  并 clamp 到 `[0, rowCount)`；
- **滚动条**：thumb 尺寸/位置由 `rowCount × h` 与 viewport 计算；拖到底必须等于最后一行底；
- **ScrollToIndex**：滚到"恰好可见"（顶对齐或最小滚动），带动画 150–250ms，且**不实现全部中间行**。

## 2. 必须支持的交互

1. **键盘**：↑↓ 逐行、PageUp/PageDown 翻页、Home/End、Ctrl+Home/End；焦点行始终在可视区内
   （`EnsureVisible(row)`）；
2. **命中**：只对已实现行做 `HitTest`（行内坐标 = 全局坐标 − 行偏移）；虚拟行不可命中；
3. **选择**：单选/多选（Ctrl/Shift 区间选择），选择状态跟着 **row id**，不跟控件实例（复用后不串）；
4. **展开/折叠**（TreeView）：展开后可见行数变化，必须重算区间；折叠时焦点行若被隐藏 → 移到父节点；
5. **滚动惯性**：滚轮/拖动/触摸板，带 0.9 衰减（可选），结束时吸附行边界（可选）；
6. **粘性行**（可选）：分组头/表头 sticky，按 `first` 插入固定绘制 pass；
7. **空态/加载**：`rowCount==0` 显示 Empty；增量加载（分页/无限滚动）时保持 scrollY 不跳。

## 3. 明确禁止

- 为全部行创建控件/布局（1 万行 = 1 万控件）——**禁止**；
- 每帧全量 `Arrange()`（只排可见行 + 复用池）；
- 用"先渲染全部再裁剪"来假装虚拟化；
- 变高行每次滚动都重新测全部行（必须有测高缓存）；
- 虚拟化只做静态列表、TreeView/Table 例外——**所有大列表控件一视同仁**。

## 4. 性能验收（真实窗口，硬指标）

| 场景 | 指标 |
| --- | --- |
| 10 万行固定高、滚动 10s | 帧间隔 `p50≤17ms / p99≤20ms / dropRate<1% / over=0`；行控件数 ≤ 可见行 + 2×overscan |
| 100 万行 | 同上（证明与总行数无关）；内存增量 ≤ (可见行数 × 行控件大小) + 常数 |
| 1 万行变高（随机 18–80px） | 滚动 `p99≤25ms`；测高缓存命中率 >95%；首次滚动允许一帧抖动 |
| TreeView 1 万节点、展开 10 层 | 展开/折叠后区间正确、无全量重排、`over=0` |
| 命中/选择 | 滚动 500px 后点击同一行 → 命中同一 row id；Ctrl/Shift 选择后滚动再回来，选择集合不变 |
| 键盘 | Home/End/Ctrl+End 后焦点行可见；PageDown 与滚动方向一致 |

## 5. 实现落点

- `include/ui/components/data/virtual_list.hpp`：`VirtualList`（区间计算 + 复用池 + 变高缓存 + EnsureVisible），
  作为 TreeView/ListBox/Table/Select/MessageScroller 的共同基类；
- `ScrollView` 增加 `Virtualize(VirtualListModel&)` 入口，滚动条范围由 model 的 `TotalHeight` 提供；
- 行控件实现 `RowView` 接口（bind/unbind），复用时不重建动画 owner（R9/R15 生命周期）。

## 6. 验收记录

每个虚拟化控件在 `artifacts/selftest/` 输出一行：
```
virt=<control> rows=100000 visible=32 overscan=4 p50=.. p99=.. drop=.. over=0 rebuilds=.. pass=1
```
截图/录屏放 `artifacts/<control>/`（gitignore）。