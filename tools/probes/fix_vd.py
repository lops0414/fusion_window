p = r'D:\contribute\fusion_window\artifacts\selftest\shared\VirtualDesktop.ps1'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8', errors='replace')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

# 注释行和后面的 function 被写在同一行了（编码回写导致），拆开
idx = t.find('function New-VirtualDesktop')
line_start = t.rfind('\n', 0, idx) + 1
line = t[line_start:idx]
assert line.startswith('#'), line[:40]
t = t[:line_start] + '# 新建一块虚拟桌面（Win+Ctrl+D）/ 左右切换（Win+Ctrl+Left/Right）\n' + t[idx:]

# 保证文件是干净 UTF-8
t.encode('utf-8')
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + (t.replace('\n', '\r\n') if crlf else t).encode('utf-8'))
print('fixed, lines =', t.count('\n') + 1)