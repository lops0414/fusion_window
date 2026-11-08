import re
import subprocess
import sys

ROOT = r'D:\contribute\fusion_window'


def head_text():
    return subprocess.run(['git', 'show', 'HEAD:include/gallery/gallery_scene.hpp'],
                          cwd=ROOT, capture_output=True).stdout.decode('utf-8-sig')


def split_args(argtext):
    args, depth, start, in_str, esc = [], 0, 0, False, False
    for i, ch in enumerate(argtext):
        if in_str:
            if esc:
                esc = False
            elif ch == '\\':
                esc = True
            elif ch == '"':
                in_str = False
            continue
        if ch == '"':
            in_str = True
        elif ch == '(':
            depth += 1
        elif ch == ')':
            depth -= 1
        elif ch == ',' and depth == 0:
            args.append(argtext[start:i].strip())
            start = i + 1
    args.append(argtext[start:].strip())
    return args


def calls(text, name, nargs):
    out = []
    for m in re.finditer(r'\b' + name + r'\(', text):
        i = m.end()
        depth, in_str, esc = 1, False, False
        while i < len(text) and depth > 0:
            ch = text[i]
            if in_str:
                if esc:
                    esc = False
                elif ch == '\\':
                    esc = True
                elif ch == '"':
                    in_str = False
            elif ch == '"':
                in_str = True
            elif ch == '(':
                depth += 1
            elif ch == ')':
                depth -= 1
            i += 1
        args = split_args(text[m.end():i - 1])
        if len(args) == nargs:
            out.append(args)
    return out


def unq(s):
    m = re.fullmatch(r'L"(.*)"', s.strip())
    return m.group(1) if m else s.strip()


def notes(text, fn):
    plain = [unq(x) for x in re.findall(fn + r'\((L"(?:[^"\\]|\\.)*")\)', text)]
    tri = re.findall(fn + r'\((\w+) \? L"([^"]*)" : L"([^"]*)"\)', text)
    return plain, tri


old = head_text()

block = old[old.index('kPageNames[] = {'):old.index('static const wchar_t* PageName')]
old_names = re.findall(r'L"((?:[^"\\]|\\.)*)"', block)
block = old[old.index('kPageSummaries[] = {'):old.index('static const wchar_t* PageName')]
old_sums = re.findall(r'L"((?:[^"\\]|\\.)*)"', block)
block = old[old.index('static const wchar_t* CodeForPage'):old.index('void BuildControlPage')]
old_codes = re.findall(r'case \d+: return L"((?:[^"\\]|\\.)*)"', block)

body = old[old.index('void BuildControlPage(int index) {'):old.index('std::vector<std::string> pageIds_;')]
marks = list(re.finditer(r'\t\t\tcase (\d+): \{|\t\t\tdefault: \{', body))
old_pages, old_chunks = {}, {}
for k, m in enumerate(marks):
    end = marks[k + 1].start() if k + 1 < len(marks) else len(body)
    chunk = body[m.end():end]
    page = int(m.group(1)) if m.group(1) else 16
    old_chunks[page] = chunk
    old_pages[page] = [(unq(a[0]), a[2], a[3]) for a in calls(chunk, 'AddPage', 4)]

cat = open(ROOT + r'\include\gallery\catalog.hpp', encoding='utf-8-sig').read()
table = cat[cat.index('kPages[] = {'):cat.index('inline const PageSpec* Pages')]
specs = re.findall(r'\{ L"([^"]*)", L"([^"]*)", L"((?:[^"\\]|\\.)*)", ([0-9.]+f), (true|false), &detail::(\w+) \}', table)
expect = [
    ('home', 'Home'), ('design-guidance', 'Design guidance'), ('accessibility', 'Accessibility'),
    ('all-samples', 'All samples'), ('basic-input', 'Basic input'), ('collections', 'Collections'),
    ('date-time', 'Date & time'), ('dialogs-flyouts', 'Dialogs & flyouts'), ('layout', 'Layout'),
    ('media', 'Media'), ('menus-toolbars', 'Menus & toolbars'), ('motion', 'Motion'),
    ('navigation', 'Navigation'), ('scrolling', 'Scrolling'), ('status-info', 'Status & info'),
    ('styles', 'Styles'), ('system', 'System'),
]

funcs = {}
for m in re.finditer(r'inline ComponentPtr (Make\w+)\(CatalogDeps& deps\) \{(.*?)\n\t\t\t\}\n', cat, re.S):
    funcs[m.group(1)] = m.group(2)

errors = []
if len(specs) != 17:
    errors.append(f'spec count {len(specs)}')
for page, (pid, label, desc, height, focusable, fn) in enumerate(specs):
    if (pid, label) != expect[page]:
        errors.append(f'p{page} id/label {(pid, label)} != {expect[page]}')
    if label != old_names[page]:
        errors.append(f'p{page} label {label!r} != {old_names[page]!r}')
    if desc != old_sums[page]:
        errors.append(f'p{page} desc {desc!r} != {old_sums[page]!r}')
    fbody = funcs.get(fn)
    if fbody is None:
        errors.append(f'p{page} missing function {fn}')
        continue
    first = re.search(r'deps\.firstRowId = L"([^"]*)"', fbody)
    rows = [(first.group(1), height, focusable)] if first else []
    rows += [(unq(a[0]), a[1], a[2]) for a in calls(fbody, 'AddRow', 4)]
    if rows != old_pages[page]:
        errors.append(f'p{page} rows differ: new={rows} old={old_pages[page]}')
    if notes(fbody, r'\bnote') != notes(old_chunks[page], 'Note'):
        errors.append(f'p{page} notes differ new={notes(fbody, r"\\bnote")} old={notes(old_chunks[page], "Note")}')

new_code_block = cat[cat.index('inline const wchar_t* Code(size_t page)'):]
new_codes = re.findall(r'case \d+: return L"((?:[^"\\]|\\.)*)"', new_code_block)
if new_codes != old_codes:
    errors.append('code hints differ')
if len(funcs) != 17:
    errors.append(f'func count {len(funcs)}')

print('pages', len(specs), 'funcs', len(funcs), 'errors', len(errors))
for e in errors[:30]:
    print(' ', e)
sys.exit(1 if errors else 0)