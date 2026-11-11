// ui_api_surface_test —— api/1a 的验收（控制台工具，无窗口；R6 数值取证）。
//
// 覆盖：
//   1) Property<T>::OnChanged：0→1 通知 1 次、同值重复写不通知、Disconnect 幂等/断开后不通知、
//      槽位上限 8 + RejectedCount、持有型 Connection 的移动/析构自动断开；
//   2) LifetimeToken：owner 析构后写属性 → 回调计数不变、无悬垂（令牌在每个回调前复查）；
//   3) 可注入派发钩子：注入后写路径只"记录"，按记录顺序 DispatchNow 才进回调
//      （api/1b 的帧尾队列同序）；无订阅时钩子根本不会被调用（写成本不变）；
//   4) 8 线程 Connect/Disconnect + 写 + 派发：Signal 100 万次 Emit 计数守恒、
//      每属性 8 线程订阅/写计数守恒；
//   5) 颜色：rgb/rgba 四种重载分量断言 + WIC 目标真实渲染色块取色 #C42B1C；
//   6) Debug 下 _CrtCheckMemory == 1 且 _CrtDumpMemoryLeaks == 0（在第一次 console 之前）。
//
// 日志走 utils::console 异步队列（R2），且只在所有对象析构、CRT 校验之后才输出。

#include "ui/color.hpp"
#include "ui/core/ui_component.hpp"
#include "ui/events.hpp"

#include "utils/console.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <crtdbg.h>
#include <d2d1.h>
#include <d2d1helper.h>
#include <wincodec.h>
#include <wrl.h>

namespace {

	using Microsoft::WRL::ComPtr;

	struct Check {
		bool pass = false;
		const char* name = "";
	};

	// 固定数组 + 字面量名字：CRT 泄漏校验之前不能有"仍活着的堆对象"（vector/string）。
	constexpr std::size_t kMaxChecks = 128;
	std::array<Check, kMaxChecks> g_checks{};
	std::size_t g_checkCount = 0;
	int g_failures = 0;

	void Expect(bool condition, const char* name) {
		if (!condition) {
			++g_failures;
		}
		if (g_checkCount < g_checks.size()) {
			g_checks[g_checkCount] = Check{ condition, name };
			++g_checkCount;
		}
		else {
			++g_failures;
		}
	}

	// 基准用的"消费点"：volatile 让 Release 也不能把属性写折叠掉。
	volatile long g_benchSink = 0;

	// ------------------------------------------------------------------
	// 1) OnChanged 基本语义
	// ------------------------------------------------------------------
	void RunPropertyBasics() {
		fusion::ui::Property<int> value{ 0 };
		int hits = 0;
		int lastValue = -1;

		auto connection = value.OnChanged([&](const int& current) {
			++hits;
			lastValue = current;
		});
		Expect(connection.Connected(), "OnChanged 返回 Connected 的持有句柄");

		value = 1;
		Expect(hits == 1 && lastValue == 1, "0->1 触发 1 次且带新值");

		value = 1;
		Expect(hits == 1, "同值重复写不通知");

		value.Mutate([](int& current) { current = 1; });
		Expect(hits == 1, "Mutate 写成同值不通知");

		value.Mutate([](int& current) { current = 2; });
		Expect(hits == 2 && lastValue == 2, "Mutate 真改值通知 1 次");

		connection.Disconnect();
		Expect(!connection.Connected(), "Disconnect 后 Connected == false");
		connection.Disconnect();
		Expect(!connection.Connected(), "Disconnect 幂等（二次调用不炸）");

		value = 3;
		Expect(hits == 2, "Disconnect 后写属性不再通知");

		// 无参回调也支持（回调自己读属性）。
		int noArgHits = 0;
		fusion::ui::Property<int> second{ 0 };
		auto noArg = second.OnChanged([&noArgHits] { ++noArgHits; });
		second = 7;
		Expect(noArgHits == 1, "OnChanged 支持无参回调");
		noArg.Disconnect();
	}

