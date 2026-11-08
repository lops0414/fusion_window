import subprocess

files = ['include/ui/core/host.hpp', 'src/gallery.cpp', 'include/ui/components/common.hpp',
         'include/gallery/gallery_scene.hpp', 'include/ui/app.hpp']
for f in files:
    out = subprocess.run(['git', 'show', f'HEAD:{f}'], cwd=r'D:\contribute\fusion_window',
                         capture_output=True).stdout
    print(f, 'head_bom=', out.startswith(b'\xef\xbb\xbf'), 'head_crlf=', out.count(b'\r\n'))