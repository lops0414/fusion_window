p = r'D:\contribute\fusion_window\AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
t = t.replace('\r\n', '\n')

r18 = """
## R18 — 主体必须**严格 1:1 对齐 shadcn/ui 设计稿**（token / 几何 / 像素）

- **设计源**：`docs/@shadcn_ui - Design System (Community).fig`（Figma 导出包）+ 官方默认 token；
  完整 token / 几何表见 `docs/SHADCN_DESIGN.md`（**唯一规范**，组件源码不得自定数值）。
- **Token 唯一来源 `ui::ThemeTokens`**（light/dark）：
  `background #FFFFFF / #09090B`、`foreground #09090B / #FAFAFA`、`primary #18181B / #FAFAFA`、
  `primary-foreground #FAFAFA / #18181B`、`secondary|muted|accent #F4F4F5 / #27272A`、
  `muted-foreground #71717A / #A1A1AA`、`destructive #EF4444 / #7F1D1D`、`border|input #E4E4E7 / #27272A`、
  `ring #A1A1AA / #D4D4D8`；组件**禁止硬编码 `#RRGGBB`**（token 文件除外）。
- **字体**：Inter（回退 `Segoe UI` / `Microsoft YaHei`），走 R16 的 `FontRegistry`；字号阶梯
  12/14/16/18/20/24/30/36，正文 400、按钮 500、标题 600。
- **几何**（必须一致）：Button h36/px16、Input h36/px12、Card p24/圆角 12/1px 边框 + sm 阴影、
  Badge h22、Checkbox 16、Switch track 24×44、Dialog 圆角 12/遮罩 `rgba(0,0,0,.8)`、
  Popover 圆角 8 + md 阴影；圆角阶梯 4/6/8/12/full；间距 4px 网格。
- **状态/变体齐全**：Button 六变体四尺寸、Input 五态（含 focus ring 与 error）、Badge 四变体、
  Alert 四语义、Card 五槽位；**focus-visible** 才显示 ring（鼠标点击不显示）；hover 90–120ms、
  弹层 140–180ms（R7），禁止瞬变。
- **像素验收（硬口径）**：
  1. `ui_gallery` 新增 **"shadcn parity" 页**，每组件按 token 渲染在固定原点；
  2. 几何：bbox 逐边与参考裁剪图误差 **≤1px**（100% DPI；200% 按 2×）；
  3. 颜色：填充/边框/文字与 token **逐字节相等**（抗锯齿像素除外）；
  4. 圆角：4 点采样误差 ≤1px；文字行高/基线误差 ≤1px（字形栅格掩码可豁免，bbox 必须一致）；
  5. 每组件给 **light / dark / focus 三张裁剪图 + diff 像素数**，达标 = 0（文字抗锯齿掩码除外）；
  6. `grep` 组件源码无硬编码十六进制与 `Segoe UI`；
  7. 中文允许行高 +1px，但必须在 diff 报告单列。
- **落地顺序**：`ThemeTokens` → Button/Input/Card/Badge/Alert → Dialog/Popover/Dropdown/Toast →
  parity 页 + `tools/shadcn_parity.py` diff 工具 → 新控件（R17）从一开始按表实现。
- **例外**：任何偏离必须登记到 `docs/SHADCN_COVERAGE.md` 并写明理由，否则不合格。
"""

if '## R18 —' not in t:
    t = t.rstrip('\n') + '\n' + r18
    out = (b'\xef\xbb\xbf' if bom else b'') + (t.replace('\n', '\r\n') if crlf else t).encode('utf-8')
    open(p, 'wb').write(out)
    print('R18 added, bytes =', len(out))