	// ------------------------------------------------------------------
	// 2) Connection 移动 / 析构自动断开 + 槽位上限
	// ------------------------------------------------------------------
	void RunPropertyHandleAndSlots() {
		fusion::ui::Property<int> property{ 0 };
		int hits = 0;

		{
			auto first = property.OnChanged([&](const int&) { ++hits; });
			ui::Connection moved = std::move(first);
			Expect(!first.Connected() && moved.Connected(), "Connection 移动后源空、目标可用");
			property = 1;
			Expect(hits == 1, "移动后的句柄仍收到通知");
		}   // moved 析构：武装句柄自动断开
		property = 2;
		Expect(hits == 1, "Connection 析构自动断开");

		// 8 槽上限：第 9 个显式拒绝并计数。
		fusion::ui::Property<int> slotProperty{ 0 };
		std::array<ui::Connection, 8> connections{};
		for (std::size_t index = 0; index < connections.size(); ++index) {
			connections[index] = slotProperty.OnChanged([](const int&) {});
		}
		Expect(slotProperty.ChangedSubscriberCount() == 8, "8 个订阅全部成活");
		Expect(slotProperty.RejectedCount() == 0, "未超限时 Rejected == 0");

		auto ninth = slotProperty.OnChanged([](const int&) {});
		Expect(!ninth.Connected(), "第 9 个订阅被显式拒绝（空句柄）");
		Expect(slotProperty.RejectedCount() == 1, "超限 Rejected 计数 +1");
		Expect(slotProperty.ChangedSubscriberCount() == 8, "超限后仍是 8 个有效订阅");

		// 断开一个后可以再订阅（复用失效槽）。
		connections[0].Disconnect();
		auto reused = slotProperty.OnChanged([](const int&) {});
		Expect(reused.Connected() && slotProperty.ChangedSubscriberCount() == 8, "失效槽可复用");
	}

	// ------------------------------------------------------------------
	// 3) LifetimeToken：owner 析构后不再进回调
	// ------------------------------------------------------------------
	struct LifetimeOwner {
		ui::LifetimeToken token;
		int hits = 0;
	};

	void RunLifetimeToken() {
		fusion::ui::Property<int> property{ 0 };
		int ownerHits = 0;
		ui::Connection kept;

		{
			LifetimeOwner owner;
			kept = property.OnChanged(owner.token, [&owner, &ownerHits](const int&) {
				++owner.hits;       // 若令牌失效仍进回调就是 UAF
				++ownerHits;
			});
			Expect(kept.Connected(), "OnChanged(token, cb) 返回 Connected 句柄");
			property = 1;
			Expect(ownerHits == 1, "owner 活着时正常派发");
			Expect(owner.hits == 1, "回调读到 owner 成员（未析构）");
		}   // owner + LifetimeToken 析构：Invalidate()

		Expect(!kept.Connected(), "owner 析构后句柄 Connected == false（令牌失效）");
		property = 2;
		property = 3;
		Expect(ownerHits == 1, "owner 析构后写属性：回调计数不变、无崩溃");

		// Signal 也走同一套令牌。
		ui::Signal<int> signal;
		int signalHits = 0;
		ui::Connection signalConnection;
		{
			ui::LifetimeToken token;
			signalConnection = signal.Connect(token, [&signalHits](int) { ++signalHits; });
			signal.Emit(1);
			Expect(signalHits == 1, "Signal::Connect(token) 活着时派发");
		}
		signal.Emit(2);
		Expect(signalHits == 1, "Signal owner 析构后 Emit 不进回调");
	}

	// ------------------------------------------------------------------
	// 4) 可注入派发钩子：顺序 + 无订阅时零调用
	// ------------------------------------------------------------------
	struct RecordingSink {
		std::vector<fusion::ui::PropertyBase> pending;

		static void Dispatch(void* context, fusion::ui::PropertyBase* property) {
			static_cast<RecordingSink*>(context)->pending.push_back(*property);
		}
	};

