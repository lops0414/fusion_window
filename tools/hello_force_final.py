import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')
s=s.replace('''	struct HelloState {
		ui::TextBlock* digit[6] = {};''','''	struct HelloState {
		ui::TextBlock* digit[6] = {};
		double animUntil[6] = {};''')
s=s.replace('''	hooks.onFrame = [state](fusion::ui::UiHost&) {
		const int packed = state->packed.load(std::memory_order_acquire);''','''	hooks.onFrame = [state](fusion::ui::UiHost&) {
		const double now = std::chrono::duration<double, std::milli>(
			std::chrono::steady_clock::now().time_since_epoch()).count();
		// 动画到点强制写终值：动画槽最后一帧若没提交，数字会停在上移/半透明状态。
		for (int i = 0; i < 6; ++i) {
			if (state->animUntil[i] > 0.0 && now >= state->animUntil[i] && state->digit[i] != nullptr) {
				state->animUntil[i] = 0.0;
				state->digit[i]->translateY = 0.0f;
				state->digit[i]->opacity = 1.0f;
			}
		}
		const int packed = state->packed.load(std::memory_order_acquire);''')
s=s.replace('''			state->digit[i]->animate(state->digit[i]->opacity, {
				{ 0.0f, 0.25f }, { 1.0f, 1.0f },
			}, ui::Timing{ .duration = 0.14, .easing = ui::Easing::EaseOut, .iterations = 1.0 });''','''			state->digit[i]->animate(state->digit[i]->opacity, {
				{ 0.0f, 0.25f }, { 1.0f, 1.0f },
			}, ui::Timing{ .duration = 0.14, .easing = ui::Easing::EaseOut, .iterations = 1.0 });
			state->animUntil[i] = now + 200.0;''')
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
