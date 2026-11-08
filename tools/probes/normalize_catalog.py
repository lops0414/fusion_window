import sys

p = r'D:\contribute\fusion_window\include\gallery\catalog.hpp'
raw = open(p, 'rb').read()
txt = raw.decode('utf-8-sig').replace('\r\n', '\n')
open(p, 'wb').write(b'\xef\xbb\xbf' + txt.replace('\n', '\r\n').encode('utf-8'))

for f in [r'D:\contribute\fusion_window\include\gallery\catalog.hpp',
          r'D:\contribute\fusion_window\include\gallery\gallery_scene.hpp']:
    b = open(f, 'rb').read()
    name = f.split('\\')[-1]
    print(name, 'bom=', b.startswith(b'\xef\xbb\xbf'),
          'crlf=', b.count(b'\r\n'),
          'lone_lf=', b.count(b'\n') - b.count(b'\r\n'),
          'space_indent=', sum(1 for line in b.decode('utf-8-sig').split('\n') if line.startswith(' ')))