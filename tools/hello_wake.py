import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')
s=s.replace('''			state->packed.store(packed, std::memory_order_release);''','''			state->packed.store(packed, std::memory_order_release);
			// 后台只发布原子值；叫醒渲染线程出帧，帧首再改 TextBlock 文本。
			fusion::platform::UiWindowLoop::Instance().RequestRedraw();''')
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