	void RunDispatchSink() {
		fusion::ui::Property<int> first{ 0 };
		fusion::ui::Property<int> second{ 0 };
		std::vector<int> order;

		auto firstConnection = first.OnChanged([&order](const int& value) { order.push_back(value); });
		auto secondConnection = second.OnChanged([&order](const int& value) { order.push_back(value); });

		RecordingSink sink;
		fusion::ui::SetPropertyChangeSink(&RecordingSink::Dispatch, &sink);

		first = 10;
		second = 20;
		Expect(order.empty(), "注入钩子后写路径不进用户回调（api/1b 帧尾前提）");
		Expect(sink.pending.size() == 2, "两次真值变化各自入队 1 条");

		// 无订阅的属性：即使钩子已注入也不会进队列（写成本不变）。
		fusion::ui::Property<int> unsubscribed{ 0 };
		unsubscribed = 1;
		Expect(sink.pending.size() == 2, "无订阅时钩子不被调用");

		// 派发读的是"当前提交值"：api/1b 把同一帧的多次写合并成末值就靠这一点。
		for (fusion::ui::PropertyBase& pending : sink.pending) {
			pending.DispatchNow();
		}
		Expect(order == std::vector<int>{ 10, 20 }, "按记录顺序派发（FIFO）");

		sink.pending.clear();
		first = 11;
		Expect(sink.pending.size() == 1, "同一属性再次真值变化再入队 1 条");
		sink.pending[0].DispatchNow();
		Expect(order.size() == 3 && order.back() == 11, "后一条派发读到最新提交值 11");

		fusion::ui::SetPropertyChangeSink(nullptr, nullptr);
		first = 12;
		Expect(order.size() == 4 && order.back() == 12, "恢复默认：写线程立即派发");
		firstConnection.Disconnect();
		secondConnection.Disconnect();
	}

	// ------------------------------------------------------------------
	// 5) 并发：Signal 100 万次 Emit 计数守恒 + 8 线程订阅/写
	// ------------------------------------------------------------------
	void RunSignalConcurrency() {
		ui::Signal<int> signal;
		std::atomic<std::uint64_t> persistentHits{ 0 };
		std::atomic<std::uint64_t> transientHits{ 0 };
		std::atomic<std::uint64_t> accepted{ 0 };
		std::atomic<std::uint64_t> rejected{ 0 };

		// 持久订阅：整个阶段都活着；每次 Emit 必须恰好 +1。
		ui::Connection persistent = signal.Connect([&persistentHits](int value) {
			persistentHits.fetch_add(static_cast<std::uint64_t>(value), std::memory_order_relaxed);
		});
		Expect(persistent.Connected(), "Signal 持久订阅 Connected");

		constexpr int kWorkers = 8;
		constexpr int kIterations = 10000;
		std::atomic<bool> start{ false };
		std::vector<std::thread> workers;
		workers.reserve(kWorkers);
		for (int worker = 0; worker < kWorkers; ++worker) {
			workers.emplace_back([&] {
				while (!start.load(std::memory_order_acquire)) {
					std::this_thread::yield();
				}
				for (int iteration = 0; iteration < kIterations; ++iteration) {
					auto slot = signal.Connect([&transientHits](int) {
						transientHits.fetch_add(1, std::memory_order_relaxed);
					});
					if (slot.Connected()) {
						accepted.fetch_add(1, std::memory_order_relaxed);
					}
					else {
						rejected.fetch_add(1, std::memory_order_relaxed);
					}
					signal.Emit(1);
					slot.Disconnect();
				}
			});
		}
		start.store(true, std::memory_order_release);
		for (auto& worker : workers) {
			worker.join();
		}

		// 补齐到 100 万次 Emit（持久订阅仍有效）。
		constexpr std::uint64_t kTotalEmits = 1000000;
		const std::uint64_t workerEmits = static_cast<std::uint64_t>(kWorkers) * kIterations;
		for (std::uint64_t index = workerEmits; index < kTotalEmits; ++index) {
			signal.Emit(1);
		}

		Expect(persistentHits.load(std::memory_order_relaxed) == kTotalEmits,
			"1,000,000 次 Emit：持久订阅计数严格守恒");
		Expect(accepted.load(std::memory_order_relaxed) + rejected.load(std::memory_order_relaxed) == workerEmits,
			"Connect 成功数 + 拒绝数 = 尝试数（8 万次）");
		Expect(signal.RejectedCount() == rejected.load(std::memory_order_relaxed),
			"Signal::RejectedCount 与实测拒绝一致");
		Expect(signal.SlotCount() == 1, "并发结束后只剩持久订阅（1 槽）");
		(void)transientHits.load(std::memory_order_relaxed);
	}

