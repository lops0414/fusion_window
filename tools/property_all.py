import pathlib
p=pathlib.Path('include/ui/core/property.hpp'); s=p.read_text(encoding='utf-8-sig')
add = '''

// R4：`ui::property::all(fn)` —— 类似 Promise.all 的属性批量提交。
//
// 用法（任意线程）：
//   ui::property::all([&] {
//       clock[0].text = L"1";
//       ...
//   });
// 批内所有 property 仍在调用线程**直接写**（seqlock store），但帧首提交会被推迟，
// 直到整批结束后的下一帧一次性 apply，渲染线程不会看到"一半新一半旧"。
namespace fusion::ui::detail {

	inline std::atomic<int> g_propertyBatchDepth{ 0 };
	inline std::atomic<bool> g_propertyCommitActive{ false };
	inline std::atomic<bool> g_propertyBatchPending{ false };

} // namespace fusion::ui::detail

namespace fusion::ui::property {

	inline void BatchBegin() {
		using namespace fusion::ui::detail;
		g_propertyBatchPending.store(true, std::memory_order_release);
		// 只等"正在提交"的这一小段，不阻塞帧循环。
		while (g_propertyCommitActive.load(std::memory_order_acquire)) {
			std::this_thread::yield();
		}
		g_propertyBatchDepth.fetch_add(1, std::memory_order_acq_rel);
	}

	inline void BatchEnd() {
		using namespace fusion::ui::detail;
		const int depth = g_propertyBatchDepth.fetch_sub(1, std::memory_order_acq_rel) - 1;
		if (depth <= 0) {
			g_propertyBatchPending.store(false, std::memory_order_release);
			fusion::platform::UiWindowLoop::Instance().RequestRedraw();
		}
	}

	template <class Fn>
	void all(Fn&& fn) {
		BatchBegin();
		try {
			fn();
		}
		catch (...) {
			BatchEnd();
			throw;
		}
		BatchEnd();
	}

} // namespace fusion::ui::property
'''
if "namespace fusion::ui::property" not in s:
    s = s.rstrip() + add
p.write_text(s, encoding='utf-8', newline='\n')
print('ok', p.stat().st_size)
