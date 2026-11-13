import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')
s=s.replace('''		digit.accentColor = ui::rgb(0x1B2A53);
		state->digit[i] = &digit;''','''		digit.preferredWidth = 12.0f;      // 与单元同宽：文本变化不触发布局
		digit.accentColor = ui::rgb(0x1B2A53);
		state->digit[i] = &digit;''')
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