	void RunPropertyThreadChurn() {
		constexpr int kThreads = 8;
		constexpr int kIterations = 10000;
		std::atomic<std::uint64_t> hits{ 0 };
		std::atomic<std::uint64_t> writes{ 0 };
		std::vector<std::thread> threads;
		threads.reserve(kThreads);
		for (int thread = 0; thread < kThreads; ++thread) {
			threads.emplace_back([&hits, &writes] {
				fusion::ui::Property<int> local{ 0 };
				for (int iteration = 0; iteration < kIterations; ++iteration) {
					auto connection = local.OnChanged([&hits](const int&) {
						hits.fetch_add(1, std::memory_order_relaxed);
					});
					local = local.Get() + 1;   // 每次都是真值变化
					writes.fetch_add(1, std::memory_order_relaxed);
					connection.Disconnect();   // 析构前显式退订，令牌复用
				}
			});
		}
		for (auto& thread : threads) {
			thread.join();
		}
		Expect(hits.load(std::memory_order_relaxed) == writes.load(std::memory_order_relaxed),
			"8 线程订阅/写/派发计数守恒（hits == writes）");
		Expect(writes.load(std::memory_order_relaxed) == static_cast<std::uint64_t>(kThreads) * kIterations,
			"8 线程共 8 万次写全部被派发");
	}

	// ------------------------------------------------------------------
	// 6) 颜色：四种重载的分量断言
	// ------------------------------------------------------------------
	bool Near(float actual, float expected) {
		return std::fabs(actual - expected) <= 1.0e-6f;
	}

	void RunColorOverloads() {
		const float r = 196.0f / 255.0f;   // 0xC4
		const float g = 43.0f / 255.0f;    // 0x2B
		const float b = 28.0f / 255.0f;    // 0x1C

		const D2D1_COLOR_F hexRgb = ui::rgb(0xC42B1Cu);
		Expect(Near(hexRgb.r, r) && Near(hexRgb.g, g) && Near(hexRgb.b, b) && Near(hexRgb.a, 1.0f),
			"rgb(0xRRGGBB) 分量/alpha=1");

		const D2D1_COLOR_F hexArgb = ui::rgba(0xFFC42B1Cu);
		Expect(Near(hexArgb.r, r) && Near(hexArgb.g, g) && Near(hexArgb.b, b) && Near(hexArgb.a, 1.0f),
			"rgba(0xAARRGGBB) 分量/alpha");

		const D2D1_COLOR_F intRgb = ui::rgb(196, 43, 28);
		Expect(Near(intRgb.r, r) && Near(intRgb.g, g) && Near(intRgb.b, b) && Near(intRgb.a, 1.0f),
			"rgb(int,int,int) 分量/alpha=1");

		const D2D1_COLOR_F intRgbaFloat = ui::rgba(196, 43, 28, 0.5f);
		Expect(Near(intRgbaFloat.r, r) && Near(intRgbaFloat.g, g) && Near(intRgbaFloat.b, b)
			&& Near(intRgbaFloat.a, 0.5f), "rgba(int,int,int,float) 分量/alpha");

		const D2D1_COLOR_F intRgbaByte = ui::rgba(196, 43, 28, 128);
		Expect(Near(intRgbaByte.a, 128.0f / 255.0f), "rgba(int,int,int,int) 0-255 alpha 重载");

		const D2D1_COLOR_F halfAlpha = ui::rgba(0x80C42B1Cu);
		Expect(Near(halfAlpha.a, 128.0f / 255.0f), "rgba(0xAARRGGBB) 高位 alpha = 0x80");

		// 越界分量/alpha 夹取，不产生 NaN/负值。
		const D2D1_COLOR_F clamped = ui::rgba(-20, 300, 28, 2.0f);
		Expect(Near(clamped.r, 0.0f) && Near(clamped.g, 1.0f) && Near(clamped.a, 1.0f),
			"分量 0-255、float alpha 0-1 越界夹取");
	}

