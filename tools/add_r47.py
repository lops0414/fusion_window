p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r47 = """
## R47 — 弹层必须有 shadcn 的**柔和阴影**与统一表面（禁止只有 1px 边框的"白板"）

- **事故**：Select/Combobox 的候选列表只有描边、没有阴影，浮起感缺失，比 shadcn 示例"违和"。
- **表面规格**（所有弹层：Select/Combobox/DropdownMenu/ContextMenu/Popover/Command/DatePicker/Tooltip）：
  1. 背景 `tokens.popover`、**1px `tokens.border`**、圆角 **8**（菜单/弹层）、内边距 **4**；
  2. **阴影**：`D2D1Shadow` 效果（blurRadius 8、offsetY 2、alpha 0.10 light / 0.16 dark），
     面板外扩 ≥12DIP 画阴影，**不许被 Lane/swapchain 边界裁掉**（Layer bounds 含阴影区）；
  3. 列表项：h32、左右 padding 8、圆角 4、hover/选中 `accent`；选中右侧 `check`；
  4. 与锚点间距 4DIP；阴影不参与命中（命中仍按面板矩形）。
- **禁止**：仅 1px 边框无阴影；用多层实心矩形冒充模糊；阴影被裁一半；暗色用亮色阴影。
- **验收**：`artifacts/selftest/popup_surface.txt`：
  `popup_surface radius=8 border=1 shadowBlur=8 offsetY=2 alpha=0.10/0.16 clipped=0 items=32 pass=1`
  + light/dark 各一张弹层裁剪图（可见阴影渐变，取面板外 12px 环的像素证明非纯背景）。
"""

if '## R47 —' not in t:
    t = t.rstrip('\n') + '\n' + r47
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R47 added, bytes =', len(t.encode('utf-8')))