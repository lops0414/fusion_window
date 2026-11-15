import pathlib
p=pathlib.Path("AGENTS.md"); t=p.read_text(encoding="utf-8").replace("\r\n","\n")
old="- 结构变更（Add/Remove）投递到帧边界合并；文本唯一副本在 `TextInput::text_`，见 R5。"
new=("- **结构变更（Add / Remove / Clear）必须允许任意线程直接调用**：调用线程只构造 facade/登记意图，\n"
     "  不得改 `children_/scene_/facades_`；由无锁 MPSC 队列投递，帧首在渲染线程合并执行（FIFO）。\n"
     "  Remove 后组件立即不可见/不可命中；返回的 facade 引用在应用前仍可安全写属性。\n"
     "  验收见 `lifecycle_cross_thread.txt`：`add=5 remove=3 clear=1 noCrash=1 over=0 pass=1`。\n"
     "- 文本唯一副本在 `TextInput::text_`，见 R5。")
assert t.count(old)==1
p.write_text(t.replace(old,new),encoding="utf-8",newline="\n"); print(p.stat().st_size)
