import re, pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\AGENTS.md')
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')

def replace_section(text, start, end, new):
    i = text.find(start); j = text.find(end, i + len(start))
    assert i != -1 and j != -1, (start, i, j)
    return text[:i] + new + text[j:]

r13 = """## R13 — Frameless 标题栏必须对齐 Win11 原生（三键/颜色/命中/截图）

- 三键必须字体图标（`Segoe Fluent Icons`，回退 `Segoe MDL2 Assets`）：`\\uE921/\\uE922/\\uE923/\\uE8BB`，
  尺寸 `SM_CXSIZE`，高度=标题栏高。
- 浅色：常态透明；最小化/最大化 hover `#E5E5E5`；关闭 hover `#C42B1C` + 图标 `#FFFFFF`；关闭按下 `#B22A1D`；
  深色按主题推导，不写死。
- hover/press 必须 100–150ms 渐变（从当前进度反向），只改 alpha/颜色，不触发重排。
- App 图标用 `HICON`，尺寸 `SM_CXSMICON`，命中 `HTSYSMENU`（单击/右键系统菜单，双击关闭）。
- NCHITTEST：`HTSYSMENU / HTMINBUTTON / HTMAXBUTTON / HTCLOSE / HTCAPTION / HTLEFT…`，只在 `platform/dwm.hpp` 判。
- `WM_NCCALCSIZE` 保留 DWM 阴影；`MARGINS{1,1,1,1}`；截图用 `DWMWA_EXTENDED_FRAME_BOUNDS` + `PrintWindow(2)`。
- 标题栏高度用 `StandardCaptionHeight(HWND)`（`AdjustWindowRectExForDpi` 后 `-rc.top-2`），禁止写死 32/36；
  验收打印 `dpi/rc.top/物理高度/DIP` 且 `caption_layout delta=0`。
- 验收：关闭键 hover 像素 `#C42B1C`/图标 `#FFFFFF`；t=0/t+80ms 渐变；命中表；图标单击系统菜单、双击 exit=0；
  抓图四周无窗口外像素；双配置绿、关窗 <2s。细节见 `docs/RULES_ARCHIVE.md`。

"""

r14 = """## R14 — `WindowFrame::System` 的 DWM 三键必须真正可点（回归红线）

- System 的 `WM_NCHITTEST` **先调 `DwmDefWindowProc`**；不回答才用 `DWMWA_CAPTION_BUTTON_BOUNDS` 实际矩形
  三等分兜底（**禁止** `SM_CXSIZE` 估算）。
- System 三键命中时 `WM_NCLBUTTONDOWN/DBLCLK` 必须 `break` → `DefWindowProc`（系统执行 close/max/min），
  禁止走 TitleBar 控件路由或 `SetCapture` 空转。
- `WM_NCMOUSEMOVE/LEAVE` 在 System 下必须转发 `DefWindowProc`（否则无 hover）；Frameless 才自绘。
- 菜单命中带右边界夹到三键左边界，三键区永远优先；这些路径只在 `platform/` 实现。
- 验收：命中 `HTCLOSE/HTMAXBUTTON/HTMINBUTTON/HTCAPTION` 表格；最大化两次 `IsZoomed False→True→False`；
  最小化 `IsIconic=True`；关闭 exit=0 且 <2s；band 空白可拖、菜单可开。

"""

r29 = """## R29 — 终极验收：`ui_regedit` 功能 1:1 对标 regedit + 读取真实注册表

- **必须真实**：Win32 Registry API（`RegOpenKeyEx/RegEnumKeyEx/RegEnumValue/RegQueryValueEx/RegSetValueEx/
  RegCreateKeyEx/RegDeleteKeyEx/RegDeleteValue`），支持 64/32 位视图；**禁止 mock/假树/JSON 快照**；
  大键按 R21 虚拟化 + 游标增量枚举。
- **功能对拍**：五根键懒加载、名称/类型/数据三列与格式化（DWORD/QWORD/BINARY/EXPAND_SZ/MULTI_SZ/NONE）、
  地址栏、新建项/值、F2 改名、Delete（子项确认）、双击编辑（字符串/DWORD 10/16 进制/hex/MULTI_SZ）、
  F5 保留选中、Ctrl+F/F3 搜索、收藏夹、`.reg` 导入导出（UTF-16LE roundtrip）、只读模式、状态栏、多选删除。
- **UI 用我们自己的**：R21 虚拟化 + R24 统一 ScrollBar（含 R35 预留区）+ R25 可组合 Row + R22 SplitView +
  R19 主题 + R23 动效 + R16 字体；行高 28、列宽可拖。
- **安全**：默认只读；写入需显式开关（红色标识）；写前导出 `%TEMP%\\fusion_regedit_backup_<ts>.reg`；
  HKLM 二次确认；测试写只允许 `HKCU\\Software\\FusionWindow\\Regedit\\Sandbox`；asInvoker 不提权。
- **验收**：与 `reg.exe query /s` 对拍 0 差异（给 N/M）；`HKLM\\SOFTWARE\\Classes` 万级展开
  `p50≤17.5/p99≤20/over=0`；沙箱闭环真实落盘；导入导出 roundtrip；只读写入报错不崩；并发关窗 <2s；
  双配置 exit=0；`artifacts/selftest/regedit_parity.txt` + 截图 + 10s 录屏。
- 控件实战映射与逐项清单见 `docs/REGEDIT_ACCEPTANCE.md`。

"""

r30 = """## R30 — 终极验收目标只有三个：Markdown 编辑器、空当接龙、注册表编辑器

- **U1 Markdown**：`TextInput` 多行（R5）、富文本 run（R16）、`SplitView`（R22）、`ScrollArea`+`ScrollBar`
  （R24/R35）、IME、撤销/查找、1MB 文档虚拟化、主题；指标：输入 p50≤8ms/max≤30ms、1MB 滚动 `over=0`、
  `caretVis=1`、关窗 <2s。
- **U2 FreeCell**：拖拽（CapturePointer/4DIP/多指针/取消）、布局/z、发牌/移动/翻牌动画、撤销 ≥100 步、
  规则与 Windows FreeCell 对拍；指标：发牌 52 张 `p99≤18/drop=0/over=0`、回弹 ≤200ms、拖拽误差 ≤1px。
- **U3 regedit**：真实注册表（R29）、全控件实战、0 差异、万级展开、roundtrip。
- 其余程序（demo/gallery/canvas/target range/lifecycle/step8/font/theme/hitindex）是回归测试，不是终极目标；
  任何控件/框架改动后三个终极目标必须重跑。逐项清单见 `docs/ULTIMATE_ACCEPTANCE.md`。

"""

t = replace_section(t, '## R13 —', '## R14 —', r13)
t = replace_section(t, '## R14 —', '## R15 —', r14)
t = replace_section(t, '## R29 —', '## R30 —', r29)
t = replace_section(t, '## R30 —', '## R31 —', r30)
p.write_text(t, encoding='utf-8', newline='\n')
print('compacted bytes =', p.stat().st_size)
print('R35 present =', '## R35 —' in t, '| tail:', t.strip().splitlines()[-1][:60])