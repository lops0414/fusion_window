import pathlib
p=pathlib.Path('include/ui/core/property.hpp'); s=p.read_text(encoding='utf-8')
s=s.replace('''	inline std::atomic<int> g_propertyBatchDepth{ 0 };
	inline std::atomic<bool> g_propertyCommitActive{ false };
	inline std::atomic<bool> g_propertyBatchPending{ false };''','''	inline std::atomic<int> g_propertyBatchDepth{ 0 };
	inline std::atomic<bool> g_propertyCommitActive{ false };
	inline std::atomic<bool> g_propertyBatchPending{ false };
	// App 注入：整批结束后叫醒渲染线程（避免 property.hpp 依赖 platform）。
	inline std::function<void()> g_propertyBatchRequestFrame;''')
s=s.replace('''			g_propertyBatchPending.store(false, std::memory_order_release);
			fusion::platform::UiWindowLoop::Instance().RequestRedraw();''','''			g_propertyBatchPending.store(false, std::memory_order_release);
			if (g_propertyBatchRequestFrame) {
				g_propertyBatchRequestFrame();
			}''')
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
