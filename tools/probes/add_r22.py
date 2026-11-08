import sys
p = 'AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
txt = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in txt
if crlf:
    txt = txt.replace('\r\n', '\n')

anchor = '## 目录约定（2026-11 重组后）'
if txt.count(anchor) != 1:
    print('MISS anchor', txt.count(anchor)); sys.exit(1)

rule = '''## R22 — 长任务必须后台跑并轮询，禁止把调用阻塞到没有响应

- 编译、全量重建、批量回归、压测、录屏、自检、fresh clone/安装依赖这类**分钟级**操作，
  一律 `run_in_background` 起成后台作业，**立刻拿到 job id**。
- 起完之后**必须轮询**：`job_output`（短 `timeout_ms`，30–60s 量级）或 `job_list`；
  每次轮询是"看一眼进展"，不是"等到结束"。有输出就继续推进；没输出就去做别的可并行的事。
- **禁止**让单次前台调用挂几分钟不动——用户看到的就是"agent 卡住了"，无法判断是在编译、
  在跑测试，还是已经死了。一次前台调用超过 ~60s 就必须转后台。
- 同一件事只能有一个在跑的作业：重跑前先 `job_list` 确认没有同类作业在跑，
  不要重复启动编译/重复启动同一个应用实例（会互相踩窗口、踩 TSF）。
- 结束时必须收口：`job_output(wait=true)` 或 `job_list` 确认作业已结束、拿到退出码；
  不再需要的作业用 `job_kill` 停掉，不留孤儿进程（尤其是 `fusion_window`/`ui_gallery`）。
- 深层的理由：预算（R15）和取证（R3/R21）都要求"边跑边看"。把 3 分钟的编译塞进一次
  前台调用，等于把整个会话的最长静默期拉到 3 分钟——期间出错也发现不了。
- 自查：如果一次工具调用预期超过 60s，问自己"它能不能后台跑？我能不能同时做点别的？"
  两个答案都是"不能"时才允许前台阻塞。

'''
txt = txt.replace(anchor, rule + anchor)
out = txt.replace('\n', '\r\n') if crlf else txt
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('R22 written')