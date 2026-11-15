import pathlib
p=pathlib.Path("AGENTS.md"); t=p.read_text(encoding="utf-8").replace("\r\n","\n")
anchor="- 文本唯一副本在 `TextInput::text_`，见 R5。"
add=("- **禁止“后台只发布原子值、帧首再改 TextBlock”**：后台线程必须**直接写控件属性**（`TextBlock.text` 等），\n"
     "  框架负责线程安全（seqlock 存储 + 帧首 commit）；定宽单行文本更新只重绘、**不得触发重排**。\n"
     "  验收必须录屏 **≥60s**（覆盖秒个位、十位、分钟进位），逐帧只允许**变化位**翻页，\n"
     "  禁止整段时钟位移/连带；记录 `artifacts/selftest/clock_flip.txt` 或等价证据。\n"
     + anchor)
assert t.count(anchor)==1
p.write_text(t.replace(anchor,add),encoding="utf-8",newline="\n"); print(p.stat().st_size)
