p = r'D:\contribute\fusion_window\AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')

old = """- 仓库侧：构建后跑 `tools/strip_zone.ps1`（删除并复核 `Zone.Identifier`），自检一律用 CreateProcess 直启；
  若仍弹，报告里必须给：签名状态、`dir /r` 输出、Windows 版本、以及机器侧\"基于声誉的保护\"设置
  （该项需管理员，仓库不改系统设置，只能上报）。"""

new = """- **禁止搬迁绕过**：不许把产物复制到工作区外/别的目录来\"证明能打开\"；必须在 `build\\\\` 原位解决。
- `S-1-4-770979344-997416664` 是 **DSH 沙箱对本人工作区的授权**（harness 的 diagnose-windows-sandbox-acl
  技能原文：\"DSH 的 S-1-4-* 授权与 Everyone 的 DeleteSubdirectoriesAndFiles 拒绝都是预期项\"），
  不是未知用户/入侵；移除须用户确认并备份，且沙箱可能失去该工作区写权限。
- 仓库侧：构建后跑 `tools/strip_zone.ps1` 复核 `Zone.Identifier`；自检用 CreateProcess 直启；
  仍弹则报告签名状态、`dir /r`、Windows 版本、机器侧声誉保护设置（需管理员，只能上报）。"""

assert t.count(old) == 1, t.count(old)
t = t.replace(old, new)
out = (b'\xef\xbb\xbf' if bom else b'') + t.encode('utf-8')
open(p, 'wb').write(out)
print('R49 updated, bytes =', len(out))