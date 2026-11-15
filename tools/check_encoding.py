# -*- coding: utf-8 -*-
"""乱码体检：扫描仓库里的源码/文档，找出三类问题。

1. 不是合法 UTF-8（含 UTF-16 BOM / UTF-8 BOM）——统一要求 UTF-8 无 BOM；
2. 中文乱码（UTF-8 文本被按 cp936/GBK 解码后又存成 UTF-8 的二次乱码）；
3. 已丢字节：`?` 紧跟在汉字（或 U+FFFD）之后，说明原 UTF-8 字节被替换掉了。

用法：python tools/check_encoding.py [--all]
退出码：有命中 = 1，干净 = 0。
"""

import ast
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# UTF-8 被按 cp936 解码后的典型产物字。用码点转义写，避免检查脚本自身被误判。
SUSPECT = set(
    '\u305a\u3127\u56e6\u5d85\u5d89\u5f5b\u612e\u6940\u699b\u6ace'
    '\u6b22\u6b91\u6d93\u6f70\u70b4\u72bb\u7487\u74e8\u7966\u7ecb'
    '\u7ed0\u9225\u9286\u9352\u9359\u935a\u935c\u9365\u9366\u93b4'
    '\u93bb\u93c2\u93c3\u93c4\u9428\u951b\u95c2'
)

SCAN_DIRS = ['include', 'src', 'tests', 'examples', 'tools', 'deps', 'docs']
ROOT_FILES = ['AGENTS.md', 'CMakeLists.txt']
TEXT_EXT = ('.hpp', '.cppm', '.cpp', '.h', '.md', '.txt', '.py', '.ps1', '.json', '.yml', '.yaml')


def is_cjk(ch):
    return '\u4e00' <= ch <= '\u9fff'


def scan_file(path):
    raw = open(path, 'rb').read()
    if raw[:2] in (b'\xff\xfe', b'\xfe\xff'):
        return [('not-utf8', 0, 'UTF-16 BOM')]
    if raw[:3] == b'\xef\xbb\xbf':
        return [('not-utf8', 0, 'UTF-8 BOM')]
    try:
        text = raw.decode('utf-8')
    except UnicodeDecodeError as exc:
        return [('not-utf8', 0, str(exc))]

    hits = []
    for no, line in enumerate(text.split('\n'), 1):
        bad = [c for c in line if c in SUSPECT or '\ue000' <= c <= '\uf8ff' or c == '\ufffd']
        if bad:
            hits.append(('suspect', no, ''.join(sorted(set(bad)))))
            continue
        lost = []
        for index, ch in enumerate(line):
            if ch != '?':
                continue
            if index > 0 and (is_cjk(line[index - 1]) or line[index - 1] == '\ufffd'):
                lost.append(index)
        if lost:
            hits.append(('lost-bytes', no, line.strip()[:80]))
    return hits


def main():
    total = {}
    files = 0
    for directory in SCAN_DIRS:
        base = os.path.join(ROOT, directory)
        if not os.path.isdir(base):
            continue
        for dirpath, _, names in os.walk(base):
            for name in names:
                if not name.endswith(TEXT_EXT):
                    continue
                path = os.path.join(dirpath, name)
                files += 1
                hits = scan_file(path)
                if hits:
                    total[os.path.relpath(path, ROOT).replace('\\', '/')] = hits
    for name in ROOT_FILES:
        path = os.path.join(ROOT, name)
        if not os.path.isfile(path):
            continue
        files += 1
        hits = scan_file(path)
        if hits:
            total[name] = hits

    print('scanned files:', files)
    print('files with mojibake:', len(total))
    kinds = {'suspect': 0, 'lost-bytes': 0, 'not-utf8': 0}
    for hits in total.values():
        for kind, _, _ in hits:
            kinds[kind] = kinds.get(kind, 0) + 1
    print('hits:', kinds)
    show = total if '--all' in sys.argv else dict(list(sorted(total.items()))[:25])
    for rel, hits in sorted(show.items()):
        print('  %-60s %3d hits %s' % (
            rel, len(hits), ','.join(sorted({k for k, _, _ in hits}))))
    if len(total) > len(show):
        print('  ... 共 %d 个文件（--all 看全部）' % len(total))
    return 1 if total else 0


if __name__ == '__main__':
    raise SystemExit(main())
