import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')
s=s.replace('''	auto& topRow = page.Add(ui::Row{ .gap = 8, .padding = 0 });
	topRow.Add<ui::Spacer>({ .grow = 1.0f });''','''	auto& topRow = page.Add(ui::Row{ .gap = 8, .padding = 0 });
	topRow.preferredHeight = 28.0f;
	// 固定宽度占位而不是 grow：窗口 760 DIP、页面 padding 48、时钟 86 DIP
	// （6×12 + 2×7）。这样时钟 x 不随内容宽度变化，避免整段亚像素位移。
	topRow.Add<ui::Spacer>({ .width = 760.0f - 2.0f * 48.0f - (12.0f * 6.0f + 7.0f * 2.0f) });''')
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
