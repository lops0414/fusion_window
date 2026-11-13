import pathlib
p=pathlib.Path('src/hello_app.cpp'); s=p.read_text(encoding='utf-8')
s=s.replace('#include <ctime>\n','')
s=s.replace('#include <memory>','#include <memory>\n#include <semaphore>')
s=s.replace('''	std::tm LocalNow() {
		const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
		std::tm local{};
		localtime_s(&local, &now);
		return local;
	}

	std::wstring PackedDigits(int packed) {
		return std::format(L"{:06}", packed % 1000000);
	}''','''	// C++20 标准时间：zoned_time + current_zone，不再用 ctime/localtime_s。
	std::wstring CurrentTimeText() {
		const std::chrono::zoned_time zoned{ std::chrono::current_zone(),
			std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()) };
		return std::format(L"{:%H%M%S}", zoned);
	}''')
s=s.replace('''	int PackTime(const std::tm& local) {
		return local.tm_hour * 10000 + local.tm_min * 100 + local.tm_sec;
	}''','''	int PackTime(const std::wstring& digits) {
		int packed = 0;
		for (const wchar_t ch : digits) {
			if (ch >= L\'0\' && ch <= L\'9\') {
				packed = packed * 10 + static_cast<int>(ch - L\'0\');
			}
		}
		return packed;
	}''')
s=s.replace('''		const std::tm initialTime = LocalNow();
	const std::wstring initial = PackedDigits(PackTime(initialTime));''','''	const std::wstring initial = CurrentTimeText();''')
s=s.replace('''		const std::tm local = LocalNow();
			const int packed = PackTime(local);''','''		const std::wstring digits = CurrentTimeText();
			const int packed = PackTime(digits);''')
s=s.replace('''			const std::wstring digits = PackedDigits(packed);
			for (int i = 0; i < 6; ++i) {''','''			for (int i = 0; i < 6; ++i) {''')
s=s.replace('''	std::jthread worker([state](std::stop_token stopToken) {''','''	std::binary_semaphore wake{ 0 };
	std::jthread worker([state, &wake](std::stop_token stopToken) {''')
s=s.replace('''			for (int i = 0; i < 10 && !stopToken.stop_requested(); ++i) {
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
			}''','''			// 1s 超时等待；request_stop 后 release() 立即唤醒退出，不必等满 1s。
			(void)wake.try_acquire_for(std::chrono::seconds(1));''')
s=s.replace('''	app.Run();
	worker.request_stop();
	return 0;''','''	app.Run();
	worker.request_stop();
	wake.release();
	return 0;''')
s=s.replace('page.Add<ui::Spacer>({ .grow = 0.50f });','page.Add<ui::Spacer>({ .grow = 0.45f });')
s=s.replace('page.Add<ui::Spacer>({ .grow = 0.30f });','page.Add<ui::Spacer>({ .grow = 0.60f });')
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
