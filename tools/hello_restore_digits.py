import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')
s=s.replace('''			const int packed = PackTime(CurrentTimeText());
			// 后台线程直接写每一位的 text（R4：Property 任意线程可写），
			// 再原子发布 packed，让帧首只对变化位做翻页过渡。
			state->packed.store(packed, std::memory_order_release);''','''			const std::wstring digits = CurrentTimeText();
			const int packed = PackTime(digits);
			// 后台线程直接写每一位的 TextBlock.text（R4：任意线程可写属性；
			// seqlock 存储、帧首 commit）。文本 setter 自己会请求重绘，不显式调 RequestRedraw。
			for (int i = 0; i < 6; ++i) {
				if (state->digit[i] != nullptr) {
					state->digit[i]->text = std::wstring(1, digits[static_cast<size_t>(i)]);
				}
			}
			state->packed.store(packed, std::memory_order_release);''')
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
