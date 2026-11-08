p = r'D:\contribute\fusion_window\docs\API_DESIGN.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

old = '| `ui::Connection` | RAII 订阅，任意线程 `Disconnect()`/析构 |'
new = ('| `ui::Connection` | 订阅句柄，任意线程 `Disconnect()`；**析构不自动断开** |')
assert t.count(old) == 1, t.count(old)
t = t.replace(old, new)

old2 = '| `ui::Post<E>` | 显式跨线程投递（默认投到帧线程），不逼用户 `PostMessage` |'
new2 = """| `ui::Post<E>` | 显式跨线程投递（默认投到帧线程），不逼用户 `PostMessage` |
| `ui::ScopedConnection` | 需要"作用域结束自动断开"时用它（`Connection` 的 RAII 版），两者可互相转换 |

**`Connection` 析构为什么不断开**（与 Qt 一致的取舍）：`ok.OnClick([]{...})` 这种
"订阅完就走"的写法最顺手，返回的临时对象在语句结束就析构；若析构即断开，
这类调用等于白订阅。所以规则写死：

- `Connection`：**句柄语义**，析构不断开，需要时显式 `Disconnect()`；
- `ScopedConnection`：**RAII 语义**，析构自动断开（成员/局部作用域用）；
- 控件销毁时，所有指向它的 `Connection` 自动变为失效（`Connected()==false`），
  再次 `Disconnect()` 是无害的 no-op。"""
assert t.count(old2) == 1, t.count(old2)
t = t.replace(old2, new2)

out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('Connection semantics ratified')