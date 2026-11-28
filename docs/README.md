# 文档索引

这套 UI 库的踩坑记录与设计说明都在这里。**新增文档也放这个目录**，
不要散落到 `ui/` 下——代码目录只放代码。

| 文档 | 内容 |
|---|---|
| [FRAME_SCHEDULING.md](FRAME_SCHEDULING.md) | **渲染循环**：要不要画 / 何时醒 / 画多久三个问题，`HasPendingFrameTicks` 到底在干什么、代价多少，以及到点事件的 `std::multimap` 调度 |
| [PORTING.md](PORTING.md) | 把 `ui/` 抽出去复用时要知道的边界：什么属于库、什么属于宿主、窗口层要提供什么 |
| [PERF_PITFALLS.md](PERF_PITFALLS.md) | **性能踩坑清单**：每帧 ≤3ms 相关的二十条坑，含症状/根因/改法/实测数字，以及"3ms 花在哪"的定位流程 |
| [RENDER_CACHE.md](RENDER_CACHE.md) | 渲染缓存与脏区：两条绘制路径、局部坐标缓存、滚动整段平移重放、预热、每帧 3ms 绘制预算 |
| [WINDOW_LAYER.md](WINDOW_LAYER.md) | 窗口层：合成顺序（交换链在最底、标题栏层在宿主层之下）、三个必需的配置位 |
| [MARKDOWN_ACCEPTANCE.md](MARKDOWN_ACCEPTANCE.md) | **最终验收**：用本库公开 API 拼一个 Markdown 渲染编辑器（含能力缺口清单：SizeHint、富文本 run） |
| [FREECELL_ACCEPTANCE.md](FREECELL_ACCEPTANCE.md) | **终极验收 2**：用本库拼空当接龙（需要拖拽事件 + 自由布局/Overlay） |
| [CANVAS.md](CANVAS.md) | Canvas 控件：与 Web Canvas 2D 一比一对齐的接口、Composited/Swapchain 两种渲染模式与解耦图层 |
| [LAYERS.md](LAYERS.md) | Layer 模型：窗口=Layer 0、Swapchain Canvas=Layer、控件可放到任意 Layer、跨层命中/拖拽/预算/销毁顺序 |
| [HEADLESS.md](HEADLESS.md) | 无头模式（**产品能力，非测试手段**）：不建窗口离屏渲染成一帧图片、虚拟时钟；**验收仍必须真实窗口** |
| [EVENTS.md](EVENTS.md) | 事件订阅：对齐 Web DOM 的指针/焦点/键盘/滚轮事件矩阵、冒泡与消费语义、线程与生命周期 |
| [ARCHITECTURE_V2.md](ARCHITECTURE_V2.md) | **架构 v2 重大变更论述**：分层/所有权/属性管线/事件管线/Layer/边框/Canvas/无头/预算/迁移阶段/风险 |
| [THREADING.md](THREADING.md) | 线程模型：**多线程跨线程操作 GUI 是基底**、线程契约矩阵、回调线程规则、反模式 |
| [TEXT_INPUT.md](TEXT_INPUT.md) | 单行/多行输入框：布局、滚动、选区、撤销栈、TSF 对接、caret 闪烁 |
| [SURFACE_STYLE.md](SURFACE_STYLE.md) | 控件的"表面"：逐边边框宽度/颜色、逐角圆角、逐边内边距，`SurfaceViewport`/`FillSurface`/`DrawSurfaceBorder` |
| [TSF_IME.md](TSF_IME.md) | IME 链路：`ITextStoreACP` 最小实现、候选窗定位、`GetTextExt` 与插入符对齐 |
| [TSF_MIRROR_PLAN.md](TSF_MIRROR_PLAN.md) | **单所有者镜像改造三步走**：storeText_ + op 信箱 → 快照发布 → 撤销栈收编，含每步验收门槛与回滚策略 |
| [TSF_CHAIN_V2.md](TSF_CHAIN_V2.md) | **TSF 输入链路 v2 设计论证**：对标 Chromium 的单写者模型、锁协议、通知批处理，附子代理对抗评审结论 |
| [CONSOLE.md](CONSOLE.md) | 附加控制台的静默最小化 |
| [DIAGNOSTICS.md](DIAGNOSTICS.md) | 断言与运行期诊断（`aver::verify`）的使用规范 |

## 先看哪份

- 只想知道"为什么这帧 3ms" → [PERF_PITFALLS.md](PERF_PITFALLS.md)。
- 想知道"为什么没动画也不停帧 / 该动的不动" → [FRAME_SCHEDULING.md](FRAME_SCHEDULING.md)。
- 想知道缓存/脏区是怎么设计的 → [RENDER_CACHE.md](RENDER_CACHE.md)。
- 想改窗口合成（标题栏、子窗口、DComp） → [WINDOW_LAYER.md](WINDOW_LAYER.md)。
- 想把库搬走复用 → [PORTING.md](PORTING.md)。

## 相关的硬性约定

项目铁律（含每帧绘制 ≤3ms、禁止同步输出流）唯一来源是 [RULES_ARCHIVE.md](RULES_ARCHIVE.md) 的「现行规则 R0–R61」；根目录 [AGENTS.md](../AGENTS.md) 只有两行入口。接手先看 [HANDOFF.md](HANDOFF.md)。
提交前照那份自查。

构建/模块底座：生成器与 `import std;` 的口径见 [BUILD_PERF.md](BUILD_PERF.md) §0，2026-11-28 的 std 底座改造（C++23 + `import std;`，为什么会换 Ninja、CRT 宏怎么处理）见 [MODULE_STD.md](MODULE_STD.md)。
