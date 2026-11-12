# 字体与文本排版（多字体 / FontRegistry）

> 对应规则 **R16**。实现落点：`include/ui/text_style.hpp`（或并入 `ui_component.hpp`）、
> 新增 `include/ui/font.hpp`、`include/ui/detail/font_registry.hpp`、`TextBlock`/`TextInput`/富文本 run。
> 现状：`TextStyle` 只有 `fontFamily`、各处 `CreateTextFormat` 现建、host 固定 5 个格式——
> **不足以支持多字体**，本文是补法。

## 1. 缺口（为什么要改）

- 格式对象散落创建：每次排版/每控件新建 `IDWriteTextFormat`，无法缓存、无计数；
- 只有单 family 字符串：没有回退链，缺字形（CJK/emoji）直接方框；
- 没有自定义字体：不能加载 ttf/otf；
- 富文本没有 run 级字体：同段里混排不同 family/weight/size 做不到；
- host 的 5 个固定格式（标题/按钮/正文/输入/说明）写死了 family。

## 2. 模型

```cpp
struct FontSpec {
    std::vector<std::wstring> families;   // 回退链；空 = 用 App 默认
    DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL;
    DWRITE_FONT_STYLE style = DWRITE_FONT_STYLE_NORMAL;
    DWRITE_FONT_STRETCH stretch = DWRITE_FONT_STRETCH_NORMAL;
    float size = 14.0f;                   // DIP
    std::vector<DWRITE_FONT_FEATURE> features;  // 可选（tabular figures 等）
};

class FontRegistry {                       // App 拥有
    FontHandle Resolve(const FontSpec&);   // 按完整 spec 缓存 IDWriteTextFormat
    bool LoadFontFile(std::wstring_view path);       // 初始化期
    bool LoadFontCollection(std::span<const std::wstring> paths);
    Property<FontSpec> DefaultFont;
    FontStats Stats() const;               // cacheHits / cacheMisses / fallbackHits / missingGlyphs
};
```

- `FontHandle` 不可拷贝为空、引用计数**不做**（由 Registry 持有到进程结束/App 结束，资源固定）；
- 缓存 key = `families + weight + style + stretch + size + features` 哈希；
- 回退：`families[0..n]` 逐个尝试 → 仍缺字形用 `IDWriteFontFallback::MapCharacters`（系统回退，CJK/emoji）；
- **禁止**在 `Render()` / `Measure()` 里 `CreateTextFormat`；只在 `Resolve` 未命中时创建并计数。

## 3. 控件接入

- `TextStyle` 增加 `FontSpec font`（替换裸 `fontFamily`；保留 `fontFamily` 作为兼容 setter，写入 `font.families[0]`）；
- `TextBlock`/`TextInput` facade 暴露 `Property<FontSpec> font`、`Property<float> fontSize`（改 size 等价改 spec）；
- 富文本 run：`TextRun { std::wstring text; FontSpec font; ColorF color; bool link; }`；
  `TextBlock::SetRuns(std::vector<TextRun>)`；布局用 `IDWriteTextLayout::SetFontFamilyName/SetFontSize/SetFontWeight`
  按 run 设置；`HitTestText` 返回 run 索引；
- 全局默认：`app.fonts.DefaultFont = FontSpec{...}`，**新建控件**继承；已存在控件保持自己的 spec（文档要求）。

## 4. 线程与性能

- `Resolve` 任意线程可调用：内部用 `std::mutex` 仅保护**注册表/缓存 map**（不是属性路径，允许）；
  命中直接返回句柄，锁内只做一次查找；最坏阻塞 = 一次 map 查找；
- `LoadFontFile/LoadFontCollection` 仅允许初始化期（App 构造/`Run()` 前）；运行期返回 false + 日志；
- 性能验收：200 控件 × 20 个不同 `FontSpec`，`cacheHits` 占比 >95%、排版耗时 ≤ 基线 +0.2ms、`over=0`。

## 5. 回退与缺字形

- 同一个 `IDWriteTextLayout` 内部自动使用 `families` 顺序 + 系统 fallback；
- 统计 `missingGlyphs`（`IDWriteTextLayout::GetLineMetrics` 后逐 run 检查或者 `MapCharacters` 探测）；
- 验收 `Hello 世界 🎯` 一行三字体全部出字形、`missingGlyphs=0`。

## 6. 验收清单（真实窗口）

1. `Hello 世界 🎯` 混排截图 + 缺字形 0；
2. 同段两段不同 family（Segoe UI / Microsoft YaHei）+ 不同 weight/size：各自 bbox 与 spec 对得上；
3. 加载自定义 ttf（放 `assets/fonts/`），按 family 名引用并显示；
4. 200 控件 × 20 spec：`cacheHits/cacheMisses/fallbackHits` 数字、`over=0`；
5. 回退链：把首选 family 文件移走后仍渲染（`fallbackHits>0`），不崩；
6. 双配置 exit=0、关窗 <2s、无泄漏；
7. R16 检查：`grep` 渲染路径里没有裸 `L"Segoe UI"`/`CreateTextFormat`（只允许 Registry 内部）。

## 7. 迁移顺序

1. 引入 `FontSpec`/`FontRegistry` + 单测（headless）；
2. `TextStyle` 接 `FontSpec`，`Resolve` 替换现有 `CreateTextFormat` 调用点；
3. `TextBlock`/`TextInput` facade 暴露 `font`；host 的 5 个固定格式改为 `DefaultFont` 派生；
4. 富文本 run 级字体 + `HitTestText`；
5. 自定义字体加载与回退统计；
6. 验收 + 文档更新（本文 + `docs/API_DESIGN.md` 字体一节）。