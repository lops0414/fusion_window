p = r'D:\contribute\fusion_window\AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
t = t.replace('\r\n', '\n')

r15 = """
## R15 — 动画中的元素，**命中区域必须与动画后的几何同步**（禁止用上一帧 bounds 命中）

- **问题**：元素在做位置/尺寸/变换动画时，渲染用动画值、命中却仍用静态 `bounds_`（或上一帧的 hit index），
  表现为"看着在动，点不到；点旧位置反而命中"。
- **要求**：
  1. 命中判定必须使用**当前帧提交后的几何**（`bounds`/`x`/`y`/`preferredWidth`/`preferredHeight` 以及动画中的
     `translate/scale/rotate`）；渲染用哪一帧的值，命中就必须用同一帧的值。
  2. 命中索引（`hitIndex`/z 排序表）必须在**帧首 commit 之后、输入派发之前**重建或按"几何版本号"失效；
     任何动画改变了几何的帧，都必须让索引失效，不许复用上一帧。
  3. 带变换的命中：先用控件的**逆变换**把指针映射回本地坐标再判 `bounds`；缩放/旋转后的可视区即命中区。
  4. 指针捕获（`CapturePointer`）期间：捕获者仍按其**当前**（动画中）几何判断移动/释放；捕获关系不因几何变化而丢失。
  5. 动画改变布局（`preferred*` 推动父/兄弟）时，被推动的兄弟控件同样要在**同一帧**内更新命中。
  6. 禁止"动画期间临时禁用命中"或"动画结束再恢复命中"这种取巧；也禁止只给静止态建索引、动画态用近似矩形。
- **验收**（真实鼠标 + 数值 trace，逐条给证据）：
  a) 让一个 Button 从 x=0 动画到 x=200（300ms）：在动画进行到 ~50% 时，按**当前渲染位置**点击 → 命中并触发 OnClick；
     按**起点位置**点击 → **不**命中；
  b) 尺寸动画（`preferredWidth/Height`）进行中，点击新尺寸边缘内部 → 命中；点旧边缘外 → 不命中；
  c) `translate`/`scale` 动画进行中，命中点随视口位置移动（截图 + 命中 id trace 对照）；
  d) 拖动一个正在动画的控件：捕获不断、跟手；动画与拖动同时改属性时的合成规则在文档里写明并一致；
  e) 动画结束后的命中与静止态完全一致（同一坐标点命中 id 相同）。
"""

if '## R15 —' not in t:
    t = t.rstrip('\n') + '\n' + r15
    out = (b'\xef\xbb\xbf' if bom else b'') + (t.replace('\n', '\r\n') if crlf else t).encode('utf-8')
    open(p, 'wb').write(out)
    print('R15 added, bytes =', len(out))