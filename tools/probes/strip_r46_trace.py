import re, io, sys

def strip_trace_blocks(path, name_pat):
    with open(path, 'r', encoding='utf-8') as f:
        lines = f.read().split('\n')
    out = []
    i = 0
    while i < len(lines):
        line = lines[i]
        if re.search(r'(if \(std::ostream\* stream = ' + name_pat + r'\(\)\))', line):
            depth = 0
            j = i
            while j < len(lines):
                depth += lines[j].count('{') - lines[j].count('}')
                if j > i and depth <= 0:
                    break
                j += 1
            i = j + 1
            continue
        if re.search(r'(inline )?std::ostream\* ' + name_pat + r'\(\)', line):
            if '{' not in line:
                i += 1
                continue
            depth = 0
            j = i
            while j < len(lines):
                depth += lines[j].count('{') - lines[j].count('}')
                if j > i and depth <= 0:
                    break
                j += 1
            i = j + 1
            continue
        out.append(line)
        i += 1
    with open(path, 'w', encoding='utf-8') as f:
        f.write('\n'.join(out))

def drop_lines(path, pred):
    with open(path, 'r', encoding='utf-8') as f:
        lines = f.read().split('\n')
    lines = [l for l in lines if not pred(l)]
    with open(path, 'w', encoding='utf-8') as f:
        f.write('\n'.join(lines))

mb = r'D:\contribute\fusion_window\include\ui\components\menu_bar.hpp'
demo = r'D:\contribute\fusion_window\src\demo.cpp'
plat = r'D:\contribute\fusion_window\include\platform\ui_window.hpp'

strip_trace_blocks(mb, 'R46MenuTrace')
drop_lines(mb, lambda l: 'R46 trace（仅本次取证用' in l or '逐帧记录 menuAlpha' in l)
drop_lines(mb, lambda l: l.strip() in ('#include "utils/console.hpp"', '#include <cstdlib>', '#include <fstream>', '#include <ostream>'))

strip_trace_blocks(demo, 'R46TitleTrace')
strip_trace_blocks(demo, 'R46ProgressTrace')
drop_lines(demo, lambda l: ('R46 trace（仅本次取证用' in l) or l.strip() in ('std::ostream* R46TitleTrace();', 'std::ostream* R46ProgressTrace();'))

drop_lines(plat, lambda l: 'win nc-mouseleave' in l)
# remove the now-empty trace if-block left in platform? it was only the console line inside an existing if.
print('done')