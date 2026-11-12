import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')
s=s.replace('page.Add<ui::Spacer>({ .grow = 0.73f });','page.Add<ui::Spacer>({ .grow = 0.50f });')
s=s.replace('page.Add<ui::Spacer>({ .grow = 0.43f });','page.Add<ui::Spacer>({ .grow = 0.20f });')
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
