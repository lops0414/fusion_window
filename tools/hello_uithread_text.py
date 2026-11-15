import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')
s=s.replace('''			// 只有变化的那一位翻页：从上方落位 + 淡入。
			state->digit[i]->animate''','''			// 只在 UI 线程改文本：TextBlock.text 的 setter 会直接改组件里的
			// std::wstring 并要求重排，从后台线程写会与渲染线程竞争（录屏里出现
			// 19:07:31 → 19:07:22 的错位就是这么来的）。后台线程只发布 packed。
			state->digit[i]->text = std::wstring(1, next[static_cast<size_t>(i)]);
			// 只有变化的那一位翻页：从上方落位 + 淡入。
			state->digit[i]->animate''')
s=s.replace('''			for (int i = 0; i < 6; ++i) {
				if (state->digit[i] != nullptr) {
					state->digit[i]->text = std::wstring(1, digits[static_cast<size_t>(i)]);
				}
			}
			state->packed.store(packed, std::memory_order_release);''','''			state->packed.store(packed, std::memory_order_release);''')
s=s.replace('''			const std::wstring digits = CurrentTimeText();
			const int packed = PackTime(digits);''','''			const int packed = PackTime(CurrentTimeText());''')
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
