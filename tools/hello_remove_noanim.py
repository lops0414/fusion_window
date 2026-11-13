import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')
s=s.replace('''			if (std::getenv("FUSION_HELLO_NOANIM") != nullptr) {
				continue;
			}
''','')
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
