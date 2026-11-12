# 滚动条预留区域（ScrollBar Reserve）

> 规则 **R35**。内容绘制必须给滚动条**预留区域**，不许画到滚动条底下；按"竖版 / 横版 / 全版"三种情况扣减。

## 1. 三种版式

```
竖版（只有垂直条）     横版（只有水平条）        全版（两个都有）
+----------------+    +----------------+      +----------------+
| content   | bar|    |   content      |      | content  | bar |
|           | 10 |    |                |      |          | 10  |
+----------------+    +----------------+      +----------+-----+
                      | bar 10         |      | bar 10   |10x10|
                      +----------------+      +----------+-----+
ContentRect = Bounds - {right:10}   ContentRect = Bounds - {bottom:10}
                                             ContentRect = Bounds - {right:10, bottom:10}
```

- 预留量由 `ui::ScrollBar::ReserveExtent()` 提供（10DIP），控件**禁止写死**；
- 双条时右下角只扣一次（`10×10` 空白，不许 `right-10` 同时又算 `bottom-10` 造成 20DIP）；
- **无滚动条不预留**；条出现/消失时布局恰好变 10DIP（一个方向），不跳动。

## 2. ContentRect 是唯一内容区域

以下全部使用 `ContentRect`，不许用 `bounds`：
- 内容绘制与 `PushAxisAlignedClip`；
- 行/列的布局与裁剪（R28）；
- 命中测试（R15）与 `EnsureVisible`（R21）；
- 文本换行宽度、最后一列宽度、最后一行高度计算。

`ScrollBar` 本体画在 `Bounds − ContentRect` 的预留带里，**不覆盖内容**。

## 3. overlay 例外（必须显式）

`overlay=true` 时才允许条浮在内容上，且必须：
- 内容额外留 ≥2DIP 安全边；
- 滚动条命中区不遮行点击（命中穿透，R24）；
- 可随时 `overlay=false` 回到预留模式；
- **默认必须预留**，不许默认 overlay；用 overlay 的控件必须在文档登记理由。

## 4. hover 不抖动

hover 时条视觉宽 10→12DIP（R24），但 **ContentRect 不变**（预留固定 10DIP）。
禁止因为 hover 让内容重排/文本重折行。

## 5. 验收（每个可滚动控件）

| 项 | 判据 |
| --- | --- |
| 内容不越界 | 内容右/下边缘 ≤ `ContentRect.right/bottom`（像素扫边，越过即 FAIL） |
| 最后一列 | 竖条出现后最后一列文本完整可见（截图 + bbox 在 ContentRect 内） |
| 最后一行 | 横条出现后最后一行完整可见 |
| 双条角 | 右下角 10×10 为空，不重复扣宽 |
| 扣减量 | `bounds.width − ContentRect.width` ∈ {0, 10, 20}，误差 ≤1px |
| hover 稳定 | hover 条（10→12）后 ContentRect 不变 |
| 记录 | `artifacts/selftest/scrollbar_reserve_<control>.txt`：`reserve=<control> mode=vertical band=10 contentRight=.. lastColVisible=1 hoverStable=1 pass=1` |

## 6. 实现清单

1. `ScrollBar::ReserveExtent()`（10DIP）与 `ScrollBar::TrackRect(bounds)`；
2. 控件 `ContentRect()` 按可见条方向扣减；
3. 所有绘制/布局/命中改读 `ContentRect()`；
4. 条显示状态变化 → 重算 `ContentRect` → 一帧一次重新布局（不许每帧抖）；
5. 自查：`git grep -n "bounds.right - 10\|bounds.bottom - 10"` 应只出现在 ScrollBar 内部或常量定义处。