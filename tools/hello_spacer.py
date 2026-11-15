import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')
s=s.replace("""	auto& gapBlock = block.Add(ui::Spacer{ .height = 30.0f });
	(void)gapBlock;""","""	block.Add<ui::Spacer>({ .height = 30.0f });""")
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
