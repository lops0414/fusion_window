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

# 1) docs/CANVAS.md 追加"接口清单（必须 1:1）"
p = os.path.join(root, 'docs', 'CANVAS.md')
t, bom, crlf = read(p)
section = """

## 接口清单（必须与 `CanvasRenderingContext2D` 1:1，缺一算失败）

### 变换（transformation）——**全部必须有**
| 成员 | 语义 |
| --- | --- |
| `getTransform()` | 返回当前变换矩阵（`DOMMatrix` 等价物，我们返回 `ui::Matrix3x2`） |
| `rotate(angle)` | 在当前矩阵上叠加顺时针旋转（弧度） |
| `scale(x, y)` | 叠加缩放 |
| `translate(x, y)` | 叠加平移 |
| `transform(a, b, c, d, e, f)` | 用参数矩阵多次叠加当前变换 |
| `setTransform(a,b,c,d,e,f)` / `setTransform(matrix)` | **重置为单位矩阵后再叠加**给定矩阵 |
| `resetTransform()` | 重置为单位矩阵 |

要求：所有绘制（路径、文本、图形、`Path2D`）都必须应用当前变换；
`save()/restore()` 必须保存/恢复变换、`globalAlpha`、`globalCompositeOperation`、裁剪、样式；
`getTransform()` 读到的必须是**当前生效**的矩阵（`setTransform` 后立刻一致）。

### 合成（compositing）——**全部必须有**
| 成员 | 语义 |
| --- | --- |
| `globalAlpha` | 0..1，默认 1.0；作用于所有绘制（含文本/图片/填充/描边） |
| `globalCompositeOperation` | 至少支持 `source-over`、`source-in`、`source-out`、`source-atop`、`destination-over`、`destination-in`、`destination-out`、`destination-atop`、`lighter`、`copy`、`xor`，默认为 `source-over` |

注意：
- `globalAlpha` 与 `globalCompositeOperation` 是**属性**（R29），不是 setter 方法；
- 二者必须参与 `save/restore`；
- `globalAlpha=0.5` 画两层重叠矩形，重叠区必须比单层更不透明（合成确实生效），
  `lighter`/`xor` 等模式要有像素级验证（同一场景在不同 mode 下 diff 非 0）。

### 其它必需成员（同样缺一算失败）
状态：`save()` / `restore()`
路径：`beginPath()` / `closePath()` / `moveTo()` / `lineTo()` / `bezierCurveTo()` / `quadraticCurveTo()` /
`arc()` / `arcTo()` / `rect()` / `roundRect()`
绘制：`fill()` / `stroke()` / `fillRect()` / `strokeRect()` / `clearRect()` / `clip()`
样式（属性）：`fillStyle` / `strokeStyle` / `lineWidth` / `lineCap` / `lineJoin` / `miterLimit` / `lineDashOffset`
线型方法：`setLineDash()` / `getLineDash()`
文本：`fillText()` / `strokeText()` / `measureText()`；属性 `font` / `textAlign` / `textBaseline`
图像：`drawImage()`（至少 `(image,dx,dy)` 与 `(image,dx,dy,dw,dh)` 两种重载）、`createImageData()`/`putImageData()` 可选
像素：`getImageData()` 可选（Swapchain 模式需要回读时再实现）
"""
if '接口清单（必须与' not in t:
    t = t.rstrip('\n') + '\n' + section
    write(p, t, bom, crlf)
    print('CANVAS.md API list added')

# 2) AGENTS.md 加 R48
p2 = os.path.join(root, 'AGENTS.md')
t2, bom2, crlf2 = read(p2)
r48 = """
## R48 — Canvas 接口必须与 `CanvasRenderingContext2D` **1:1 对齐，缺一算失败**

- `ui::Canvas` 的 `ctx` 必须完整实现 `docs/CANVAS.md`「接口清单」里的成员，**不允许"先做子集"**。
  用户明确点名的两组尤其不能缺：
  1. **变换**：`getTransform` / `rotate` / `scale` / `translate` / `transform` /
     `setTransform`（重置单位矩阵后再叠加）/ `resetTransform`；
  2. **合成**：`globalAlpha`、`globalCompositeOperation`（至少 11 种：`source-over` `source-in`
     `source-out` `source-atop` `destination-over` `destination-in` `destination-out`
     `destination-atop` `lighter` `copy` `xor`）。
- 语义要求：
  - 所有绘制（路径/文本/图形/图片）都应用**当前变换**；`setTransform` 后 `getTransform` **立即**一致；
  - `save()/restore()` 必须保存/恢复：变换、`globalAlpha`、`globalCompositeOperation`、裁剪、样式；
  - `globalAlpha` 与合成模式是**属性**（R29），不是 setter；
  - 裁剪（`clip`）必须参与变换（在变换后坐标系里裁剪）。
- 验收（真实窗口，逐项）：
  1. 变换：`translate(100,0)` 后同一 `fillRect(0,0,20,20)` 像素位置整体右移 100；`scale(2,2)` 尺寸翻倍；
     `rotate(π/2)` 正方形旋转后 bbox 交换；`setTransform` 三次叠加与 `transform` 三次叠加结果一致；
     `resetTransform` 后回到原点；
  2. `save/restore`：改 transform/alpha/composite/clip 后 restore，全部复位（逐项断言）；
  3. `globalAlpha`：0.5 的半透明矩形叠两层，重叠区比单层更深（给像素值）；
  4. `globalCompositeOperation`：同一场景在 `source-over` / `lighter` / `xor` / `destination-out`
     下产出的图像两两 diff 非 0（给 diff 数值）；
  5. 全部成员在 `ui_canvas_test` 里各至少被调用一次（可用编译期断言/用例清单），
     `grep` 清单里的成员名与实现一一对应。
"""
if '## R48 —' not in t2:
    t2 = t2.rstrip('\n') + '\n' + r48
    write(p2, t2, bom2, crlf2)
    print('R48 added')