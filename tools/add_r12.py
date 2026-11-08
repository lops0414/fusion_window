import os

root = r'D:\contribute\fusion_window'

# 1) AGENTS.md 追加 R12
p = os.path.join(root, 'AGENTS.md')
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
t = t.replace('\r\n', '\n')

r12 = """
## R12 — artifacts 只追踪 `selftest`，且 selftest 里**只允许文本/脚本**

- **追踪范围**：`artifacts/` 下只有 `artifacts/selftest/` 允许进 git；其余目录（`m1_visual`、
  `m2`、`canvas`、`frames_*`、`step8*` 等）一律 `gitignore`，证据留在磁盘、不进仓库。
  `.gitignore` 必须包含：
  ```
  /artifacts/*
  !/artifacts/selftest/
  ```
- **文件类型**：`artifacts/selftest/` 里**禁止任何图片与视频**（png/jpg/jpeg/gif/bmp/webp/ico/svg 位图、
  mp4/avi/mov/webm/mkv），只允许**文本与代码**：`.ps1 .py .md .txt .json .jsonl .log .csv .yaml .yml .gitignore`。
  截图/录屏证据放 `artifacts/<其它目录>`（已忽略）或仓库外，**不得**塞进 selftest。
- `.gitignore` 里必须显式拦掉二进制后缀（防止误 `git add -f`）：
  ```
  /artifacts/selftest/**/*.png
  /artifacts/selftest/**/*.jpg
  /artifacts/selftest/**/*.jpeg
  /artifacts/selftest/**/*.bmp
  /artifacts/selftest/**/*.gif
  /artifacts/selftest/**/*.webp
  /artifacts/selftest/**/*.mp4
  /artifacts/selftest/**/*.avi
  /artifacts/selftest/**/*.webm
  /artifacts/selftest/**/*.mkv
  ```
- 验收：`git ls-files artifacts | grep -v '^artifacts/selftest/'` 必须为空；
  `git ls-files artifacts/selftest` 里不得出现上述二进制后缀；`git status --ignored` 里能看到被忽略的证据目录。
"""

if '## R12 —' not in t:
    t = t.rstrip('\n') + '\n' + r12
    out = (b'\xef\xbb\xbf' if bom else b'') + (t.replace('\n', '\r\n') if crlf else t).encode('utf-8')
    open(p, 'wb').write(out)
    print('R12 added, bytes =', len(out))

# 2) .gitignore 追加二进制拦截
gp = os.path.join(root, '.gitignore')
g = open(gp, 'r', encoding='utf-8').read()
if '/artifacts/selftest/**/*.png' not in g:
    g = g.rstrip('\n') + '\n\n# R12: selftest 只允许文本/脚本，禁止图片与视频\n'
    for ext in ('png','jpg','jpeg','bmp','gif','webp','ico','svg','mp4','avi','webm','mkv','mov'):
        g += '/artifacts/selftest/**/*.%s\n' % ext
    open(gp, 'w', encoding='utf-8', newline='\n').write(g)
    print('gitignore updated')
else:
    print('gitignore already has rules')