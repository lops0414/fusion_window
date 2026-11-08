import glob
import re

patched = []
for path in glob.glob(r'D:\contribute\fusion_window\artifacts\tmp\*.ps1'):
    raw = open(path, 'rb').read()
    bom = raw.startswith(b'\xef\xbb\xbf')
    txt = (raw[3:] if bom else raw).decode('utf-8', errors='replace')
    crlf = '\r\n' in txt
    if crlf:
        txt = txt.replace('\r\n', '\n')
    orig = txt
    # 连"移动到 (40,40)"也去掉：只提前台，不动位置/尺寸
    txt = re.sub(r'SetWindowPos\(\$(?:global:)?h(?:wnd)?,\s*\[IntPtr\]::Zero,\s*40,\s*40,\s*0,\s*0,\s*0x0001 -bor 0x0004\)',
                 'SetWindowPos($\\g<0>', txt)  # placeholder, replaced below
    txt = re.sub(r'SetWindowPos\(\$(global:h|h|hwnd),\s*\[IntPtr\]::Zero,\s*40,\s*40,\s*0,\s*0,\s*0x0001 -bor 0x0004\)',
                 r'SetWindowPos($\1, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004)', txt)
    txt = txt.replace('SetWindowPos($\\g<0>', 'SetWindowPos($h')  # 清理占位
    if txt != orig:
        open(path, 'wb').write((b'\xef\xbb\xbf' if bom else b'') +
                               (txt.replace('\n', '\r\n') if crlf else txt).encode('utf-8'))
        patched.append(path.rsplit('\\', 1)[-1])

print('patched (move removed):', patched)

bad = []
for f in glob.glob(r'D:\contribute\fusion_window\artifacts\tmp\*.ps1'):
    txt = open(f, 'rb').read().decode('utf-8', errors='replace')
    for n, line in enumerate(txt.split('\n'), 1):
        if re.search(r'SetWindowPos\(\$', line) and 'SWP' not in line and '0x0001 -bor 0x0002' not in line and 'DllImport' not in line:
            bad.append('%s:%d %s' % (f.rsplit('\\', 1)[-1], n, line.strip()[:90]))
print('remaining non-compliant in tmp:', bad if bad else 'none')