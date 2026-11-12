import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')

s=s.replace("#include <thread>","#include <thread>\n#include <stop_token>")
s=s.replace("""	auto& clockRow = topRow.Add(ui::Row{ .gap = 0, .padding = 0 });""",
"""	auto& clockRow = topRow.Add(ui::Row{ .gap = 0, .padding = 0 });
	clockRow.preferredWidth = 12.0f * 6.0f + 7.0f * 2.0f;   // 6 位 + 2 个冒号，固定宽度""")

s=s.replace("""	page.Add<ui::Spacer>({ .grow = 1.0f });
	auto& block = page.Add(ui::Column{ .gap = 14, .padding = 0 });
	auto& hint = block.Add<ui::TextBlock>({ .text = L"请输入名字：", .fontSize = 14 });
	hint.accentColor = ui::rgb(0x7A2E2E);
	ui::TextInput& name = block.Add<ui::TextInput>({ .placeholder = L"名字…" });
	auto& buttons = block.Add(ui::Row{ .gap = 12, .padding = 0 });""",
"""	page.Add<ui::Spacer>({ .grow = 1.0f });
	auto& block = page.Add(ui::Column{ .gap = 0, .padding = 0 });
	auto& hint = block.Add<ui::TextBlock>({ .text = L"请输入名字：", .fontSize = 14 });
	hint.accentColor = ui::rgb(0x7A2E2E);
	ui::TextInput& name = block.Add<ui::TextInput>({ .placeholder = L"名字…" });
	// 标签/输入框整体上移，和下方按钮拉开固定间距。
	auto& gapBlock = block.Add(ui::Spacer{ .height = 30.0f });
	(void)gapBlock;
	auto& buttons = block.Add(ui::Row{ .gap = 12, .padding = 0 });""")

s=s.replace("page.Add<ui::Spacer>({ .grow = 1.0f });\n\n\tok.OnClick","page.Add<ui::Spacer>({ .grow = 1.35f });\n\n\tok.OnClick")

s=s.replace("""	std::atomic<bool> stop{ false };
	std::thread worker([&] {
		while (!stop.load(std::memory_order_acquire)) {
			const std::tm local = LocalNow();
			const int packed = PackTime(local);
			// 后台线程直接写每一位的 text（R4：Property 任意线程可写），
			// 再原子发布 packed，让帧首只对变化位做翻页过渡。
			const std::wstring digits = PackedDigits(packed);
			for (int i = 0; i < 6; ++i) {
				if (state->digit[i] != nullptr) {
					state->digit[i]->text = std::wstring(1, digits[static_cast<size_t>(i)]);
				}
			}
			state->packed.store(packed, std::memory_order_release);
			for (int i = 0; i < 10 && !stop.load(std::memory_order_acquire); ++i) {
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
			}
		}
	});

	app.Run();

	stop.store(true, std::memory_order_release);
	worker.join();
	return 0;""",
"""	// C++20：std::jthread，析构自动 join；停止用 stop_token。
	std::jthread worker([state](std::stop_token stopToken) {
		while (!stopToken.stop_requested()) {
			const std::tm local = LocalNow();
			const int packed = PackTime(local);
			// 后台线程直接写每一位的 text（R4：Property 任意线程可写），
			// 再原子发布 packed，让帧首只对变化位做翻页过渡。
			const std::wstring digits = PackedDigits(packed);
			for (int i = 0; i < 6; ++i) {
				if (state->digit[i] != nullptr) {
					state->digit[i]->text = std::wstring(1, digits[static_cast<size_t>(i)]);
				}
			}
			state->packed.store(packed, std::memory_order_release);
			for (int i = 0; i < 10 && !stopToken.stop_requested(); ++i) {
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
			}
		}
	});

	app.Run();
	worker.request_stop();
	return 0;""")
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
