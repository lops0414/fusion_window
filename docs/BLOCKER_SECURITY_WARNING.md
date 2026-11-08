# 阻塞项：构建产物双击弹「打开文件 - 安全警告 / 无法验证发布者」

状态：**未解决**（2026-11-08）。任何"双击能开"的结论在解决前都不成立。

## 现象

- 双击 `D:\contribute\fusion_window\build\Release\*.exe` → 弹「打开文件 - 安全警告：无法验证发布者」，
  点"取消"后程序不启动。
- 从命令行 `& $exe`（CreateProcess 直启）→ **正常起窗口**。
- 同一文件复制到 `D:\fusion_window_build\Release\`（工作区外）→ 双击/ShellExecute **正常，无弹窗**。
- 同一文件复制到 `artifacts\` 下 → 正常（早期实测）；复制到工作区根下新建的 `build2`/`out`/`build3`
  → **被拦**（`ShellExecuteEx` 返回 `ERROR_CANCELLED = 1223`）。

## 已排除（有实测）

| 怀疑 | 证据 |
| --- | --- |
| UAC / 提权 API | manifest 为 `asInvoker`；CreateProcess 直启无 UAC |
| Smart App Control | `VerifiedAndReputablePolicyState=0`（关闭） |
| ASR / SRP / WDAC 拦截 | ASR 规则数 0；SRP 无策略；CodeIntegrity 事件只有 Windhawk 无关记录 |
| MOTW（Zone.Identifier） | `dir /r` 与 `Get-Item -Stream *` 全仓 exe/dll 均为空；`tools/strip_zone.ps1` 报 `remaining=0` |
| 数字签名 | `Get-AuthenticodeSignature` = `NotSigned`（但工作区外同样未签名却能开） |
| 文件内容/构建工具链 | 同一批字节在工作区外可双击启动 |

## 当前唯一相关差异

工作区根 ACL（`D:\contribute\fusion_window`）含：

- `S-1-4-770979344-997416664`：Allow `DeleteSubdirectoriesAndFiles, Write, Delete, Synchronize`，可继承；
- `Everyone`：Deny `DeleteSubdirectoriesAndFiles`；
- 当前用户：FullControl。

`S-1-4-*` 是 **DSH 沙箱对本人工作区的授权**（依据 harness 的 `diagnose-windows-sandbox-acl` 技能原文：
"DSH's `S-1-4-*` grants and the Everyone `DeleteSubdirectoriesAndFiles` deny are expected, not conflicts"）。
该技能对工作区的判定为 `NOT_THIS_CLASS`（无外来包 ACE、`WRITE_DAC/WRITE_OWNER` 可用，无需修复）。

**对照实验**：给工作区外的正常目录加上同样的 `S-1-4` Allow 项后，复制进去的 exe **仍可双击启动**；
因此"这一条 ACE"不足以解释弹窗，差异可能来自继承组合（Allow `S-1-4` + Deny `Everyone`）或该目录上的
其它窗口级策略。

## 下一步（按信息量排序）

1. 在弹窗上勾掉「打开此文件前总是询问」→ 点"运行" → 再次双击同文件是否还弹（判断是否为 Attachment Manager 的"总是询问"状态）。
2. 把 `build\Release` 整个目录复制成 `build\Release_copy`（仍在工作区内）→ 双击 `Release_copy\ui_hello.exe`：
   - 若**能开**：说明是目录级/继承属性，而不是 exe；下一步对 `build` 目录做一次"复制重建"。
   - 若**仍弹**：说明与工作区根 ACL 继承有关，需要管理员移除 `Everyone` 的 Deny 项后再测。
3. 管理员一次（可回滚）：
   ```bat
   icacls "D:\contribute\fusion_window" /save D:\fusion_acl_backup.txt /t
   icacls "D:\contribute\fusion_window" /remove:d "Everyone" /t /c
   ```
   再双击测试；无效则恢复：
   ```bat
   icacls "D:\contribute\fusion_window" /restore D:\fusion_acl_backup.txt
   ```

## 期间的产品侧约束

- 构建后跑 `tools/strip_zone.ps1`（`remaining=0`）。
- 自检/压测一律 CreateProcess 直启，不用 ShellExecute 路径。
- **禁止**装自签根证书/信任发布者绕过；**禁止**把产物搬到工作区外"证明能开"。

## 已解决（2026-11-08 晚）

**用户删除整个工作区、从 GitLab 重新克隆后，在同一路径 `D:\contribute\fusion_window` 重新构建，
`build` 里的 exe 双击可以直接打开，不再弹任何安全警告。**

结论：根因是**原工作区文件夹对象本身携带的状态**，不是 exe、不是签名、不是 ACL、不是 MOTW：

- 同一批 exe 字节复制到同父目录下的新文件夹（`fusion_window2`/`fusion_window3`）→ 可以双击打开；
- 把原工作区的 ACL（`Everyone Deny Delete…` + `S-1-4-*` Allow）**原样复制到新文件夹** → 仍可以打开；
- 把原目录内的子目录 DACL 重写成只有 用户/SYSTEM/Administrators 三项 → 仍被拦；
- 文件无 `Zone.Identifier`（Win32 `FindFirstStreamW` 枚举只有 `::$DATA`）；
- 弹窗宿主是 `CHXSmartScreen`，但把 `HKLM\...\Explorer\SmartScreenEnabled` 关掉并重启 Explorer 后**仍然弹**；
- 还原后删除该注册表值、恢复用户级设置，未留系统改动。

即：该文件夹自 2026-10-15 创建以来累积了某种不可见状态（ACL 历史/重解析/安全描述符之外的标记），
Windows 对其中所有可执行文件都走"未知发布者"确认；**重建工作区即恢复正常**。

复发处理顺序：
1. 先在**同父目录新建一个空文件夹**，把 exe 复制进去双击 —— 能开 ⇒ 是工作区文件夹状态问题；
2. 备份未提交改动（`git add -A` 提交 + 推远端），删除工作区并从远端重新克隆；
3. 不要走证书/搬目录到外部绕过（R0/R11 已禁止）。
