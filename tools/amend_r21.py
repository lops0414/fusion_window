p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')
old = "1. **10 万行固定高滚动 10s**：`p50≤17ms / p99≤20ms / dropRate<1% / over=0`，"
new = ("1. **10 万行固定高滚动 10s**：`p50≤17.5ms / p99≤20ms / dropRate<1% / over=0`\n"
       "     （60Hz 平台是 16ms 等待 + 1ms 定时器量化，实测下限 17.2–17.4ms；报表必须附 `rawP50`，\n"
       "     不得用四舍五入把 17.4 报成 17.0），")
assert t.count(old) == 1, t.count(old)
t = t.replace(old, new)
open(p, 'w', encoding='utf-8', newline='\n').write(t)
print('R21 tolerance updated')