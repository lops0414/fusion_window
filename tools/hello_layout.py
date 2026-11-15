import pathlib
p = pathlib.Path("src/hello_app.cpp")
s = p.read_text(encoding="utf-8")

old_root = '''	auto& form = app.Root(ui::Column{ .gap = 12, .padding = 20 });

	// 顶部行：时钟推到最右，落在系统三键下方；每位独立 TextBlock，等宽、不加粗。
	auto& topRow = form.Add(ui::Row{ .gap = 8, .padding = 0 });
	topRow.Add<ui::Spacer>({ .grow = 1.0f });
	auto& clockRow = topRow.Add(ui::Row{ .gap = 0, .padding = 0 });
	const std::tm initialTime = LocalNow();
	const std::wstring initial = PackedDigits(PackTime(initialTime));
	state->shown = initial;
	for (int i = 0; i < 6; ++i) {
		auto& digit = clockRow.Add<ui::TextBlock>({
			.text = std::wstring(1, initial[static_cast<size_t>(i)]),
			.fontSize = 22.0f,
			.bold = false,
			.fontFamily = L"Consolas",
			.wrap = DWRITE_WORD_WRAPPING_NO_WRAP,
		});
		digit.preferredWidth = 15.0f;
		digit.accentColor = ui::rgb(0x1B2A53);
		state->digit[i] = &digit;
		if (i == 1 || i == 3) {
			auto& colon = clockRow.Add<ui::TextBlock>({
				.text = L":", .fontSize = 22.0f, .bold = false, .fontFamily = L"Consolas",
				.wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
			colon.preferredWidth = 8.0f;
			colon.accentColor = ui::rgb(0x1B2A53);
		}
	}

	auto& hint = form.Add<ui::TextBlock>({ .text = L"请输入名字：", .fontSize = 14 });
	hint.accentColor = ui::rgb(0x7A2E2E);
	ui::TextInput& name = form.Add<ui::TextInput>({ .placeholder = L"名字…" });

	// 确定 / 退出 同一行，各占一半。
	auto& buttons = form.Add(ui::Row{ .gap = 12, .padding = 0 });
	auto& ok = buttons.Add<ui::Button>({ .text = L"确定", .primary = true });
	auto& quit = buttons.Add<ui::Button>({ .text = L"退出" });
	ok.stretch = 1.0f;
	quit.stretch = 1.0f;
'''

new_root = '''	auto& page = app.Root(ui::Column{ .gap = 0, .padding = 48 });

	// 顶部：时钟靠右，落在系统三键下方；UI 字体 + tabular figures，等宽数字、不加粗。
	ui::FontSpec clockFont{};
	clockFont.families = { L"Segoe UI" };
	clockFont.size = 20.0f;
	clockFont.weight = DWRITE_FONT_WEIGHT_NORMAL;
	clockFont.features.push_back(DWRITE_FONT_FEATURE{ DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1 });
	auto& topRow = page.Add(ui::Row{ .gap = 8, .padding = 0 });
	topRow.Add<ui::Spacer>({ .grow = 1.0f });
	auto& clockRow = topRow.Add(ui::Row{ .gap = 0, .padding = 0 });
	const std::tm initialTime = LocalNow();
	const std::wstring initial = PackedDigits(PackTime(initialTime));
	state->shown = initial;
	for (int i = 0; i < 6; ++i) {
		auto& digit = clockRow.Add<ui::TextBlock>({
			.text = std::wstring(1, initial[static_cast<size_t>(i)]),
			.font = clockFont,
			.wrap = DWRITE_WORD_WRAPPING_NO_WRAP,
		});
		digit.accentColor = ui::rgb(0x1B2A53);
		state->digit[i] = &digit;
		if (i == 1 || i == 3) {
			auto& colon = clockRow.Add<ui::TextBlock>({
				.text = L":", .font = clockFont, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
			colon.accentColor = ui::rgb(0x1B2A53);
		}
	}

	// 中间内容整块垂直居中：上下各一个 grow spacer；左右靠 page padding=48 等距。
	page.Add<ui::Spacer>({ .grow = 1.0f });
	auto& block = page.Add(ui::Column{ .gap = 14, .padding = 0 });
	auto& hint = block.Add<ui::TextBlock>({ .text = L"请输入名字：", .fontSize = 14 });
	hint.accentColor = ui::rgb(0x7A2E2E);
	ui::TextInput& name = block.Add<ui::TextInput>({ .placeholder = L"名字…" });
	auto& buttons = block.Add(ui::Row{ .gap = 12, .padding = 0 });
	auto& ok = buttons.Add<ui::Button>({ .text = L"确定", .primary = true });
	auto& quit = buttons.Add<ui::Button>({ .text = L"退出" });
	ok.stretch = 1.0f;
	quit.stretch = 1.0f;
	page.Add<ui::Spacer>({ .grow = 1.0f });
'''
assert old_root in s
s = s.replace(old_root, new_root)
p.write_text(s, encoding="utf-8", newline="\n")
print("ok")
