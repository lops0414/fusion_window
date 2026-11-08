p = r'D:\contribute\fusion_window\AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')

anchor = "- 验收：`tools/strip_zone.ps1`"
add = """- **禁止搬迁绕过**：不许把产物复制到工作区外/别的目录去"证明能打开"，必须在 `build` 原位解决。
- `S-1-4-770979344-997416664` 是 **DSH 沙箱对本人工作区的授权**（harness 的 diagnose-windows-sandbox-acl 技能原文：
  "DSH 的 S-1-4-* 授权与 Everyone 的 DeleteSubdirectoriesAndFiles 拒绝都是预期项"），不是未知用户/入侵；
  移除须用户确认并备份，且沙箱可能失去该工作区写权限。
"""
assert t.count(anchor) == 1
t = t.replace(anchor, add + anchor)
out = (b'\xef\xbb\xbf' if bom else b'') + t.encode('utf-8')
open(p, 'wb').write(out)
print('inserted, bytes =', len(out))