import os
import re

root = r'D:\contribute\fusion_window'


def read_text(path):
    raw = open(path, 'rb').read()
    bom = raw.startswith(b'\xef\xbb\xbf')
    txt = (raw[3:] if bom else raw).decode('utf-8')
    crlf = '\r\n' in txt
    if crlf:
        txt = txt.replace('\r\n', '\n')
    return txt, bom, crlf


def write_text(path, txt, bom, crlf):
    out = txt.replace('\n', '\r\n') if crlf else txt
    open(path, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))


# 1) 删掉 R25（用户要求回滚"在虚拟桌面上验证测试"这条规则）
p = os.path.join(root, 'AGENTS.md')
txt, bom, crlf = read_text(p)
start = txt.find('## R25 —')
assert start > 0, 'R25 not found'
end = txt.find('\n## ', start + 1)
if end < 0:
    end = len(txt)
txt = txt[:start].rstrip('\n') + '\n'
assert 'R25' not in txt
write_text(p, txt, bom, crlf)
print('R25 removed from AGENTS.md')

# 2) 删除两个虚拟桌面/隐藏桌面助手（未验证完成，不留半成品）
for name in ('TestDesktop.ps1', 'VirtualDesktop.ps1'):
    f = os.path.join(root, 'artifacts', 'selftest', 'shared', name)
    if os.path.exists(f):
        os.remove(f)
        print('removed', name)

# 3) TEXT_INPUT.md：把"内容贴底"的旧说法改成"自顶向下"，并记下这次的教训
p = os.path.join(root, 'docs', 'TEXT_INPUT.md')
txt, bom, crlf = read_text(p)
old = """- **改法**：`maxScrollY = max(0, textMetrics.height - visibleHeight)`。
  滚动上限就是"最后一行刚好贴住视区下沿"。"""
new = """- **改法**：`maxScrollY = max(0, textMetrics.height - visibleHeight)`。
  滚动上限就是"最后一行刚好贴住视区下沿"。
- **排版方向（R24）**：多行文本一律**自顶向下**——第一行行顶 = 内容视区 top。
  中途曾试过"内容贴底"（`content.top = content.bottom - 文本高度`），
  结果是文字上方堆出整块空白（截图实测顶端留白 56 DIP），已被否决并删除。
  那次"改完没效果"的真正原因是**二进制没重编**（只改了源码没重建），
  教训：改完先确认 `ui_gallery.exe` 的时间戳晚于头文件，再截图。"""
assert txt.count(old) == 1, txt.count(old)
txt = txt.replace(old, new)
write_text(p, txt, bom, crlf)
print('TEXT_INPUT.md updated')