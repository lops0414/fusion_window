p = r'D:\contribute\fusion_window\include\gallery\gallery_scene.hpp'
raw = open(p, 'rb').read()
txt = raw.decode('utf-8-sig')
open(p, 'wb').write(b'\xef\xbb\xbf' + txt.replace('\r\n', '\n').replace('\n', '\r\n').encode('utf-8'))
b = open(p, 'rb').read()
print('bom=', b.startswith(b'\xef\xbb\xbf'), 'crlf=', b.count(b'\r\n'),
      'lone_lf=', b.count(b'\n') - b.count(b'\r\n'))