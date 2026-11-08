import subprocess

for rev in ['HEAD', ':0']:
    out = subprocess.run(
        ['git', 'show', f'HEAD:include/gallery/gallery_scene.hpp'],
        cwd=r'D:\contribute\fusion_window',
        capture_output=True).stdout
    print(rev, 'bom=', out.startswith(b'\xef\xbb\xbf'), 'crlf=', out.count(b'\r\n'), 'lf=', out.count(b'\n'))
    break