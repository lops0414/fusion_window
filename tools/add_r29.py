p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r29 = """
## R29 — 终极验收：`ui_regedit` 必须**功能 1:1 对标 regedit + 读取真实注册表**

- **真实性（硬要求）**：必须用 Win32 Registry API（`RegOpenKeyEx/RegEnumKeyEx/RegEnumValue/RegQueryValueEx/
  RegSetValueEx/RegCreateKeyEx/RegDeleteKeyEx/RegDeleteValue`）读取**真实注册表**；
  支持 `KEY_WOW64_64KEY/KEY_WOW64_32KEY` 视图切换；**禁止 mock 数据/内置假树/只读 JSON 快照**。
  大键按 R21 虚拟化 + `RegEnumKeyEx` 游标增量枚举。
- **功能对拍**（与系统 regedit 一致，缺一不可）：五根键懒加载树、右列表 名称/类型/数据 三列、
  类型字符串与数据格式化（DWORD/QWORD/BINARY/EXPAND_SZ/MULTI_SZ/NONE）、地址栏跳转、新建项/值、
  F2 重命名、Delete 删除（含子项确认）、双击修改（字符串/十进制+十六进制 DWORD/hex 二进制/多行 MULTI_SZ）、
  F5 刷新保留选中、Ctrl+F/F3 搜索（项名/值名/数据，范围=分支/全表，结果双击跳转）、收藏夹（持久化到
  `HKCU\\Software\\FusionWindow\\Regedit\\Favorites`）、`.reg` 导入导出（UTF-16LE，roundtrip）、
  拒绝访问错误提示、状态栏（路径/子项数/值数/32-64 位）、菜单与快捷键（F2/F5/Delete/Ctrl+C/V）、值列表多选删除。
- **UI 必须是我们自己的风格**：R21 虚拟化树/表 + R24 统一 ScrollBar + R25 可组合 Row +
  R22 SplitView 分栏（比例持久化）+ R19 主题 + R23 动效 + R16 字体；视觉遵循 R18 token，不照抄 regedit 皮肤，
  但行高 28、列宽可拖、信息密度接近。
- **安全**：默认只读，写入需显式开关（状态栏红色标识）；写前自动导出
  `%TEMP%\\fusion_regedit_backup_<ts>.reg`；`HKLM` 写入二次确认；测试写操作**只允许**在
  `HKCU\\Software\\FusionWindow\\Regedit\\Sandbox`；进程 `asInvoker` 不自动提权。
- **验收（真实窗口 + 真实注册表）**：
  1. 对 `HKLM\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion` 与 `HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer`
     用 `reg.exe query /s` 导出比对：子键名集合、值名/类型/数据 **0 差异**（给 N/M 数量）；
  2. DWORD/QWORD/BINARY/MULTI_SZ 显示与 regedit 截图一致（≥5 值）；
  3. `HKLM\\SOFTWARE` 搜 "Windows" 前 20 条与 regedit 集合一致，F3 循环；
  4. 展开 `HKLM\\SOFTWARE\\Classes`（万级子键）`p50≤17.5/p99≤20/drop<1%/over=0`；
  5. 沙箱闭环：新建项/值→改名→改数据→删除，每步 `reg.exe query` 验证真实落盘；
  6. 导出→删除→导入 roundtrip 0 差异；
  7. 只读键写入：明确错误、不崩、无 UAF；
  8. 并发 F5/展开/切换根键/边枚举边关窗：无崩溃、关窗 <2s；
  9. 双配置 exit=0、无泄漏；`artifacts/selftest/regedit_parity.txt` + 截图 + 10s 录屏。
- 完整矩阵与落地顺序见 `docs/REGEDIT_ACCEPTANCE.md`。
"""

if '## R29 —' not in t:
    t = t.rstrip('\n') + '\n' + r29
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R29 added')