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

# 1) AGENTS.md R32：把"验收改无头"整段改成"验收必须真实窗口"
p = os.path.join(root, 'AGENTS.md')
t, bom, crlf = read(p)
old = """- **验收不再依赖窗口**：像素级回归（截图比对）一律优先用无头出图，
  逐步替换 `artifacts/` 里"抓屏 + 要求窗口前台"的断言（R26 的根因就是窗口抓屏）。
- 无头模式照样计入 R15：`peakMs`/`wallPeakMs`/`over` 都要报；不许因为"不 Present"就不记账。
- 验收：`ui_hello --headless --out x.png` 与有窗口版本 pixel-diff ≤2/255；
  `gallery --headless --pages all` 出 17 张图；`app.Advance(60)` 与有窗口 1 秒 diff ≤2/255；
  日志断言无 HWND/DComp/swapchain 创建。"""
new = """- **验收必须用真实窗口，不许拿无头代替**（用户明确要求）：
  自检、压测、探针、像素比对、交互测试**一律跑真实 HWND + 真实 DComp/swapchain + 真实输入路径**。
  理由：很多 bug 只在真实窗口下出现——DWM 合成/边框/DPI 切换、输入法与 TSF 线程、
  焦点与前台门禁、Present 与垂直同步、窗口销毁顺序、`WM_NCHITTEST` 命中……
  无头模式**渲染路径不同**，会把这类 bug 全部掩盖掉。
  无头只作为**产品能力**（导出图片、无桌面环境生成素材）使用，**永远不能作为唯一证据**。
  允许的唯一用法是"真实窗口已经证明过的同一画面上，额外用无头产出一份素材"，
  且报告里必须写清"证据来自真实窗口运行"。
- 无头模式照样计入 R15：`peakMs`/`wallPeakMs`/`over` 都要报；不许因为"不 Present"就不记账。
- 无头自身验收：`ui_hello --headless --out x.png` 与有窗口版本 pixel-diff ≤2/255；
  `gallery --headless --pages all` 出 17 张图；`app.Advance(60)` 与有窗口 1 秒 diff ≤2/255；
  日志断言无 HWND/DComp/swapchain 创建。**这些只是无头功能的自测，不替代任何窗口验收。**"""
assert t.count(old) == 1, t.count(old)
t = t.replace(old, new)
write(p, t, bom, crlf)
print('R32 corrected: real-window testing mandatory')

# 2) docs/HEADLESS.md §5 改成"真实窗口为主"
p2 = os.path.join(root, 'docs', 'HEADLESS.md')
t2, bom2, crlf2 = read(p2)
old2 = """## 5. 验收（这是"能不能做无头"的判定）

1. `ui_hello --headless --out out.png` 能出图，且与有窗口版本同尺寸下 pixel-diff ≤2/255；
2. 无头跑**全部 17 页画廊**（`gallery --headless --pages all --out dir/`）：
   17 张图、无窗口、无前台要求，总耗时打印出来；
3. `Canvas` 两模式在无头下产出一致图像（复用 CANVAS §4 判据）；
4. `app.Advance(60)` 后的截图与"有窗口跑 1 秒"的截图 diff ≤2/255（虚拟时钟正确）；
5. 无头模式**不许**创建 HWND/DComp visual/swapchain（日志断言）；
   `peakMs` 仍记账、`over=0`；
6. 这套跑完后，`artifacts/` 里所有"窗口截图"类断言应逐步改成无头出图（不再碰用户桌面）。"""
new2 = """## 5. 验收口径：**真实窗口是唯一验收路径**，无头只是产品能力

> 用户明确：测试必须用真实窗口，不允许用无头测试代替——有些 bug 只在真实窗口下复现。

- **所有验收**（自检、压测、探针、像素比对、交互）**必须跑真实 HWND**：真实 DComp/swapchain、
  真实输入路径、真实 DWM 合成、真实 Present、真实焦点/前台门禁。
- **无头不是测试手段**。它只用于：导出图片、无桌面环境生成素材、以及"真实窗口已证明过的画面"
  额外产出一份素材（报告里必须注明证据来自真实窗口运行）。
- 为什么不能替代：以下问题在无头下**根本不会出现**——
  DWM 合成/边框/`WM_NCHITTEST`、DPI 切换与 resize、TSF/输入法线程交互、
  焦点与前台门禁（`scroll-not-swept` 假失败就是典型）、Present/垂直同步、
  窗口销毁顺序与 swapchain 释放、`DwmExtendFrameIntoClientArea` 的合成路径代价。
- 无头功能自身仍有自测（不替代窗口验收）：`ui_hello --headless --out out.png` 与有窗口版
  pixel-diff ≤2/255；`gallery --headless --pages all` 出 17 张；`Advance(60)` 与有窗口 1 秒 diff ≤2/255；
  日志断言无 HWND/DComp/swapchain 创建；`peakMs` 照记 `over=0`。"""
assert t2.count(old2) == 1, t2.count(old2)
t2 = t2.replace(old2, new2)
write(p2, t2, bom2, crlf2)
print('HEADLESS.md corrected')

# 3) README 描述校正
p3 = os.path.join(root, 'docs', 'README.md')
t3, bom3, crlf3 = read(p3)
t3 = t3.replace('| [HEADLESS.md](HEADLESS.md) | 无头模式：不建窗口离屏渲染成一帧图片、虚拟时钟、像素级回归不再依赖窗口 |',
                '| [HEADLESS.md](HEADLESS.md) | 无头模式（**产品能力，非测试手段**）：不建窗口离屏渲染成一帧图片、虚拟时钟；**验收仍必须真实窗口** |')
write(p3, t3, bom3, crlf3)
print('README corrected')