# 滚动条统一审计（R24）

> 规则 **R24** 的执行清单。验收时**逐控件**检查：是不是在用标准 `ui::ScrollBar`；
> 自绘/自算的一律返工。审计脚本：`tools/scrollbar_audit.py`（结果落 `artifacts/selftest/scrollbar_audit.txt`）。

## 判定口径

一个控件算"已统一"必须同时满足：
1. 实现 `ScrollableContent{ContentHeight/ViewportHeight/ScrollY/SetScrollY}`；
2. 调用 `ScrollBar::Bind(content)`（或持有 `UnifiedScrollBar` 并 Bind）；
3. 代码里**没有** `thumbRect/DrawThumb/DrawTrack/scrollThumb` 等自绘痕迹；
4. 没有自算 `viewport/content` 比例（`thumbLen/thumbLength` 等）；
5. 有 `artifacts/selftest/scrollbar_<control>.txt` 且 `pass=1`。

## 当前状态（审计脚本输出，提交 `f58f03a` 后）

| 控件 | 文件 | 绑定标准 ScrollBar | 自绘残留 | 自算比例 | 结论 |
| --- | --- | --- | --- | --- | --- |
| TreeView | `tree_view_impl.hpp` | ✅ | 无 | 无 | **PASS** |
| ScrollArea | `scroll_area.hpp` | ❌ | **有** | 无 | FAIL（迁移中） |
| VirtualScrollView | `virtual_list_view.hpp` | ❌ | 无 | 无 | FAIL（迁移中） |
| ListBox | `list_box.hpp` | ❌ | 无 | 无 | FAIL（迁移中） |
| Table | `table.hpp` | ❌ | 无 | 无 | FAIL（迁移中） |
| ComboBox | `combo_box.hpp` | ❌ | 无 | 无 | FAIL（迁移中） |

```
scrollbar_audit controls=6 unbound=5 pass=0   ← 迁移完成后必须变成 unbound=0 pass=1
```

## 已统一的标杆（TreeView）

- `ScrollBar::Bind` + `ScrollableContent`；
- thumb 公式 `viewport/content × track`；
- 拖动/滚轮双向同步；
- 淡入 150ms / 淡出 200ms、滚动中保持 800ms；
- hover 10→12DIP、颜色 45%→65%（90ms）；
- overlay 命中穿透（滚动条不挡行点击）；
- light/dark 取色来自 tokens。

## 迁移清单（5 个）

`scroll_area.hpp`、`virtual_list_view.hpp`、`list_box.hpp`、`table.hpp`、`combo_box.hpp`：
1. 接 `scrollbar_unified.hpp`，删旧自绘/自算代码；
2. 各出 `scrollbar_<control>.txt`（七项数字）；
3. 跑 `tools/scrollbar_audit.py` 到 `unbound=0`；
4. 双配置 exit=0、关窗 <2s、Debug CRT 操作级增量 0。

## 验收命令（每次交付必跑）

```powershell
python tools/scrollbar_audit.py
# 期望最后一行：scrollbar_audit controls=6 unbound=0 pass=1
git grep -n "thumb" -- include/ui/components
# 期望只命中 scrollbar_unified.hpp / scroll_bar.hpp
```

**未过审计的控件不得提交/不得宣称完成**；新增可滚动控件同样先接 ScrollBar 再提交。