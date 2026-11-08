p = 'AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

old = """- 理由：这些调用点大多在渲染线程或输入回调里（每帧都跑），
  同步 I/O 会直接把 R15 的 3ms 预算吃掉，并变成输入延迟。"""
new = """- 理由：这些调用点大多在渲染线程或输入回调里（每帧都跑），
  同步 I/O 会直接把 R15 的 3ms 预算吃掉，并变成输入延迟。
- **禁止 `new` 出流对象**：`static std::ofstream* s = new std::ofstream(...)` 一律不许。
  裸 `new` 的流永远不会被析构——既是内存泄漏，也意味着**退出时没有 flush**，
  崩溃/关窗前的最后几行日志直接丢。写法固定成"函数内静态**对象** + 返回它的地址"：

  ```cpp
  inline std::ostream* TraceStream() {
      static std::ofstream stream = [] {
          std::ofstream file;
          if (const char* path = std::getenv("FUSION_WINDOW_TRACE_LOG")) {
              file.open(path, std::ios::binary | std::ios::trunc);
          }
          return file;
      }();
      return stream.is_open() ? &stream : nullptr;
  }
  ```
  自查：`Get-ChildItem -Recurse -Include *.hpp,*.cpp | Select-String 'new std::ofstream'`
  在 `deps/` 之外必须为空。"""
assert t.count(old) == 1, t.count(old)
t = t.replace(old, new)
out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('R16 strengthened')