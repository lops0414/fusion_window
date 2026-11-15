import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')
old='''	for (int i = 0; i < 6; ++i) {
		auto& digit = clockRow.Add<ui::TextBlock>({
			.text = std::wstring(1, initial[static_cast<size_t>(i)]),
			.font = clockFont,
			.wrap = DWRITE_WORD_WRAPPING_NO_WRAP,
		});
		digit.preferredWidth = 12.0f;
		digit.accentColor = ui::rgb(0x1B2A53);
		state->digit[i] = &digit;
		if (i == 1 || i == 3) {
			auto& colon = clockRow.Add<ui::TextBlock>({
				.text = L":", .font = clockFont, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
			colon.preferredWidth = 7.0f;
			colon.accentColor = ui::rgb(0x1B2A53);
		}
	}'''
new='''	// 每一位放进固定宽度的单元容器：TextBlock 的 ContentWidth 会随文字宽度变化，
	// 直接放 Row 里会让其它位横向抖动（录屏里的“连带”）。外层定宽即彻底隔离。
	for (int i = 0; i < 6; ++i) {
		auto& cell = clockRow.Add(ui::Row{ .gap = 0, .padding = 0 });
		cell.preferredWidth = 12.0f;
		auto& digit = cell.Add<ui::TextBlock>({
			.text = std::wstring(1, initial[static_cast<size_t>(i)]),
			.font = clockFont,
			.wrap = DWRITE_WORD_WRAPPING_NO_WRAP,
		});
		digit.accentColor = ui::rgb(0x1B2A53);
		state->digit[i] = &digit;
		if (i == 1 || i == 3) {
			auto& colonCell = clockRow.Add(ui::Row{ .gap = 0, .padding = 0 });
			colonCell.preferredWidth = 7.0f;
			auto& colon = colonCell.Add<ui::TextBlock>({
				.text = L":", .font = clockFont, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
			colon.accentColor = ui::rgb(0x1B2A53);
		}
	}'''
assert old in s
s=s.replace(old,new)
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
