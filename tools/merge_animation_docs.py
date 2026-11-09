import os

root = r'D:\contribute\fusion_window'

# 1) 把 B 的评审移入 docs/reviews，并标明非规范、其提案作废
os.makedirs(os.path.join(root, 'docs', 'reviews'), exist_ok=True)
src = os.path.join(root, 'docs', 'ANIMATION_API_REVIEW.md')
dst = os.path.join(root, 'docs', 'reviews', 'ANIMATION_API_REVIEW.md')
text = open(src, 'r', encoding='utf-8').read().replace('\r\n', '\n')
text = text.replace('# 动画 API 设计评审（反方稿）', """# 动画 API 设计评审（反方记录，**非规范**）

> 本文是头脑风暴的评审存档：`§1 反方提案`已作废，`§2 反方意见`与`§3/§5 判定`作为决策依据保留。
> **唯一 API 规范是 `docs/ANIMATION_API.md`**；两者冲突时以规范为准。""", 1)
text = text.replace('## 1. 我的设计', '## 1. 反方提案（已作废，仅存档）', 1)
open(dst, 'w', encoding='utf-8', newline='\n').write(text)
os.remove(src)

# 2) A 的稿加规范头，并补一行"评审记录在哪"
api = os.path.join(root, 'docs', 'ANIMATION_API.md')
t = open(api, 'r', encoding='utf-8').read().replace('\r\n', '\n')
marker = '# 动画 API（草案 v0）'
assert marker in t
t = t.replace(marker, """# 动画 API（**唯一规范 · v1 终稿**）

> 本文件是唯一权威 API 规范。评审与反方意见存档在
> `docs/reviews/ANIMATION_API_REVIEW.md`（非规范，冲突时以本文件为准）。
> 定稿依据：两轮双 agent 对撞 + 用户裁决（任意 `Property` 可动画 / 写 Property 否决 overlay / cancel 冻结）。""", 1)
open(api, 'w', encoding='utf-8', newline='\n').write(t)
print('merged: single spec at docs/ANIMATION_API.md, review archived')