	// ------------------------------------------------------------------
	// 7) 真实渲染色块 + 取色（WIC 位图上的 D2D 目标；无窗口）
	// ------------------------------------------------------------------
	bool RenderSwatchAndSample(std::uint32_t& pixel) {
		ComPtr<IWICImagingFactory> wic;
		HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
			IID_PPV_ARGS(&wic));
		if (FAILED(hr) || !wic) {
			return false;
		}

		constexpr UINT kSize = 64;
		ComPtr<IWICBitmap> bitmap;
		hr = wic->CreateBitmap(kSize, kSize, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap);
		if (FAILED(hr) || !bitmap) {
			return false;
		}

		ComPtr<ID2D1Factory> factory;
		hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf());
		if (FAILED(hr) || !factory) {
			return false;
		}

		const D2D1_RENDER_TARGET_PROPERTIES properties = D2D1::RenderTargetProperties(
			D2D1_RENDER_TARGET_TYPE_SOFTWARE,
			D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
			96.0f, 96.0f);
		ComPtr<ID2D1RenderTarget> target;
		hr = factory->CreateWicBitmapRenderTarget(bitmap.Get(), properties, &target);
		if (FAILED(hr) || !target) {
			return false;
		}

		ComPtr<ID2D1SolidColorBrush> brush;
		hr = target->CreateSolidColorBrush(ui::rgb(0xC42B1Cu), &brush);
		if (FAILED(hr) || !brush) {
			return false;
		}

		target->BeginDraw();
		target->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
		target->FillRectangle(D2D1::RectF(0.0f, 0.0f, static_cast<float>(kSize), static_cast<float>(kSize)),
			brush.Get());
		hr = target->EndDraw();
		if (FAILED(hr)) {
			return false;
		}

		WICRect rect{ 0, 0, static_cast<INT>(kSize), static_cast<INT>(kSize) };
		ComPtr<IWICBitmapLock> lock;
		hr = bitmap->Lock(&rect, WICBitmapLockRead, &lock);
		if (FAILED(hr) || !lock) {
			return false;
		}
		UINT stride = 0;
		UINT bufferSize = 0;
		BYTE* data = nullptr;
		hr = lock->GetStride(&stride);
		if (SUCCEEDED(hr)) {
			hr = lock->GetDataPointer(&bufferSize, &data);
		}
		if (FAILED(hr) || data == nullptr || stride < kSize * 4) {
			return false;
		}

		// 32bppPBGRA 在内存里是 B,G,R,A（小端 0xAARRGGBB）。
		const BYTE* center = data + (kSize / 2) * stride + (kSize / 2) * 4;
		pixel = (static_cast<std::uint32_t>(center[3]) << 24)
			| (static_cast<std::uint32_t>(center[2]) << 16)
			| (static_cast<std::uint32_t>(center[1]) << 8)
			| static_cast<std::uint32_t>(center[0]);
		return true;
	}

	void RunColorRenderSwatch() {
		std::uint32_t pixel = 0;
		const bool rendered = RenderSwatchAndSample(pixel);
		Expect(rendered, "渲染色块：D2D/WIC 目标绘制并回读完成");
		if (!rendered) {
			return;
		}
		const std::uint32_t rgbOnly = pixel & 0x00FFFFFFu;
		Expect(rgbOnly == 0x00C42B1Cu, "渲染色块取色 = #C42B1C");
		Expect(((pixel >> 24) & 0xFFu) == 0xFFu, "渲染色块 alpha = 255（不透明）");
	}

	// ------------------------------------------------------------------
	// 8) 写成本 before/after（无订阅 fast path）
	// ------------------------------------------------------------------
	// 参考实现逐行对应 HEAD 的 Property<int> 写路径：值 + 判等 + NotifyDirty（空回调链）。
	// 用来回答"无订阅时属性写成本是否变了"，不是玩具基线。
	class HeadPropertyLike {
	public:
		HeadPropertyLike() = default;
		explicit HeadPropertyLike(int initialValue) : value_(initialValue) {}

		HeadPropertyLike& operator=(const int& value) {
			Assign(value);
			return *this;
		}

		HeadPropertyLike& operator=(int&& value) {
			Assign(std::move(value));
			return *this;
		}

		const int& Get() const {
			return value_;
		}

	private:
		struct Callback {
			void (*invoke_)(void*) = nullptr;

			explicit operator bool() const {
				return invoke_ != nullptr;
			}

			void operator()() {
				if (invoke_) {
					invoke_(nullptr);
				}
			}
		};

		struct Node {
			Node* next = nullptr;
		};

		void NotifyDirty() {
			if (primaryCallback_) {
				primaryCallback_();
			}
			for (auto* node = extraCallbacks_; node != nullptr; node = node->next) {
			}
		}

		template <typename Value>
		void Assign(Value&& value) {
			if (equal_(value_, value)) {
				return;
			}
			value_ = std::forward<Value>(value);
			NotifyDirty();
		}

		int value_ = 0;
		Callback primaryCallback_{};
		Node* extraCallbacks_ = nullptr;
		std::equal_to<> equal_{};
	};

	template <typename Writer>
	double MeasureNsPerWrite(int ops, Writer&& writer) {
		const auto started = std::chrono::steady_clock::now();
		for (int index = 0; index < ops; ++index) {
			writer(index);
		}
		const double ns = std::chrono::duration<double, std::nano>(
			std::chrono::steady_clock::now() - started).count();
		return ns / static_cast<double>(ops);
	}

	double g_beforeNs = 0.0;
	double g_afterNs = 0.0;
	double g_subscribedNs = 0.0;
	long g_subscribedHits = 0;

	void RunWriteCostBench() {
		constexpr int kOps = 5000000;

		HeadPropertyLike reference;
		g_beforeNs = MeasureNsPerWrite(kOps, [&reference](int index) {
			reference = index;
			g_benchSink += reference.Get();
		});

		fusion::ui::Property<int> property{ 0 };
		g_afterNs = MeasureNsPerWrite(kOps, [&property](int index) {
			property = index;
			g_benchSink += property.Get();
		});

		// 有 1 个订阅时，每次真值变化多一次立即派发（成本数字，不参与"不变"结论）。
		auto connection = property.OnChanged([&hits = g_subscribedHits](const int&) { ++hits; });
		g_subscribedNs = MeasureNsPerWrite(kOps, [&property](int index) {
			property = kOps + index;
			g_benchSink += property.Get();
		});
		connection.Disconnect();
		Expect(g_subscribedHits == kOps, "订阅态基准：每次真值变化派发 1 次");
	}

} // namespace

