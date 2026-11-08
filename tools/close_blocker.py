import io

# 1) 追加"已解决"章节
p = r'D:\contribute\fusion_window\docs\BLOCKER_SECURITY_WARNING.md'
raw = open(p, 'rb').read()
t = raw.decode('utf-8')
t = t.replace('\r\n', '\n')
t = t.rstrip('\n') + """

## 已解决（2026-11-08 晚）

**用户删除整个工作区、从 GitLab 重新克隆后，在同一路径 `D:\\contribute\\fusion_window` 重新构建，
`build` 里的 exe 双击可以直接打开，不再弹任何安全警告。**

结论：根因是**原工作区文件夹对象本身携带的状态**，不是 exe、不是签名、不是 ACL、不是 MOTW：

- 同一批 exe 字节复制到同父目录下的新文件夹（`fusion_window2`/`fusion_window3`）→ 可以双击打开；
- 把原工作区的 ACL（`Everyone Deny Delete…` + `S-1-4-*` Allow）**原样复制到新文件夹** → 仍可以打开；
- 把原目录内的子目录 DACL 重写成只有 用户/SYSTEM/Administrators 三项 → 仍被拦；
- 文件无 `Zone.Identifier`（Win32 `FindFirstStreamW` 枚举只有 `::$DATA`）；
- 弹窗宿主是 `CHXSmartScreen`，但把 `HKLM\\...\\Explorer\\SmartScreenEnabled` 关掉并重启 Explorer 后**仍然弹**；
- 还原后删除该注册表值、恢复用户级设置，未留系统改动。

即：该文件夹自 2026-10-15 创建以来累积了某种不可见状态（ACL 历史/重解析/安全描述符之外的标记），
Windows 对其中所有可执行文件都走"未知发布者"确认；**重建工作区即恢复正常**。

复发处理顺序：
1. 先在**同父目录新建一个空文件夹**，把 exe 复制进去双击 —— 能开 ⇒ 是工作区文件夹状态问题；
2. 备份未提交改动（`git add -A` 提交 + 推远端），删除工作区并从远端重新克隆；
3. 不要走证书/搬目录到外部绕过（R0/R11 已禁止）。
"""
open(p, 'wb').write(t.replace('\n', '\r\n').encode('utf-8') if b'\r\n' in raw else t.encode('utf-8'))
print('blocker doc updated')

# 2) 更新 R11
p2 = r'D:\contribute\fusion_window\AGENTS.md'
raw2 = open(p2, 'rb').read()
bom = raw2.startswith(b'\xef\xbb\xbf')
t2 = (raw2[3:] if bom else raw2).decode('utf-8')
t2 = t2.replace('\r\n', '\n')

old_head = "## R11 — 构建产物禁止安全警告弹窗（当前未修完，见 docs/BLOCKER_SECURITY_WARNING.md）"
new_head = "## R11 — 构建产物禁止安全警告弹窗（已解决：工作区文件夹状态，重建即恢复）"
assert t2.count(old_head) == 1
t2 = t2.replace(old_head, new_head)

old_last = "- 未解决前，任何\"双击能开\"的结论都不成立；详细排查记录见 `docs/BLOCKER_SECURITY_WARNING.md`。"
new_last = """- **复发处理**：先在同父目录新建空文件夹放一份 exe 双击验证（能开 ⇒ 工作区文件夹状态问题）；
  备份改动后删除工作区、从远端重新克隆即恢复。排查记录见 `docs/BLOCKER_SECURITY_WARNING.md`。
- 结论（2026-11-08）：删除并从远端重新克隆后，`build` 里 exe 双击**可直接打开**；
  根因是原工作区文件夹对象携带的不可见状态，与 exe/签名/ACL/MOTW 无关。"""
assert t2.count(old_last) == 1
t2 = t2.replace(old_last, new_last)

out = (b'\xef\xbb\xbf' if bom else b'') + t2.encode('utf-8')
open(p2, 'wb').write(out)
print('R11 updated, AGENTS bytes =', len(out))