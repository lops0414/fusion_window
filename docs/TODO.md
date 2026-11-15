# TODO / 未完成事项（2026-11-16 更新）

> 本文件只记录**仍未完成**与**本轮已完成**的关键事项，避免下次接手重新考古。
> 历史快照细节已归档到 `docs/RULES_ARCHIVE.md` 与 git 历史。

## 0. 当前构建入口

| 项 | 值 |
|---|---|
| 生成器 | `Visual Studio 18 2026`（MSBuild） |
| 编译器 | MSVC 19.52 / toolset 14.52 |
| Release | `cmake --build build --config Release --parallel` |
| Debug | `cmake --build build --config Debug --parallel` |
| 输出 | `build\Release\*.exe` / `build\Debug\*.exe`（各 39 个） |

- `CMakePresets.json` / `build.ps1` / `Directory.Build.rsp` 均已删除；根目录只留
  `.gitignore`、`AGENTS.md`、`CMakeLists.txt`。
- 曾试过 Ninja Multi-Config，因 Ninja+MSVC 需要 VS 开发环境而未采用，已回退 VS 生成器；
  结论记录在 `docs/BUILD_PERF.md`。

## 1. 本轮已完成（2026-11-16）

- **R26 动画容量**：槽池/队列改为可增长（页表 + free-list + 无界 deque），删除固定
  256/250/16 上限；新增 `softLimit`/`peakTrackBytes`；5000 并发实测
  `active=5000 rejected=0 over=0 pass=1`（`artifacts/selftest/animation_capacity.txt`）。
- **R36 `laneDraws=0`**：根因是测试的 5s 窗口内条没有动画（静止 held-hover），
  已改为窗口内每 900ms 切换 hover；`laneDraws>0` 且内容层 `rebuilds=0`
  （`artifacts/selftest/scrollbar_layer.txt`）。
- **中文乱码清零**：全仓按行回滚 UTF-8↔cp936 双向误解，补回丢字节；
  `python tools/check_encoding.py` 必须 0 命中（规则见 `docs/ENCODING.md`）。
- **删除 `src/fusion_impl.cpp`**：非 inline 定义并入 `include/export/fusion.core.cppm`
  purview；`src/` 只允许 `demo/ gallery/ tests/` 三个目录。

## 2. 仍未完成

1. **同一进程双窗口**：`platform/ui_window.hpp` 的 `WindowState` 与
   `UiWindowLoop::Instance()` 仍是进程级单例；R31 的真实双窗口验收未过
   （`multi_app.txt` 只验证了两个 runtime）。
2. **横向滚动 Lane**：`scrollbar_horizontal.txt` 仍是 `laneCreated=0`；
   横滚本身（`scrollX` 偏移、内容宽、横条）已可用，Lane 自动接管待接。
3. **R1 性能数字陈旧**：架构重构后未重测「静止 / 滚动 / 切页」三态。
4. **Debug 全量**：本轮只增量编过部分 Debug target，未跑全量 39 exe。
5. **`split_accept.txt` 偶发 `pass=0`**：需在干净 HEAD 上复跑并归因（环境还是回归）。
6. **`ui_scrollbar_controls_test` 的 R36 静态段断言**：现在量的是「有动画的 5s」；
   若后续改回静止窗口，需要同时改断言口径（见 `docs/SCROLLBAR.md`）。
7. **R4 mutex 欠账已清（2026-11-16）**：`TransitionPump::driverMutex_`、`App::sceneMutex_/sceneCv_`
   以及原清单中的 `host scheduleMutex_`、`animation_backend slotMutex_/requestsMutex_/finishEventsMutex_`、
   `font_registry mutex_`、`ui_component static mutex`、`demo.cpp` 两个 snapshot mutex 全部移除。
   animation 三个结构改为真无锁：slot 页表 RCU（atomic/CAS + retired 链）、freeSlots 原子栈、
   requests/finish 无锁 MPSC 批量栈 + 单消费者 Drain；host 调度改为组件 `scheduledDeadlineNs` 原子字段
   + 渲染线程扫描取最早。font 改每线程 TextFormat 缓存（代际失效）、component 改成每线程诊断流、
   demo snapshot 改成原子字段/双缓冲、scene_graph 发布门用 atomic_flag wait、
   TransitionPump driver 归渲染线程独占、App scene 握手用 atomic<bool> wait/notify。
   - 线程矩阵：`animate` 任意线程 CAS push、`Pump` 单消费；slot 页表读 acquire/写 CAS release；
     schedule 任意线程 atomic store、渲染线程 acquire load。最坏阻塞 = 0（animation/host）。
   - **R4 白名单**：只允许 `text_input.hpp` 的 `textMutex_`/`std::shared_mutex` 与 TSF `callMutex_`。
   - **验收口径**：`git grep -n "std::mutex|scoped_lock|lock_guard|unique_lock|condition_variable" -- include src`
     只剩上述白名单；`ui_gallery`/`ui_animation_test`/`ui_scrollbar_controls_test`/`ui_transition_test` 全 exit=0。

8. **启动第 2 个计数帧偶发超 3ms（用户决定先记账，不继续追 10/10）**：
   修前 4.6–6.9ms（`Show` 时 `InvalidateRenderCachesForTheme` 导致 14 个 TextBlock `#2` 全量重录）；
   修后 10 连跑 9/10 达标、1/10 = 3.267ms，约 10% 偶发；`manyPeakMs` 0.5–1.1ms 未退步。
   已做：去掉 Show 后无条件清缓存、第 2 次 Present 后再 Show；剩余偶发属首个可见帧
   D2D/DWM 绑定尾差，先记账。
9. **R50 idle 口径不一致（用户决定先记账）**：`ui_gallery` 的 idle 探针走环境变量
   `FUSION_GALLERY_IDLE_PROBE`，而 R50 写的是“所有 `ui_*_test`/`ui_gallery` 支持 `--idle N`”；
   按 `--idle 3` 调用会挂住（180s 超时）。要么给 gallery 补 `--idle N` 统一入口，要么改 R50 措辞，
   本轮不动。

## 3. 验收命令

```powershell
python tools/check_encoding.py                 # files with mojibake: 0
cmake --build build --config Release --parallel
build\Release\ui_gallery.exe --auto --exit-after-tests
build\Release\ui_animation_test.exe --auto --exit-after-tests
build\Release\ui_scrollbar_controls_test.exe --auto --exit-after-tests
```
