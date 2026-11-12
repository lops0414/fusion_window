import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')
s=s.replace('page.Add<ui::Spacer>({ .grow = 0.26f });','page.Add<ui::Spacer>({ .grow = 0.30f });')
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
