import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')
s=s.replace("""		digit.accentColor = ui::rgb(0x1B2A53);
		state->digit[i] = &digit;""","""		digit.preferredWidth = 12.0f;
		digit.accentColor = ui::rgb(0x1B2A53);
		state->digit[i] = &digit;""")
s=s.replace("""			colon.accentColor = ui::rgb(0x1B2A53);""","""			colon.preferredWidth = 7.0f;
			colon.accentColor = ui::rgb(0x1B2A53);""")
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
