import pathlib, os
root = pathlib.Path(r'D:\contribute\fusion_window')
old = root / 'include' / 'ui' / 'components' / 'scrollbar_lane.hpp'
new = root / 'include' / 'ui' / 'components' / 'scroll_lane.hpp'
if old.exists() and not new.exists():
    old.rename(new)

for rel in ('include/ui/components/scroll_bar.hpp', 'src/scrollbar_controls_test.cpp',
            'docs/SCROLLBAR_LAYER.md', 'docs/GALLERY_NAV.md'):
    p = root / rel
    if not p.exists():
        continue
    t = p.read_text(encoding='utf-8-sig')
    t2 = t.replace('scrollbar_lane.hpp', 'scroll_lane.hpp')
    if t2 != t:
        p.write_text(t2, encoding='utf-8', newline='\n')
        print('updated', rel)
print('done')