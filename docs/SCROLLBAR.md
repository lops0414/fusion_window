# 统一滚动条（ScrollBar）规范

> 规则 **R24**。**所有可滚动控件只能使用 `ui::ScrollBar` 管理滚动条**，
> 禁止各控件自己画条/自己算 thumb/自己处理拖拽。与 R21（虚拟滚动）配套：
> 虚拟列表的滚动范围来自 `VirtualList::TotalHeight()`，滚动位置由 `ScrollBar` 统一驱动。

## 1. 为什么统一

- 现状问题：TreeView/虚拟列表**没有滚动条**（只能滚轮），部分控件各画一套条，尺寸/hover/拖拽不一致；
- 统一后：一处实现 thumb 尺寸、拖拽、点击轨道翻页、`PageUp/Down`、hover 淡入、RTL 预留；
- 主题/DPI/动效只需改 `ScrollBar` 一处（R18/R19/R23）。

## 2. API 与职责

```cpp
struct ScrollBarOptions {
    bool vertical = true;
    bool overlay = true;      // true=浮在内容上（默认）；false=占位（内容宽度扣掉条宽）
    float thickness = 10.0f;  // DIP，hover 时 12
    float minThumb = 24.0f;
};

class ScrollBar : public UIComponent {
    Property<float> value;       // 0..1，归一化滚动位置
    Property<float> viewport;    // 视口占内容比例（0..1]
    Property<float> pageStep;    // PageUp/Down 的归一化步长
    Property<bool>  visible;     // 内容超出时为 true
    void ScrollTo(float normalized);
    void ScrollByPixels(float dy);
    Signal<float> OnScroll;      // 归一化位置变化
};
```

- **绑定**：可滚动控件实现 `ScrollableContent { float ContentHeight(); float ViewportHeight(); float ScrollY(); void SetScrollY(float); }`，
  由 `ui::ScrollView`/`VirtualScrollView`/`TreeView`/`ListBox`/`Table` 统一调用
  `ScrollBar::Bind(content)`；
- **滚动条自己不做布局**：只画 thumb/track、处理指针/键盘，把归一化值写回内容。

## 3. 交互与外观

| 项 | 规范 |
| --- | --- |
| 尺寸 | 竖向宽 10 DIP（hover 12）、横向高 10；thumb 最小 24 DIP；圆角 `radius-full` |
| 颜色 | track = `muted` 30% 透明；thumb = `muted-foreground` 45%，hover 65%（token，不写死） |
| 显示 | 内容超出视口才显示；**淡入 150ms / 淡出 200ms**（R23）；滚动中保持可见 800ms |
| 拖拽 | 按下捕获，thumb 跟手；点击轨道翻页（pageStep）；Shift+点击跳转 |
| 键盘 | 焦点在滚动区时 PageUp/Down、Home/End 由内容处理，滚动条同步 |
| 命中 | thumb/track 命中区 ≥8 DIP（宽 10 时外扩 2）；`LocalPoint`（R15） |
| overlay | 默认浮层，不挤压内容；`overlay=false` 时内容宽度扣条宽，且滚动条不盖内容 |
| 嵌套 | 横向+竖向同时出现时右下角留 10×10 空角（不重叠） |
| 触控板/滚轮 | 由内容处理，滚动条只反映位置（不重复消费） |

## 4. 禁止

- 控件自己画 scrollbar 方块/细线（发现即返工）；
- 自己算 `thumb = viewport/content` 的布局（必须调 `ScrollBar`）；
- 有滚动能力却没有滚动条（TreeView/虚拟列表本次就是反例）；
- 只在鼠标滚轮时改变位置、滚动条 thumb 不跟（必须双向同步）。

## 5. 验收（每个可滚动控件）

1. 内容溢出时滚动条**可见**、不溢出时**隐藏**（淡出 200ms）；
2. 滚动条 thumb 长度 = `viewport/content × track`，误差 ≤1px；拖到底 = 内容底；
3. 拖动 thumb 与滚轮滚动**双向同步**（值一致，无抖动）；
4. 点击轨道翻一页，`pageStep` 与 PageDown 一致；
5. hover：宽 10→12、颜色 45%→65%（90ms，R23），移出恢复；
6. TreeView/虚拟列表 100 万行：滚动条拖动/滚轮均 `p99≤20ms`、`over=0`（R21）；
7. 主题切换后 track/thumb 取色来自 tokens；暗色下对比可见；
8. 命中：thumb 外扩 2px 仍可拖；`overlay` 模式下不遮挡行点击（命中穿透到内容）；
9. 记录：`artifacts/selftest/scrollbar_<control>.txt`：
   `scrollbar=<control> visible=1 thumbPx=.. trackPx=.. drag=ok wheel=ok fade=150/200 over=0 pass=1`。
## 6. R41/R42 appearance constants (source of truth)

- thumbWidth = 10 DIP (pre-reserve band = 10 DIP, thickness constant, hover never changes width)
- trackOpacity = 0.14 (idle) / 0.18 (hover) / 0.22 (drag)
- thumbOpacity = 0.62 (idle) / 0.74 (hover) / 0.84 (drag)
- radius = full (min(width,height)/2), no outline
- drawing source = text_layout_cache.hpp RenderStandardScrollbar / DrawRadixScrollbar (only implementation)
- forbidden: dark #27272A / #3F3F46 as normal thumb; a second self-drawn thumb/track in scroll_bar.hpp
