import os


def read(p):
    raw = open(p, 'rb').read()
    bom = raw.startswith(b'\xef\xbb\xbf')
    t = (raw[3:] if bom else raw).decode('utf-8')
    crlf = '\r\n' in t
    return (t.replace('\r\n', '\n') if crlf else t), bom, crlf


def write(p, t, bom, crlf):
    out = t.replace('\n', '\r\n') if crlf else t
    open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))


root = r'D:\contribute\fusion_window'

# 1) AGENTS.md: R32 headless
p = os.path.join(root, 'AGENTS.md')
t, bom, crlf = read(p)
r32 = """
## R32 — 无头模式（离屏渲染）是 Layer 架构的正式能力，不许当成"测试补丁"

- `ui::App` **必须支持 headless**：`AppOptions{ .headless = true, .size, .dpiScale, .timeStep }`，
  不创建 HWND / DComp visual / swapchain，渲染到离屏目标，`app.RenderFrame()` 出帧、
  `app.SaveFrame(path)` 存 PNG、`app.image` 取 RGBA8。
- **Layer 语义在无头下不变**：`layer.z` 决定合成顺序，各层渲到自己的离屏纹理再合成；
  `CanvasMode::Swapchain` 退化为"独立离屏层 + 合成"，**两种 Canvas 模式在无头下必须产出同一张图**
  （差 ≤2/255）。
- **虚拟时钟**：动画/caret/滚动的时间来源必须走 `app.now` / `app.timeStep`，由 `app.Advance(frames)` 推进；
  **禁止**控件内部直接取墙钟，否则无头截图不可复现。
- **验收不再依赖窗口**：像素级回归（截图比对）一律优先用无头出图，
  逐步替换 `artifacts/` 里"抓屏 + 要求窗口前台"的断言（R26 的根因就是窗口抓屏）。
- 无头模式照样计入 R15：`peakMs`/`wallPeakMs`/`over` 都要报；不许因为"不 Present"就不记账。
- 验收：`ui_hello --headless --out x.png` 与有窗口版本 pixel-diff ≤2/255；
  `gallery --headless --pages all` 出 17 张图；`app.Advance(60)` 与有窗口 1 秒 diff ≤2/255；
  日志断言无 HWND/DComp/swapchain 创建。
- 依据：`docs/HEADLESS.md`。
"""
if '## R32 —' not in t:
    t = t.rstrip('\n') + '\n' + r32
    write(p, t, bom, crlf)
    print('R32 added')

# 2) LAYERS.md 补一段无头
p2 = os.path.join(root, 'docs', 'LAYERS.md')
t2, bom2, crlf2 = read(p2)
if 'HEADLESS.md' not in t2:
    t2 = t2.rstrip('\n') + """

## 7. 无头模式（Layer 架构的直接产物）

Layer 把"渲染"和"present 到屏幕"解耦，所以可以**不建窗口**：每层渲到离屏纹理、按 z 合成成一张图。
`AppOptions{ .headless = true, .size, .dpiScale, .timeStep }` + `app.RenderFrame()/SaveFrame()`。
详见 `docs/HEADLESS.md`（R32）。这条同时解决"截图验收必须占用用户桌面"的老问题。
"""
    write(p2, t2, bom2, crlf2)
    print('LAYERS.md headless ref')

# 3) README 索引
p3 = os.path.join(root, 'docs', 'README.md')
t3, bom3, crlf3 = read(p3)
if 'HEADLESS.md' not in t3:
    lines = t3.split('\n')
    idx = next(i for i, l in enumerate(lines) if l.startswith('| [LAYERS.md]'))
    lines.insert(idx + 1, '| [HEADLESS.md](HEADLESS.md) | 无头模式：不建窗口离屏渲染成一帧图片、虚拟时钟、像素级回归不再依赖窗口 |')
    t3 = '\n'.join(lines)
    write(p3, t3, bom3, crlf3)
    print('README indexed HEADLESS')