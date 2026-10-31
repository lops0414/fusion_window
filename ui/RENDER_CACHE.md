# 渲染缓存与 Dirty redraws

Debug 构建右上角那块浮层显示的就是本文说的东西：

```
Dirty redraws 3 / 37
            ↑   ↑
            │   └─ 本帧一共画了多少个控件（静态段里的一整段按控件个数计）
            └───── 本帧真正重录了缓存的控件个数
```

它**只是计数器**，不打日志、不进 Release。要看是谁在重绘，见下面「诊断」一节。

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

## 二、三个标志位

`UIComponent` 里有三个容易混淆的东西：

- `dirty_`：这一帧要重画（但它自己不足以说明缓存失效）。
- `cacheDirty_`：**缓存内容本身失效**，必须重录。
- `contentChanged_`：内容变了（不是纯动画）。配合 `IsOnlyAnimating()` 用：
  纯动画的帧不去重建缓存，动画结束后再重建一次。

`MarkCacheDirty()` / `MarkGeometryChanged()` 都是把 `dirty_` 和 `cacheDirty_` 一起置起来。

## 三、`SupportsCachedRendering()` 的坑

返回 false 的控件**永远不会生成 `renderCache_`**。这带来两个连锁反应，
之前都踩过：

1. `NeedsCacheRefresh()` 不能写成 `cacheDirty_ || !renderCache_`。
   对这类控件 `!renderCache_` 恒真，于是它所在的静态段**每帧都被判定为脏**，
   整段重录，比每帧直接画一次还贵。

   ```cpp
   if (!SupportsCachedRendering()) {
       return cacheDirty_;   // 对这类控件，"要刷新" 只等于 "内容变了"
   }
   return cacheDirty_ || !renderCache_;
   ```

2. `RenderCached()` 的返回值不能是 `cacheDirty_ || !renderCache_`。
   那个返回值会累加进 `Dirty redraws`，恒真就意味着浮层读数**永远至少等于
   这类控件的个数**，看上去像永远在重绘，把真正的churn 埋掉。

   ```cpp
   const bool redrew = cacheDirty_;   // 这一帧到底重画没重画
   ```

## 四、`IsDynamic()` 别图省事写 true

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

## 五、诊断：`FUSION_DIRTY_TRACE`

```
set FUSION_DIRTY_TRACE=D:\tmp\dirty.txt
```

每帧写入（数字变化时才落盘，避免刷屏）：

```
5/37 gallery.nav.search gallery.page.16.progress gallery.page.19.input
```

前面是「重建数/渲染数」，后面是本帧真正重录了缓存的控件 id（来自
`AddSceneComponent` 时写进 `UIComponent::SetDebugId` 的场景 id）。

再加一个 `FUSION_DIRTY_TRACE_ALL=1` 就**每帧都写**，用来回答
「这个控件是不是每帧都在重绘」——只看折叠后的输出是看不出来的。

### 实测基线（17 页画廊，静止）

```
Home              0/37      Design guidance   0/15
Accessibility     0/16      All samples       0/13
Basic input       0/17      Collections       0/15
Date & time       0/14      Dialogs & flyouts 0/14
Layout            0/14      Media             0/14
Menus & toolbars  0/14      Motion            0/15
Navigation        0/13      Scrolling         0/13
Status & info     0/14      Styles            0/14
System            0/15
```

修复前 Home 是 `5/37`，而且 137 帧里 134 帧都是同一组 5 个控件在重建。

切页时出现一次 `34/37` 是正常的：新页面的控件还没有缓存，必须各录一次。

## 六、已知限制：滚动会让整页重录

真实滚动内容时（画廊 Home）读数是 `29/37`。不是统计误差，是真在重录。

原因链：

1. 滚轮 → 卡片 `ScrollOffset` 变化 → 重新布局 → 每个子控件 `SetLayoutManagedBounds`；
2. `bounds` 是 `RectProperty`，变化触发 `OnBoundsPropertyChanged`;
3. → `MarkGeometryChanged()` → `cacheDirty_ = true`；
4. 静态段里有一个控件脏了 → `SegmentNeedsRebuild()` 为真 → **整段重录**。

也就是：**缓存是按绝对坐标录的，所以平移等于失效**。

要消掉它需要把「滚动」从布局阶段挪到绘制阶段：

- 子控件 `bounds` 保持在内容坐标系里，滚动不再改 bounds（于是没有 dirty）；
- 卡片绘制时对段命令列表做平移重放（`DrawImage(list, &offset)`）；
- 命中测试和 IME 的 caret 屏幕坐标要相应地加上滚动偏移。

这是渲染主路径的改动（裁剪、弹层、IME 坐标换算都在上面），风险集中，
所以先记录在这里，没有随手改。
