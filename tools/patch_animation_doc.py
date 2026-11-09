p = r'D:\contribute\fusion_window\docs\ANIMATION_API.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
t = t.replace('\r\n', '\n')

old_a = "- `Seek` 不做（§9）；`reverse()` 不做（等价能力=新动画从当前值到目标，见 §6）。"
new_a = "- `Seek` 不做（§9）；`reverse()` **v1 必须有**（语义见 §1.6）。"
assert t.count(old_a) == 1
t = t.replace(old_a, new_a)

anchor = "## 2."
assert t.count(anchor) == 1
sec = """### 1.6 `reverse()`（v1 必须实现）

- 语义：**不做时间反演**（UIAnimation storyboard 不支持倒放）；`reverse()` = 以**当前值**为起点，
  把原关键帧**反序展开**、用剩余时长构造一条新 storyboard。观感等价于 JS `reverse()`。
- 可多次调用：正向 50% 调 `reverse()` → 单调回到起点；再调一次 → 又朝终点走。**不许从 0 重启**。
- `reverse()` 期间 `cancel()` 仍冻结当前值；`finished` 照常恰好一次（以最后一次反向结束为准）。
- 与 `direction=Reverse` 的区别：后者是"整段从终点往起点播"，`reverse()` 是"从当前时刻改向"。
- 验收：正向 t≈50% → `reverse()` → 首帧值 = 反向前值（差 ≤0.01），此后单调下降；再 `reverse()` 单调上升。

"""
t = t.replace(anchor, sec + anchor)

old_c = "| `Seek(t)` / 运行期 `playbackRate` / `reverse()` | storyboard 不支持 seek；等价能力=新动画从当前值到目标 |"
new_c = "| `Seek(t)` / 运行期 `playbackRate` | storyboard 不支持 seek；等价能力=重建 storyboard |"
assert t.count(old_c) == 1
t = t.replace(old_c, new_c)

out = (b'\xef\xbb\xbf' if bom else b'') + (t.replace('\n', '\r\n') if crlf else t).encode('utf-8')
open(p, 'wb').write(out)
print('reverse() section added')