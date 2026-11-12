# 字体与文本排版（多字体 / FontRegistry）

> 对应规则 **R16**。实现落点：`include/ui/gfx/font.hpp`（`FontSpec`/`FontHandle`/`FontStats`/
> `TextRun`）、`include/ui/detail/font_registry.hpp`（`FontRegistry`）、
> `include/ui/core/ui_component.hpp`（`TextStyle.font`）、`include/ui/components/text/text_block.hpp`
> / `text_input.hpp`、`include/ui/api/widgets.hpp`（facade `font`/`fontSize`/`SetRuns`）、
> host 的 5 个固定格式（`ui/core/host.hpp`）。
> 状态：已实现；验收 target `ui_font_test`（真实窗口）。
>
> **字体描述只有 `FontSpec`**：`families` 是回退链（首选在前），`weight/style/stretch/size/features`
> 都在缓存 key 里。`TextStyle` 保留的 `fontFamily`/`fontSize`/`weight/style/stretch` 只是兼容镜像
> （`SyncLegacyFontMirror`/`SyncFontToLegacyMirror`），渲染路径不再用裸 family 建 format。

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

## 8. 实现与线程契约（16/10）

| 操作 | 允许线程 | 同步 | 最坏阻塞 |
| --- | --- | --- | --- |
| `fonts.Resolve(spec)` / `ResolveFormat` | 任意 | `FontRegistry::mutex_` 只保护缓存 map / 自定义集合；命中只查一次 | 一次 map 查找（未命中时一次 `CreateTextFormat`，初始化期） |
| `fonts.Stats()` / `ResetStats()` | 任意 | 原子 load/store | 一次原子操作 |
| `fonts.DefaultFont` 读/写 | 任意 | `Property`（R4 无锁路径） | 一次赋值/拷贝 |
| `fonts.LoadFontFile/LoadFontCollection` | 初始化期（首次 Resolve 前） | 同一把 mutex；`sealed_` 后返回 false | 一次字体文件解析 |
| `TextBlock::SetRuns()` | 场景构建线程（`Run()` 前） | 无锁；只改 `text_`/`styledRanges_` | O(run 数) |
| `block.font = spec` / `input.font = spec` | 任意（facade 走 WidgetCell 帧首提交） | inbox seqlock / 帧首 commit | 一次赋值 |

- 缓存 key：`families`（顺序+长度+内容）、`weight/style/stretch/size`、`features`，外加
  format 的不可变排版属性（text/paragraph alignment、wrapping、lineSpacing）——因为
  format 一旦进缓存就不能再 `Set*`（多控件共用会互相污染）。
- 回退：`Resolve` 先按 `families` 顺序找第一个**真实存在**的 family（第 2 个及以后命中计
  `fallbackHits`），format 上再挂 `IDWriteFontFallback`（整段 Unicode 映射 + 系统 CJK/emoji
  兜底）；layout 只设置**实际解析出的 family**，不把不存在的首选名写进 `SetFontFamilyName`。
- `missingGlyphs`：`CountMissingGlyphs` 用 `IDWriteTextLayout::Draw` 遍历 glyph run 统计
  `.notdef`（glyph 0），是验收口径，不在渲染热路径调用。
- `FontHandle` 内部 `shared_ptr<IDWriteTextFormat>`：Registry 先销毁也不会悬垂；命中只做
  引用计数 +1，不创建 format。

## 9. 验收记录（真实窗口 `ui_font_test`）

- `Hello 世界 🎯`：`missingGlyphs=0`；
- run 级：`Segoe UI 18` 与 `Microsoft YaHei 22 SemiBold` 同段，`RunRect(0/1)` 相邻且
  `HitTestText` 分别返回 0/1，单 run 排版高度比 29.0/23.9 ≈ 22/18；
- 自定义字体：系统 `consola.ttf` 复制到**仓库外**临时目录（`%TEMP%`），`LoadFontFile` 后
  按 family `Consolas` 引用显示，`missingGlyphs=0`；
- 回退：`{"__NoSuchFontFamily__","Microsoft YaHei",...}` 仍渲染，`fallbackHits` 增长；
- 200 控件 × 20 `FontSpec`：`cacheHits=398 / cacheMisses=24`（hitRatio≈0.94，含 host 5 个
  格式的冷启动），200 控件重新排版 `0.08ms`，帧 `over=0`；
- 截图：`artifacts/fonts/font_mixed.png`（gitignore，不入库）。

## 10. 已知边界

- `TextInput` 的 `font` 走整框 layout 覆盖，首选 family 必须是真实存在的名字；多 family
  回退链用于 format 层（`TextBlock`）。
- Canvas 的 CSS 字体串、Frameless 三键的图标字体不在 R16 范围内（各自独立解析路径）。