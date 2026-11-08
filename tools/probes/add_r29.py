import os

root = r'D:\contribute\fusion_window'


def read(p):
    raw = open(p, 'rb').read()
    bom = raw.startswith(b'\xef\xbb\xbf')
    t = (raw[3:] if bom else raw).decode('utf-8')
    crlf = '\r\n' in t
    return (t.replace('\r\n', '\n') if crlf else t), bom, crlf


def write(p, t, bom, crlf):
    out = t.replace('\n', '\r\n') if crlf else t
    open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))


# 1) AGENTS.md 追加 R29
p = os.path.join(root, 'AGENTS.md')
t, bom, crlf = read(p)
section = """
## R29 — 对外属性一律 `Property`，**禁止** `SetXxx()` / `Xxx()` 存取器

- 凡是"可读可写、代表控件/应用状态"的东西，对外必须是**属性成员**，用户直接写
  `widget.text = L"..."`、读 `widget.text`、比 `widget.text == L""`、格式化
  `std::format(L"{}", widget.text)`。**不许**出现 `widget.SetText(...)`、
  `widget.Text()`、`app.SetTitle(...)` 这种括号存取器。
- 属性必须支持：
  1. 赋值：`p = value;`（任意线程，无锁，R27）；
  2. 隐式读取：`const T& v = p;` / `std::wstring s = p;`；
  3. 比较：`p == value`、`p != value`（自由函数 + ADL，不要靠用户 `.Value()`）；
  4. 格式化：为 `Property<std::wstring>` 等提供 `std::formatter` 特化，
     保证 `std::format(L"{}", p)` 直接可用。
- **动作/工厂仍然是函数**（这条是边界，别抬杠）：`Add<T>(...)`、`Run()`、`Quit()`、
  `Disconnect()`、`Post<E>(...)` 是"做事"，不是"状态"，保留括号。
  判断标准：如果它只是"读或写一个值"，就必须是属性；如果是"触发行为"，才是方法。
- 现状要清理的：`ui::App::SetTitle`（改 `title` 属性）、
  `ui::TextInput::Text()` / `SetText()`（改 `text` 属性）、其它 facade 上的同类存取器。
- 验收：`hello_app.cpp` 里**不许**出现 `Text()`/`SetTitle` 之类；
  grep 公开头 `include/ui/{app,widgets,theme,events,layout}.hpp` 不应命中
  `\\bSet[A-Z]\\w*\\(` / `\\b[A-Z]\\w*\\(\\)\\s*(const)?\\s*\\{` 形式的属性存取器（动作除外）。
"""
if '## R29 —' not in t:
    t = t.rstrip('\n') + '\n' + section
    write(p, t, bom, crlf)
    print('R29 added')

# 2) docs/API_DESIGN.md：示例改成属性写读 + 加一节说明
p2 = os.path.join(root, 'docs', 'API_DESIGN.md')
t2, bom2, crlf2 = read(p2)
old = """    ui::TextInput& name = form.Add<ui::TextInput>({ .placeholder = L"名字…" });
    auto& ok = form.Add<ui::Button>({ .text = L"确定", .primary = true });

    ok.OnClick([&] { app.SetTitle(std::format(L"你好，{}", name.Text())); });"""
new = """    ui::TextInput& name = form.Add<ui::TextInput>({ .placeholder = L"名字…" });
    auto& ok = form.Add<ui::Button>({ .text = L"确定", .primary = true });

    // 属性即成员：读不用括号，写不用 Set*
    ok.OnClick([&] { app.title = std::format(L"你好，{}", name.text); });"""
assert t2.count(old) == 1, t2.count(old)
t2 = t2.replace(old, new)

anchor = '**`Connection` 析构为什么不断开**'
assert t2.count(anchor) == 1
note = """### 属性 vs 方法（硬边界）

- **状态 = 属性成员**：`widget.text`、`widget.accentColor`、`app.title`。
  写 `w.text = L"x"`、读 `std::wstring s = w.text`、比 `w.text == L"x"`、
  格式化 `std::format(L"{}", w.text)`（`Property<std::wstring>` 提供 `std::formatter` 特化）。
- **动作 = 方法**：`Add<T>(...)`、`Run()`、`Quit()`、`Post<E>(...)`、`Disconnect()`。
- 判断标准一句话：只读写一个值的 → 属性；触发行为的 → 方法。
- 禁止：`SetText()`/`Text()`/`SetTitle()`/`SetColor()` 这类存取器出现在公开 API 里。

"""
t2 = t2.replace(anchor, note + anchor)
write(p2, t2, bom2, crlf2)
print('API_DESIGN.md updated')