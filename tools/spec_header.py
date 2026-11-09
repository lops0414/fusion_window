p = r'D:\contribute\fusion_window\docs\ANIMATION_API.md'
lines = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n').split('\n')
assert lines[0].startswith('# 动画 API'), lines[0]
header = """# 动画 API（**唯一规范 · v1 终稿**）

> 本文件是唯一权威 API 规范；评审与反方意见存档在
> `docs/reviews/ANIMATION_API_REVIEW.md`（非规范，冲突时以本文件为准）。
> 定稿依据：两轮双 agent 对撞 + 用户裁决（任意 `Property` 可动画 / 写 Property、否决 overlay / cancel 冻结）。
"""
lines[0] = header
open(p, 'w', encoding='utf-8', newline='\n').write('\n'.join(lines))
print('spec header written')