int main() {
#ifndef NDEBUG
	_CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_DELAY_FREE_MEM_DF);
#endif

	CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

	RunPropertyBasics();
	RunPropertyHandleAndSlots();
	RunLifetimeToken();
	RunDispatchSink();
	RunSignalConcurrency();
	RunPropertyThreadChurn();
	RunColorOverloads();
	RunColorRenderSwatch();
	RunWriteCostBench();

	CoUninitialize();

	// 泄漏/堆校验必须在第一次 console（会起后台写线程）之前，且所有测试对象都已析构。
#ifndef NDEBUG
	const int heapOk = _CrtCheckMemory() ? 1 : 0;
	const int leaks = _CrtDumpMemoryLeaks() ? 1 : 0;
	Expect(heapOk == 1, "Debug _CrtCheckMemory == 1（堆未损坏）");
	Expect(leaks == 0, "Debug _CrtDumpMemoryLeaks == 0（无泄漏）");
#endif

	const double beforeAfterDelta = g_beforeNs > 0.0
		? (g_afterNs - g_beforeNs) / g_beforeNs * 100.0
		: 0.0;
#ifndef NDEBUG
	const char* configName = "debug";
#else
	const char* configName = "release";
#endif
	utils::console("api: bench config={} write-ns before={:.2f} after={:.2f} delta={:+.1f}% subscribed={:.2f} ops=5000000\n",
		configName, g_beforeNs, g_afterNs, beforeAfterDelta, g_subscribedNs).wait();

	for (std::size_t index = 0; index < g_checkCount; ++index) {
		const Check& check = g_checks[index];
		utils::console("api: {} {}\n", check.pass ? "PASS" : "FAIL", check.name).wait();
	}
	utils::console("api: checks={} failures={} result={}\n",
		g_checkCount, g_failures, g_failures == 0 ? "PASS" : "FAIL").wait();
	return g_failures == 0 ? 0 : 1;
}