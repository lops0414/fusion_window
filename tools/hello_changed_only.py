import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')
s=s.replace('''			for (int i = 0; i < 6; ++i) {
				if (state->digit[i] != nullptr) {
					state->digit[i]->text = std::wstring(1, digits[static_cast<size_t>(i)]);
				}
			}''','''			// 只写真正变化的位：没变的 TextBlock 一个字节都不动，避免无谓重排/重栅格。
			for (int i = 0; i < 6; ++i) {
				if (state->digit[i] == nullptr) {
					continue;
				}
				const std::wstring one(1, digits[static_cast<size_t>(i)]);
				if (state->digit[i]->text != one) {
					state->digit[i]->text = one;
				}
			}''')
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
