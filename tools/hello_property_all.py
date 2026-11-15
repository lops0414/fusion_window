import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')
s=s.replace('''			// 后台线程直接写每一位的 TextBlock.text（任意线程可写属性）。
			for (int i = 0; i < 6; ++i) {
				if (state->digit[i] == nullptr) {
					continue;
				}
				const std::wstring one(1, digits[static_cast<size_t>(i)]);
				if (state->digit[i]->text != one) {
					state->digit[i]->text = one;
				}
			}
			state->packed.store(packed, std::memory_order_release);''','''			// 后台线程直接写 6 个 TextBlock.text；整批用 ui::property::all 提交，
			// 保证渲染线程看到的是同一帧的完整时间（不会 33:00/32:51 混帧）。
			ui::property::all([&] {
				for (int i = 0; i < 6; ++i) {
					if (state->digit[i] == nullptr) {
						continue;
					}
					const std::wstring one(1, digits[static_cast<size_t>(i)]);
					if (state->digit[i]->text != one) {
						state->digit[i]->text = one;
					}
				}
				state->packed.store(packed, std::memory_order_release);
			});''')
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
