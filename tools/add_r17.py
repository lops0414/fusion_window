p = r'D:\contribute\fusion_window\AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
t = t.replace('\r\n', '\n')

r17 = """
## R17 — 必须补齐 shadcn 类热门控件：**TreeView / SpinButton / DatePicker / ColorPicker**

当前控件集缺这四类，属于"库不完整"，不是可选项。四个都必须是 **facade（公开 API）+ `Property`**、
**真实窗口验收**、**参与命中（R15）**，禁止只做 detail 内部件。

### 17.1 通用要求（四个控件都适用）
- 公开 facade：`ui::TreeView` / `ui::SpinButton` / `ui::DatePicker` / `ui::ColorPicker`，构造即 `Add<T>`；
  状态一律 `Property`（`expanded`/`value`/`date`/`color` 等），动作带括号（`expand()`/`stepUp()`）；
- **键盘可达**：方向键/Enter/Space/Esc/Tab 全部定义；焦点环可见；禁用态不可交互；
- **动画**：展开/收起、弹层开合走 `AnimateSlot`/`transition`（90–180ms），遵守 R7 同 alpha、不许瞬变；
- **命中**：行/按钮/滑块命中必须走 `HitTest`/`LocalPoint`（R15），滚动/动画/弹层中同样准确；
- **弹层**：DatePicker/ColorPicker 的浮层走 `Popup` lane（压诊断、点外部/Esc 关闭、Esc 逐级）；
- **DPI/主题**：所有尺寸按 DPI 缩放，颜色取主题（不写死）。

### 17.2 TreeView
- 数据：`ui::TreeNode { std::wstring text; std::wstring id; bool hasChildren; }`；
  `tree.AddNode(parentId, node)` / `tree.RemoveNode(id)` / `tree.Clear()`；
- 行为：展开/收起（动画）、单选 + 可选多选、`Property<std::wstring> selectedId`、`OnSelectionChanged`；
  可选复选框（三态：勾/半勾/空）；键盘：上下移动、左右展开收起、Enter 选择；
- 规模：**1 万节点虚拟化**（只排可见行），滚动 60Hz、`over=0`；节点增删走帧边界合并（R4）；
- 验收：展开 10 层、折叠父节点子树隐藏、键盘全路径、1 万节点滚动 `over=0`、命中随滚动正确。

### 17.3 SpinButton（Up-Down 微调）
- API：`SpinButton{ min, max, step, value, wrap, decimals }`；`Property<double> value`；
  `stepUp()/stepDown()`、`OnValueChanged`；
- 行为：上下按钮（按住**长按连续步进**，加速曲线：500ms 后 3×）、键盘 Up/Down/PageUp/PageDown/Home/End、
  直接键入数字（内嵌 `TextInput`，失焦/Enter 提交、非法输入回退旧值）、到达边界时禁用对应按钮；
- 动画：按钮 press 反馈、数值变化时文本 `transition`（80–120ms）；命中与 R15 一致；
- 验收：步进精度（0.1 步长不出浮点毛刺）、长按 2s 连续、边界 clamp/wrap、键盘全路径、非法输入回退。

### 17.4 DatePicker
- API：`DatePicker{ .mode = Date|DateTime, .min, .max, .firstDayOfWeek }`；`Property<ui::Date> date`；
  `Open()/Close()`、`OnDateChanged`；
- 行为：文本框（可键入 `YYYY-MM-DD` 并校验，非法回退）+ 日历弹层（月/年切换、今天、清除）；
  min/max 置灰；键盘：方向键选日、PageUp/Down 换月、Enter 提交、Esc 取消；
- 动画：弹层 140–180ms 淡入缩放，与 R7 一致；弹层压诊断；点外部关闭；
- 验收：跨月/跨年选择正确、min/max 置灰、键盘全路径、键入非法日期回退、弹层 Esc/点外关闭、60Hz。

### 17.5 ColorPicker
- API：`ColorPicker{ .mode = RGB|HSV|Both, .alpha }`；`Property<ColorF> color`；`OnColorChanged`；
- 行为：色块预览 + 饱和度/明度面板 + 色相滑块 + alpha 滑块 + hex 输入（`#RRGGBB`/`#AARRGGBB`，走 R16 的 `ui::rgba`）；
  最近使用色 6–8 个；键盘：Tab 切分区、方向键微调（±1，Shift ±10）；
- 动画：滑块 thumb 拖动跟手、弹层 140–180ms；命中用 `LocalPoint`；
- 验收：hex 输入解析/格式化一致（往返相等）、HSV↔RGB 转换误差 ΔE ≤1、alpha 合成正确、键盘微调、弹层关闭路径。

### 17.6 画廊与文档
- `ui_gallery` 增加 4 页（或并入现有分类），每页有可交互示例 + 状态显示；`pages` 计数随之更新；
- `docs/API_DESIGN.md` 增"控件目录"一节，列出 shadcn 对照表（已有/新增/未做）；
- 每个控件的验收输出落 `artifacts/selftest/`（文本），截图/录屏落 `artifacts/<控件>/`（gitignore）。
"""

if '## R17 —' not in t:
    t = t.rstrip('\n') + '\n' + r17
    out = (b'\xef\xbb\xbf' if bom else b'') + (t.replace('\n', '\r\n') if crlf else t).encode('utf-8')
    open(p, 'wb').write(out)
    print('R17 added, bytes =', len(out))