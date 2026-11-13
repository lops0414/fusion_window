import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')
s=s.replace('''		for (int i = 0; i < 6; ++i) {
			if (state->digit[i] == nullptr || next[static_cast<size_t>(i)] == state->shown[static_cast<size_t>(i)]) {
				continue;
			}''','''		for (int i = 0; i < 6; ++i) {
			if (state->digit[i] == nullptr) {
				continue;
			}
			if (next[static_cast<size_t>(i)] == state->shown[static_cast<size_t>(i)]) {
				// 未变化的位必须钉在终态：动画槽若被上一次过渡留在半途，
				// 数字会以半透明/上移的“幽灵”形态出现（看起来像回跳）。
				if (static_cast<float>(state->digit[i]->translateY) != 0.0f) {
					state->digit[i]->translateY = 0.0f;
				}
				if (static_cast<float>(state->digit[i]->opacity) != 1.0f) {
					state->digit[i]->opacity = 1.0f;
				}
				continue;
			}''')
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
