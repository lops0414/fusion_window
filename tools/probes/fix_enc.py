import io

p = r'D:\contribute\fusion_window\artifacts\selftest\shared\TestDesktop.ps1'
raw = open(p, 'rb').read()
try:
    txt = raw.decode('gbk')
    print('decoded as gbk')
except UnicodeDecodeError as e:
    txt = raw.decode('utf-8', errors='replace')
    print('gbk failed, fell back:', e)
open(p, 'wb').write(b'\xef\xbb\xbf' + txt.encode('utf-8'))
print('rewritten as utf-8 with BOM, chars =', len(txt))