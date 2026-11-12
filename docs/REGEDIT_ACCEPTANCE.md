# 注册表编辑器（`ui_regedit`）—— 终极验收：功能 1:1 对标 Windows regedit

> 规则 **R29**。目标：用我们的控件与 UI 风格复刻 regedit 的**功能**，**读取真实注册表**（禁止 mock），
> 并与系统 `regedit.exe` / `reg.exe` 的输出逐项对拍。

## 1. 数据源（必须真实）

- Win32 Registry API：`RegOpenKeyExW / RegEnumKeyExW / RegEnumValueW / RegQueryValueExW /
  RegSetValueExW / RegCreateKeyExW / RegDeleteKeyExW / RegDeleteValueW / RegCloseKey`；
- 视图位数：`KEY_WOW64_64KEY` 与 `KEY_WOW64_32KEY` 切换（对应 regedit 的 32/64 位视图）；
- **禁止**：内置假树、mock 数据、只读 JSON 快照；启动即读 `HKEY_LOCAL_MACHINE\SOFTWARE` 与
  `HKEY_CURRENT_USER` 真实键；
- 枚举分页：大键（>5000 子键/值）按 R21 虚拟化 + 增量枚举（`RegEnumKeyEx` 游标），不许一次全量卡死。

## 2. 功能对拍矩阵（与 regedit 必须一致）

| 功能 | 要求 |
| --- | --- |
| 左树 | 5 个根键（HKCR/HKCU/HKLM/HKU/HKCC），展开懒加载，`+`/`−` 状态正确；键盘 ←→ 展开收起、↑↓ 移动 |
| 右列表 | 列：名称 / 类型 / 数据；类型字符串（REG_SZ、REG_DWORD、REG_BINARY、REG_EXPAND_SZ、REG_MULTI_SZ、REG_QWORD、REG_NONE）；数据格式化与 regedit 一致（DWORD `0x00000001 (1)`、二进制 `xx xx …`、多字符串换行） |
| 地址栏 | 显示/跳转完整路径 `计算机\HKEY_...\...`，回车跳转，非法路径提示 |
| 新建 | 新建项（Key）、新建值（字符串/二进制/DWORD/QWORD/多字符串/可扩充字符串） |
| 重命名 | 项与值都支持 F2，重名/非法字符校验 |
| 删除 | 项（含子项提示）与值，Delete 键 + 右键菜单 + 确认框 |
| 修改 | 双击值打开编辑（字符串多行、DWORD 十进制/十六进制、二进制 hex、多字符串每行一项） |
| 刷新 | F5 重新枚举当前键，保留选中 |
| 搜索 | Ctrl+F / F3：查找项名、值名、数据；范围=当前分支或全表；结果列表双击跳转；`regedit` 的"查找下一个"语义 |
| 收藏夹 | 添加/删除/跳转；持久化到 `HKCU\Software\FusionWindow\Regedit\Favorites` |
| 导入/导出 | `.reg` 文本格式（UTF-16LE），导出当前分支/全部；导入前确认，导入后刷新 |
| 权限/错误 | 拒绝访问（ERROR_ACCESS_DENIED）显示明确提示，不崩；只读模式开关；写操作前自动导出备份 |
| 状态栏 | 当前键路径、子项数、值数、位数视图（32/64） |
| 菜单/快捷键 | 文件/编辑/查看/收藏夹/帮助；F2/F5/Delete/Ctrl+C/Ctrl+V（复制路径/粘贴值） |
| 多选 | 值列表支持多选删除（与 regedit 一致） |
| 窗口 | 分栏比例可拖（R22 SplitView），列宽可拖，树/列表各自滚动条（R24） |

## 3. UI 风格（我们自己的）

- 树/列表用 R21 虚拟化 + R24 统一 ScrollBar + R25 可组合 Row（图标+文本+类型 Badge）；
- 对话框/弹层用 R17/R18 的 Dialog/Popover、R23 动效、R19 主题（Light/Dark）、R16 字体；
- 布局用 R22 SplitView（左树右列表，比例持久化）；
- 视觉遵循 R18 token，不照抄 regedit 皮肤，但**信息密度、列宽、行高**要接近（28 行高、可调列宽）。

## 4. 安全与边界

- **默认只读**：写/删/新建需显式打开"允许写入"开关，并在状态栏红色标识；
- 写入前自动导出当前键到 `%TEMP%\fusion_regedit_backup_<timestamp>.reg`；
- 危险键（`HKLM` 系统分支）写入需二次确认；
- 测试写操作**只允许**在 `HKCU\Software\FusionWindow\Regedit\Sandbox` 下进行；
- 进程以 `asInvoker` 运行，不自动提权；权限不足按错误提示处理。

## 5. 验收（必须真实窗口 + 真实注册表）

1. **树/值对拍**：对 `HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion` 与
   `HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer`，用 `reg.exe query /s` 导出与我们的枚举结果逐条比对：
   子键名集合、值名/类型/数据 **0 差异**（给数量：子键 N、值 M）；
2. **格式化对拍**：DWORD/QWORD/BINARY/MULTI_SZ 显示与 regedit 截图一致（至少 5 个值）；
3. **搜索**：在 `HKLM\SOFTWARE` 搜 "Windows" 前 20 条与 regedit 结果集合一致；F3 循环；
4. **导航性能**：展开 1 万子键的键（如 `HKLM\SOFTWARE\Classes`）`p50/p99/dropRate/over=0`（R21 指标）；
5. **编辑闭环**（沙箱）：新建项/值 → 改名 → 改数据（字符串/DWORD/二进制）→ 删除；每步用 `reg.exe query`
   验证真实落盘，最后删除沙箱键；
6. **导入导出**：导出沙箱键 → 删除 → 导入 → 数据一致（roundtrip 0 差异）；
7. **权限**：对只读键执行写 → 明确错误提示、进程不崩、无 UAF；
8. **崩溃安全**：F5 与展开并发、快速切换根键、边枚举边关闭窗口，均无崩溃、关窗 <2s；
9. 双配置 exit=0、无泄漏；
10. 证据：`artifacts/selftest/regedit_parity.txt`（对拍数量/差异 0）、截图 `artifacts/regedit/`、
    录屏 10s（展开 + 搜索 + 编辑）。

## 6. 落地顺序

1. `RegCore`（Win32 API 封装 + 32/64 视图 + 枚举游标 + 错误映射）；
2. `ui_regedit` 骨架：SplitView（树|列表）+ 地址栏 + 状态栏 + 列头；
3. 树（VirtualList + RowFactory：图标/键名/Badge）、值列表（Table）；
4. 编辑对话框（字符串/DWORD/二进制/MULTI_SZ）+ 新建/重命名/删除；
5. 搜索、收藏夹、导入导出；
6. 对拍脚本（`reg.exe query` 比对）+ 性能/安全验收。