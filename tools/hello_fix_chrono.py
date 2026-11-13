import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')
s=s.replace('const std::wstring next = PackedDigits(packed);','const std::wstring next = std::format(L"{:06}", packed);')
s=s.replace('''	const std::tm initialTime = LocalNow();
	const std::wstring initial = PackedDigits(PackTime(initialTime));''','''	const std::wstring initial = CurrentTimeText();''')
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
