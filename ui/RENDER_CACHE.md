# 渲染缓存与 Dirty redraws

Debug 构建右上角那块浮层显示的就是本文说的东西：

```
Dirty redraws 3 / 37
            ↑   ↑
            │   └─ 本帧一共画了多少个控件（静态段里的一整段按控件个数计）
            └───── 本帧真正重录了缓存的控件个数
```

它**只是计数器**，不打日志、不进 Release。要看是谁在重绘，见第六节。

## 一、两种绘制路径

每个控件每帧只会走其中一条：

| 路径 | 判定 | 每帧做什么 | 代价 |
|---|---|---|---|
| 静态段 | `IsDynamic() == false` | 整段一次性录进 `ID2D1CommandList`，之后 `DrawImage` 重放 | 一次重放 |
| 动态控件 | `IsDynamic() == true` | 单独一次 `RenderCached` | 一次 `DrawImage`（缓存有效时）|

静态段把**连续的**非动态控件合并成一张命令列表。段里任何一个控件需要刷新，
整段重录——所以段里塞进「其实每帧都在变」的控件会放大代价。

`IsDynamic()` 为 true 不等于每帧重录：缓存有效时只是把缓存的图再画一次，
不涨 `Dirty redraws`。只有 `cacheDirty_` 被置起来才会真重录。

## 二、缓存是**局部坐标**的

每个控件的 `renderCache_` 按**控件自身坐标**录制（录制时把原点平移到 `bounds` 左上角），
重放时再平移回当前 `bounds` 原点。

这一条是整套性能的基础：**控件只是被挪了位置，不需要重录缓存**。
滚动、切页、重新布局的绝大部分开销都因此消失。

由此推出的两条规则：

1. `bounds` 变化只置 `dirty_`（这一帧要重画），**不置** `cacheDirty_`。
2. 只有**尺寸**变化才让缓存失效——`NeedsCacheRefresh()` 比较
   `cacheWidth_/cacheHeight_` 与当前宽高。

> 曾经这里是「绝对坐标录制 + 任何 bounds 变化都置 cacheDirty_」，
> 结果一次滚动就让整页控件重录（实测 29/37），切页同理。

## 三、三个标志位

- `dirty_`：这一帧要重画（但缓存内容可能还有效，只是位置变了）。
- `cacheDirty_`：**缓存内容本身失效**，必须重录。
- `contentChanged_`：内容变了（不是纯动画）。配合 `IsOnlyAnimating()` 用：
  纯动画的帧不去重建缓存，动画结束后再重建一次。

## 四、`SupportsCachedRendering()` 的坑

返回 false 的控件**永远不会生成 `renderCache_`**。这带来两个连锁反应，
之前都踩过：

1. `NeedsCacheRefresh()` 不能写成 `cacheDirty_ || !renderCache_`。
   对这类控件 `!renderCache_` 恒真，于是它所在的静态段**每帧都被判定为脏**，
   整段重录，比每帧直接画一次还贵。

   ```cpp
   if (!SupportsCachedRendering()) {
       return cacheDirty_;   // 对这类控件，"要刷新" 只等于 "内容变了"
   }
   ```

2. `RenderCached()` 的返回值不能是 `cacheDirty_ || !renderCache_`。
   那个返回值会累加进 `Dirty redraws`，恒真就意味着浮层读数**永远至少等于
   这类控件的个数**，把真正的 churn 埋掉。

   ```cpp
   const bool redrew = cacheDirty_;   // 这一帧到底重画没重画
   ```

## 五、`IsDynamic()` 别图省事写 true

组件的 `IsDynamic()` 恒 true 是历史遗留写法（几乎每个控件都这么写）。
后果是它每帧都要走一次 `RenderCached`，哪怕没有焦点、没有动画、没有悬停。

已修的三个：

- `TextInput`：`focused_ || WantsFrameTick()`。没聚焦的输入框没有 caret 要闪，
  内容变化由 `MarkContentChanged()` 触发重录，不需要每帧。
- `ProgressBar`：只有「动画在跑」或「最终值还没画出去」才动态。后者靠
  `lastDrawnProgress_` 记上一帧画的值——动画停在 1.0 时若最后一帧画的是 0.98，
  还得再要一帧。
- `ScrollArea` / `TextBlock`：本来就带条件。

新写控件时先问一句：**静止时这个控件有东西在变吗？** 没有就别返回 true。

## 六、切页：显隐，不要删除重建

宿主级隐藏用 `UIComponent::SetOwnerHidden()`，不要直接用 `visible` 属性：
`Arrange()` 每帧都会把卡片里的控件强行设为可见（单列模式要藏左卡），
属性层面的隐藏会被下一帧覆盖。

- `Visible()` = `visible_ && !ownerHidden_`，两个维度分开。
- `UiHost::SetSceneComponentVisible(id, visible)` 走的就是 `ownerHidden`，
  并顺手把布局/渲染顺序/命中索引标脏。
- **显隐不置 `cacheDirty_`**：重新显示时只要 `bounds` 没变，缓存直接重放。

画廊那 17 个页面就是这么做的：每页内容只构建一次，切页只切显隐。

## 七、布局必须幂等

`ArrangeCard` 以前每次都先按「不预留滚动条」排一遍，再按「预留」排回来。
净结果没变，但每个控件都经历了一次 `bounds` 变化——**一次切页正好两次多余的重排**，
缓存整片作废。现在改成从上一帧的预留状态出发，稳定状态下只排一遍。

排查这类问题的办法：`FUSION_DIRTY_TRACE` 打开后，每次卡片重排都会比对
每个子控件的位置，变了就写一行 `arrange <id> <旧> -> <新>`。
正常情况下这个文件里**不应该有 arrange 行**。

## 八、诊断：`FUSION_DIRTY_TRACE`

```
set FUSION_DIRTY_TRACE=D:\tmp\dirty.txt
```

每帧写入（数字变化时才落盘，避免刷屏）：

```
5/37 gallery.nav.search~1 gallery.page.16.progress~2
```

前面是「重建数/渲染数」，后面是本帧真正重录了缓存的控件 id
（来自 `AddSceneComponent` 时写进 `UIComponent::SetDebugId` 的场景 id），
`~` 后面是重录原因：`1`=无缓存控件重画，`2`=内容脏，`3`=还没有缓存图。

再加一个 `FUSION_DIRTY_TRACE_ALL=1` 就**每帧都写**，用来回答
「这个控件是不是每帧都在重绘」——只看折叠后的输出是看不出来的。

### 实测基线

静止（17 页画廊，逐页采样）：**全部 0 / N**。

滚动（滚轮滚 8 格，内容确实位移）：**0~1 / 37**，只有卡片自己重录。

切页：首次访问某页 = 该页控件数（8/15、9/16、7/13…，这些控件还没画过，
必须各录一次）；**回访已看过的页面 = 0~1 / 37**。

## 九、写新控件时的自查

- 静态内容 → `IsDynamic()` 返回 false，让它进静态段。
- 要每帧变的东西（光标闪烁、进度动画）→ 才返回 true。
- 不要自己缓存位图；`renderCache_` 由基类统一管。
- 绘制一律用 `bounds_` 里的绝对坐标，基类负责平移，
  **不要**自己去读 `context->GetTransform()` 手动加偏移。
