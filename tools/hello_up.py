import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')
old='''	page.Add<ui::Spacer>({ .grow = 1.0f });
	auto& block = page.Add(ui::Column{ .gap = 0, .padding = 0 });
	auto& hint = block.Add<ui::TextBlock>({ .text = L"请输入名字：", .fontSize = 14 });
	hint.accentColor = ui::rgb(0x7A2E2E);
	ui::TextInput& name = block.Add<ui::TextInput>({ .placeholder = L"名字…" });
	// 标签/输入框整体上移，和下方按钮拉开固定间距。
	block.Add<ui::Spacer>({ .height = 30.0f });
	auto& buttons = block.Add(ui::Row{ .gap = 12, .padding = 0 });
	auto& ok = buttons.Add<ui::Button>({ .text = L"确定", .primary = true });
	auto& quit = buttons.Add<ui::Button>({ .text = L"退出" });
	ok.stretch = 1.0f;
	quit.stretch = 1.0f;
	page.Add<ui::Spacer>({ .grow = 1.0f });
'''
new='''	// 竖直方向三段弹性空间：time 与红区之间 0.73、红区与按钮之间 0.43、
	// 按钮下方 1.0。这样红区大致落在“时间底边”和“按钮顶边”的垂直中点，
	// 且按钮位置不动。
	page.Add<ui::Spacer>({ .grow = 0.73f });
	auto& hint = page.Add<ui::TextBlock>({ .text = L"请输入名字：", .fontSize = 14 });
	hint.accentColor = ui::rgb(0x7A2E2E);
	ui::TextInput& name = page.Add<ui::TextInput>({ .placeholder = L"名字…" });
	page.Add<ui::Spacer>({ .grow = 0.43f });
	auto& buttons = page.Add(ui::Row{ .gap = 12, .padding = 0 });
	auto& ok = buttons.Add<ui::Button>({ .text = L"确定", .primary = true });
	auto& quit = buttons.Add<ui::Button>({ .text = L"退出" });
	ok.stretch = 1.0f;
	quit.stretch = 1.0f;
	page.Add<ui::Spacer>({ .grow = 1.0f });
'''
assert old in s
s=s.replace(old,new)
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
