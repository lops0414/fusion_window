# 文档索引

这套 UI 库的踩坑记录与设计说明都在这里。**新增文档也放这个目录**，
不要散落到 `ui/` 下——代码目录只放代码。

| 文档 | 内容 |
|---|---|
| [PORTING.md](PORTING.md) | 把 `ui/` 抽出去复用时要知道的边界：什么属于库、什么属于宿主、窗口层要提供什么 |
| [PERF_PITFALLS.md](PERF_PITFALLS.md) | **性能踩坑清单**：每帧 ≤3ms 相关的十一条坑，含症状/根因/改法/实测数字，以及"3ms 花在哪"的定位流程 |
| [RENDER_CACHE.md](RENDER_CACHE.md) | 渲染缓存与脏区：两条绘制路径、局部坐标缓存、滚动整段平移重放、预热、每帧 3ms 绘制预算 |
| [TEXT_INPUT.md](TEXT_INPUT.md) | 单行/多行输入框：布局、滚动、选区、撤销栈、TSF 对接 |
| [TSF_IME.md](TSF_IME.md) | IME 链路：`ITextStoreACP` 最小实现、候选窗定位、`GetTextExt` 与插入符对齐 |

## 先看哪份

- 只想知道"为什么这帧 3ms" → [PERF_PITFALLS.md](PERF_PITFALLS.md)。
- 想知道缓存/脏区是怎么设计的 → [RENDER_CACHE.md](RENDER_CACHE.md)。
- 想把库搬走复用 → [PORTING.md](PORTING.md)。

## 相关的硬性约定

项目铁律（含每帧绘制 ≤3ms、禁止同步输出流）在仓库根的 [AGENTS.md](../AGENTS.md)。
提交前照那份自查。
