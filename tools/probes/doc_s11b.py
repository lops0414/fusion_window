import sys

p = 'docs/TSF_IME.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
txt = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in txt
if crlf:
    txt = txt.replace('\r\n', '\n')

anchor = '''### 已知未完成（下一步，不混进本次）'''
add = '''### 第二阶段（本轮施工）：生命周期 + 真实增量

**症状**：切页/换页重建输入框、或页面把控件销毁时，TSF 线程可能正在 `GetText/SetText` 里用
`SimpleTextStore::textInput_` 这个**裸指针**；解绑走的是"投递消息"，一定晚于渲染线程的析构 →
悬垂访问（UAF）。另外文本通知一律报整篇 `0..oldLen..newLen`，一次按键 O(N)，大文档下输入延迟随长度涨。

**根因**：①store 与控件之间没有所有权/代际约定；②控件不记录"这次到底改了哪一段"。

**改法**：
1. `SimpleTextStore` 增加一把**递归**调用锁 `callMutex_`，所有 `ITextStoreACP` / 合成回调 /
   报告路径入口都 `SerializeCalls()`；`TextInput` 析构时通过注入的 `DetachSink` **同步**调用
   `DetachInput(this)`（持同一把锁把裸指针置空）。之后进来的调用看到 `textInput_ == nullptr`
   直接走"未绑定"分支。递归是因为 `OnLockGranted` 会回调进 store（同线程重入）。
2. 控件侧记真实区间：退格/Delete/删选区/撤销/重做/整体替换都调 `RecordHostTextChange(start,oldEnd,newEnd)`；
   平台层核对时优先报**这个区间**，只有"合并了多次编辑"或"区间与 TSF 记的长度对不上"才退回整篇
   （越界区间会让 TSF fail-fast，这条回退是安全网）。

**证据**：
- 退格回归 16 次冷启动 × (End + 6 退格)：**16/16** 全部生效（`artifacts/frames_ime/delete_regression_16x.txt`）。
- 合成回归：demo 回车后连打 `nihao` 3 轮 `N=1 I=1 H=1 A=1 O=1`。
- 画廊自检（17 页切换 = 反复 bind/unbind/destroy）：Release `peakMs=1.24 wallPeakMs=1.40 over=0 failures=0`；
  Debug 两次 `2.32/4.08`（首次带编译后磁盘抖动）与 `2.14/2.17`，`over=0`。
- 诊断日志新增 `DetachInput (control destroyed)` 与 `host-edit exact s-old-new`，可确认走的是哪条路径。

### 已知未完成（下一步，不混进本次）'''

if txt.count(anchor) != 1:
    print('MISS anchor', txt.count(anchor)); sys.exit(1)
txt = txt.replace(anchor, add)
out = txt.replace('\n', '\r\n') if crlf else txt
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('docs §11.2 written')