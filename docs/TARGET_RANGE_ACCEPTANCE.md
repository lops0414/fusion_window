# 极简打靶场（`ui_target_range`）—— 动画 API 验收示例

用"移动目标 + 点击命中"把动画 API 的**每条特性**都用上，既是玩法也是验收。
实现只用公开 facade/`ui::animate`，**禁止 `detail::`**。

## 1. 画面与玩法

- `Canvas` 背景 + N 个圆形目标（`TargetControl`：圆角矩形、边框、中心数值）。
- 目标沿轨迹动画移动；鼠标点击命中 → 目标旁弹出 `+1` 文本（跟随目标，淡入缩放后淡出）。
- 命中后：边框闪 `#C42B1C` → 300ms 回到主题色；目标缩放弹一下；**整轮速度加快**（`duration ×= 0.92`，下限 120ms，**从当前值接续**，不跳变）。
- HUD：命中 / 失误 / 连击 / 当前速度；数值变化带弹跳动画。
- 顶部：轨迹下拉（6 套）、`reduced-motion` 复选、重新开始按钮。

## 2. 轨迹（每套覆盖不同特性）

| 轨迹 | 驱动 | 覆盖 |
| --- | --- | --- |
| Lissajous | `x/y` + `iterations=kForever` | 多关键帧、循环 |
| Bounce | 多段关键帧 + 每段不同 easing | 分段 easing（EaseIn 落 / EaseOut 弹） |
| Figure-8 | `translate` + `rotate` | 纯视觉通道（不重排） |
| Spiral | `x/y` + `scale` 同步 | 布局+视觉混合 |
| PingPong | `direction=Alternate` + 端点 `reverse()` | 反向从当前进度 |
| Steps | `StepsCurve()` | 阶跃语义 |

轨迹参数带 `seed`，同 seed 可复现。

## 3. 必须覆盖的 API 特性

| 特性 | 用法 |
| --- | --- |
| 任意 `Property` 可动画 | `x/y`、`preferredWidth/Height`（布局）；`opacity/translate/scale/rotate`（视觉）；`borderColor`（颜色） |
| 多关键帧 | Bounce 分段；生成器按轨迹产点 |
| timing 全家桶 | `delay` 错峰入场、`iterations` 循环、`Alternate` 来回、`fill` |
| 真无限循环 | `iterations=kForever`（api/2 起原生 `RepeatBetweenKeyframes`，不再 4 轮近似/Rejected） |
| easing 全家桶 | 5 种预设 + `CubicBezier` + `Steps` 各用一条轨迹 |
| `reverse()` | PingPong 端点改向；命中后反向逃逸 |
| `cancel()` 冻结 | 暂停 → 全部 `cancel()` 值冻结；继续 → 从当前值重新 `animate()` |
| `finish()` | 命中后跳终值再重生 |
| `progress/finished` | 进度环读 `progress`；`OnFinish` 触发重生 |
| `AnimationGroup` | 一次生成 5 目标，`stagger` 交错入场；幽灵拖尾 |
| reduced-motion | 勾选后动画只落终值，HUD 仍可玩 |
| owner 生命周期 | 关窗时目标动画全部 `DetachOwner`，track 归零 |
| R15 命中同步 | 运动中点当前位置命中、点上帧位置不中 |
| 动态删除目标 | `Container::Remove(facade)` / `Clear()`：命中后目标消失、同帧不可命中（api/2 起可用，见 `docs/LIFECYCLE.md`） |
| R1 性能 | 64 目标 60Hz，`over=0`、`perf.log` |

## 4. 扩展玩法

- 连击/倍率（×2/×3），HUD 数字弹跳；
- 点空 → 目标 translate 抖动、失连击；
- 目标跑满一圈未中 → 缩小淡出后重生；
- 幽灵拖尾：2 个低透明度副本（`opacity` 动画）；
- 难度曲线：每 10 次命中目标 +1、速度 +8%；
- 暂停/继续演示 cancel 冻结 + 从当前值重启；
- 轨迹切换时用 `Steps`/`CubicBezier` 跑一小段做对照。

## 5. 验收（证据）

1. **R15**：运动中点当前像素位置 → 命中；点 200ms 前位置 → 不中（坐标 + 命中 id）；
2. **颜色**：命中瞬间边框取色 `#C42B1C`，300ms 后回主题色（两点取色）；
3. **速度**：命中 5 次后同一圈耗时 3000ms → ≤2200ms（时间戳 trace）；
4. **cancel/finish/reverse**：暂停后 3 帧冻结；reverse 50% 单调回落；finish 跳终值；
5. **reduced-motion**：trace 只有终值、无中间帧；
6. **生命周期**：关窗 <2s、活跃 track=0；
7. **性能**：64 目标 60Hz、`over=0`、`perf.log` 双配置落盘。

## 6. 落地顺序

1. 等动画 API 收口（P0 收尾 + R15 探针 + 9e/9f）；
2. 新增 `src/target_range.cpp` + CMake target `ui_target_range`；
3. 轨迹生成器（6 套 + seed）+ `TargetControl`；
4. 单目标跑通命中/颜色/计数 → 64 目标 + HUD + 难度曲线；
5. 按 §5 出证据。