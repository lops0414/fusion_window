import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')
s=s.replace('''			// 只在 UI 线程改文本：TextBlock.text 的 setter 会直接改组件里的
			// std::wstring 并要求重排，从后台线程写会与渲染线程竞争（录屏里出现
			// 19:07:31 → 19:07:22 的错位就是这么来的）。后台线程只发布 packed。
			state->digit[i]->text = std::wstring(1, next[static_cast<size_t>(i)]);
			// 只有变化的那一位翻页''','''			// 文本已由后台线程直接写入（TextBlock.text 走 seqlock，帧首 commit）；
			// 这里只对变化位做翻页过渡。
			// 只有变化的那一位翻页''')
s=s.replace('''			const int packed = PackTime(CurrentTimeText());
			state->packed.store(packed, std::memory_order_release);''','''			const std::wstring digits = CurrentTimeText();
			const int packed = PackTime(digits);
			// 后台线程直接改 TextBlock.text（R4：任意线程可写属性，seqlock 存储、
			// 帧首 commit 到组件；定宽单行不触发重排）。
			for (int i = 0; i < 6; ++i) {
				if (state->digit[i] != nullptr) {
					state->digit[i]->text = std::wstring(1, digits[static_cast<size_t>(i)]);
				}
			}
			state->packed.store(packed, std::memory_order_release);''')
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
