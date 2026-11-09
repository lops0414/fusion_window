p = r'D:\contribute\fusion_window\docs\ANIMATION_API.md'
lines = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n').split('\n')

# 1) 找到提到 reverse() 的 timing 行并改写
done1 = False
for i, line in enumerate(lines):
    if line.startswith('- `Seek`') and 'reverse()' in line:
        lines[i] = '- `Seek` 不做（§9）；`reverse()` **v1 必须有**（语义见 §1.6）。'
        done1 = True
        break

# 2) 删除"不做"表里的 reverse 行
done2 = False
for i, line in enumerate(lines):
    if line.startswith('| `Seek(t)`') and 'reverse()' in line:
        lines[i] = '| `Seek(t)` / 运行期 `playbackRate` | storyboard 不支持 seek；等价能力=重建 storyboard |'
        done2 = True
        break

# 3) 在 "## 2." 之前插入 §1.6
sec = """### 1.6 `reverse()`（v1 必须实现）

- 语义：**不做时间反演**（UIAnimation storyboard 不支持倒放）；`reverse()` = 以**当前值**为起点，
  把原关键帧**反序展开**、用剩余时长构造一条新 storyboard；观感等价于 JS `reverse()`。
- 可多次调用：正向 50% 调 `reverse()` → 单调回到起点；再调一次 → 又朝终点走。**不许从 0 重启**。
- `reverse()` 期间 `cancel()` 仍冻结当前值；`finished` 恰好一次（以最后一次反向结束为准）。
- 与 `direction=Reverse` 的区别：后者是整段从终点往起点播；`reverse()` 是从当前时刻改向。
- 验收：正向 t≈50% → `reverse()` → 首帧值 = 反向前值（差 ≤0.01），此后单调下降；再 `reverse()` 单调上升。

"""
done3 = False
for i, line in enumerate(lines):
    if line.strip() == '## 2.':
        lines.insert(i, sec)
        done3 = True
        break

open(p, 'w', encoding='utf-8', newline='\n').write('\n'.join(lines))
print('done1', done1, 'done2', done2, 'done3', done3)
print('lines', len(lines))