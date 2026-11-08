p = 'AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

old = """  自查：`Get-ChildItem -Recurse -Include *.hpp,*.cpp | Select-String 'new std::ofstream'`
  在 `deps/` 之外必须为空。"""
new = """  自查：`Get-ChildItem -Recurse -Include *.hpp,*.cpp | Select-String 'new std::ofstream'`
  在 `deps/` 之外必须为空。
- **这条只针对"流对象"**。下面这些是**自己管理内存**的既定写法，不是违例，
  不要去"顺手修"它们（改了只会引入悬垂/双析构风险）：
  - `static WindowState* state = new WindowState()`（进程级单例，故意活到进程结束，
    不能做成函数内静态对象：它被引用传进线程、窗口过程，析构顺序无法保证）；
  - `ComPtr<T> p = new T()`（COM 对象由 `ComPtr` 接管，引用计数归零即释放）；
  - `new (mem) Node{}`（placement new，走自己的内存池，没有堆分配）。"""
assert t.count(old) == 1, t.count(old)
t = t.replace(old, new)
out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('R16 scope clarified')