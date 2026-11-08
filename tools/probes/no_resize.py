import glob
import os
import re

root = r'D:\contribute\fusion_window'

# 1) 把所有测试脚本里"设窗口大小/位置"的调用改成不改尺寸、不移动
patched = []
for path in glob.glob(os.path.join(root, 'artifacts', 'tmp', '*.ps1')) + \
            glob.glob(os.path.join(root, 'artifacts', 'selftest', '**', '*.ps1'), recursive=True):
    try:
        raw = open(path, 'rb').read()
    except OSError:
        continue
    bom = raw.startswith(b'\xef\xbb\xbf')
    txt = (raw[3:] if bom else raw).decode('utf-8', errors='replace')
    crlf = '\r\n' in txt
    if crlf:
        txt = txt.replace('\r\n', '\n')
    orig = txt
    # 形如 SetWindowPos($h, [IntPtr]::Zero, 40, 40, 1500, 940, 0x0004)
    txt = re.sub(r'SetWindowPos\(\$h,\s*\[IntPtr\]::Zero,\s*[-\d]+,\s*[-\d]+,\s*[-\d]+,\s*[-\d]+,\s*0x[0-9A-Fa-f]+\s*\)',
                 'SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004)', txt)
    if txt != orig:
        open(path, 'wb').write((b'\xef\xbb\xbf' if bom else b'') +
                               (txt.replace('\n', '\r\n') if crlf else txt).encode('utf-8'))
        patched.append(os.path.basename(path))

print('patched scripts:', patched)

# 2) 检查应用侧（自检/画廊）有没有自己在改窗口尺寸
for base in ('src', 'include'):
    for path in glob.glob(os.path.join(root, base, '**', '*.hpp'), recursive=True) + \
                glob.glob(os.path.join(root, base, '**', '*.cpp'), recursive=True):
        try:
            txt = open(path, 'rb').read().decode('utf-8', errors='replace')
        except OSError:
            continue
        for i, line in enumerate(txt.split('\n'), 1):
            if re.search(r'SetWindowPos|MoveWindow\(|SW_MAXIMIZE|ShowWindow\(.*SW_MAXIMIZE', line):
                print('  app-side resize?', os.path.basename(path) + ':' + str(i), line.strip()[:110])