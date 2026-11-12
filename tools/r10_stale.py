import pathlib
p = pathlib.Path("AGENTS.md")
t = p.read_text(encoding="utf-8").replace("\r\n", "\n")
i = t.find("## R16 —"); j = t.find("## R17 —")
assert i != -1 and j != -1
r16 = """## R16 — 字体多字体 + facade 管理

- `ui::FontSpec`（families 回退链、weight、style、stretch、size、features）是唯一字体描述，禁止裸 `Segoe UI`。
- `ui::FontRegistry`（App 拥有）：按 spec 缓存 `IDWriteTextFormat`，`Resolve` 线程安全、命中不分配；
  支持 `LoadFontFile/LoadFontCollection`；`cacheHits` 可观测；禁止每帧新建 TextFormat。
- 缺字形按 families + `IDWriteFontFallback` 回退；富文本 run 可各自带 `FontSpec`。
- facade：`textBlock.font = ui::FontSpec{...}`；改 `app.fonts.DefaultFont` 只对新控件生效。
- 验收：`Hello 世界 🎯` 三种字形齐、两段不同 family/weight 像素对应、自定义 ttf 可用、200 控件 20 spec 命中缓存、删字体仍回退。

"""
t = t[:i] + r16 + t[j:]
old = "- 提交前 `git status` 只 add 自己的文件；编不过立刻 `git checkout` 回绿，不许留半成品。"
new = old + "\n- **提交后必须重建再验**：验收数字必须来自 HEAD 的二进制；禁止用提交前构建的 exe 取证（曾出现 exe 比提交早 20 分钟）。"
assert t.count(old) == 1
t = t.replace(old, new)
p.write_text(t, encoding="utf-8", newline="\n")
print("bytes =", p.stat().st_size)
