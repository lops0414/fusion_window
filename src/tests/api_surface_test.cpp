#include "prelude/win32_prelude.hpp"
#include <windows.h>
#include <windowsx.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <wrl.h>
import fusion;
import utils.fatal_trap;
using common::Property;   // R62：唯一实现（deps/utils/property.hpp）

// ui_api_surface_test —— api/1a + api/1b 的 headless 验收（控制台工具，无窗口）。
//
// 覆盖：
//   1) Property<T>::OnChanged 语义：真值变化才通知、同值不通知、Disconnect 幂等、
//      订阅槽无上限（内联 8 + 溢出链，零拒绝）、持有型 Connection 的移动/析构自动断开；
//   2) LifetimeToken：owner 析构后写属性 → 回调计数不变、无悬垂；
//   3) api/1b 帧尾队列：1000 属性同帧写 3 次 → 入队 1000、回调 1000、全部读末值；
//   4) Property 先于帧尾销毁：析构时从队列摘除 + alive 令牌二次校验（回调 0 次、无崩溃）；
//   5) 两宿主队列 sink 隔离（= 两个窗口各自的帧尾，Drain A 只派发 A 的属性）；
//   6) 宿主 sink 覆盖 + FIFO 顺序；全局默认 sink（SetPropertyChangeSink）兼容；
//   7) 帧尾回调里再写同一属性 → 落到下一帧，不本帧递归；
//   8) 颜色 rgb/rgba 四种重载 + WIC 目标真实渲染色块取色 #C42B1C；
//   9) Debug `_CrtCheckMemory == 1`、`_CrtDumpMemoryLeaks == 0`（第一次 console 之前）。
//
// 真实窗口的帧尾/关窗证据在 ui_api_surface_window_test（--window 模式的独立 exe：
// 它必须 include ui/api/app.hpp，而 app.hpp 的静态初始化会占 CRT 块，会污染本文件的
// 进程级泄漏判据；拆开后本文件保持和 api/1a 一样的"0 泄漏"结论）。
//
// FUSION_PROPERTY_IMMEDIATE=1 可切回 api/1a 的"写线程立即派发"（A/B 对照，两种都 PASS）。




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
	constexpr std::size_t kMaxChecks = 160;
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

	volatile long g_benchSink = 0;

	bool ImmediateMode() {
		return ui::facade::PropertyImmediateDispatchEnabled();
	}

	// ------------------------------------------------------------------
	// 1) OnChanged 基本语义（无宿主队列时退化为立即派发）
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

		int noArgHits = 0;
		fusion::ui::Property<int> second{ 0 };
		auto noArg = second.OnChanged([&noArgHits] { ++noArgHits; });
		second = 7;
		Expect(noArgHits == 1, "OnChanged 支持无参回调");
		noArg.Disconnect();
	}

	// ------------------------------------------------------------------
	// 2) Connection 移动 / 析构自动断开 + 订阅槽无上限（R4：内联 8 + 溢出链）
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
		}
		property = 2;
		Expect(hits == 1, "Connection 析构自动断开");

		fusion::ui::Property<int> slotProperty{ 0 };
		std::array<ui::Connection, 8> connections{};
		for (std::size_t index = 0; index < connections.size(); ++index) {
			connections[index] = slotProperty.OnChanged([](const int&) {});
		}
		Expect(slotProperty.ChangedSubscriberCount() == 8, "8 个订阅全部成活");
		Expect(slotProperty.RejectedCount() == 0, "未超限时 Rejected == 0");
		Expect(slotProperty.InlineChangedCount() == 8, "8 个订阅全部落在内联槽");
		Expect(slotProperty.OverflowChangedCount() == 0, "8 个以内不进溢出链");

		// R4：订阅槽无上限——第 9 个起挂溢出链，**不再拒绝**（旧 api/1a 的 8 槽上限已废）。
		auto ninth = slotProperty.OnChanged([](const int&) {});
		Expect(ninth.Connected(), "第 9 个订阅成功（内联 8 + 溢出链，无上限）");
		Expect(slotProperty.RejectedCount() == 0, "第 9 个不再计入 Rejected（订阅路径零拒绝）");
		Expect(slotProperty.ChangedSubscriberCount() == 9, "第 9 个计入有效订阅数");
		Expect(slotProperty.OverflowChangedCount() == 1, "第 9 个落在溢出链");

		connections[0].Disconnect();
		auto reused = slotProperty.OnChanged([](const int&) {});
		Expect(reused.Connected() && slotProperty.ChangedSubscriberCount() == 9, "断开后可继续订阅（仍 9 个有效）");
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
		}

		Expect(!kept.Connected(), "owner 析构后句柄 Connected == false（令牌失效）");
		property = 2;
		property = 3;
		Expect(ownerHits == 1, "owner 析构后写属性：回调计数不变、无崩溃");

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
	// 4) 帧尾队列：1000 属性同帧写 3 次 → 1000 回调、读末值
	// ------------------------------------------------------------------
	void RunFrameEndDedupe() {
		constexpr int kProps = 1000;
		constexpr int kWrites = 3;
		const bool immediate = ImmediateMode();

		ui::facade::PropertyChangeQueue queue;
		std::vector<std::unique_ptr<fusion::ui::Property<int>>> properties;
		std::vector<ui::Connection> connections;
		std::vector<int> lastValues(static_cast<std::size_t>(kProps), -1);
		std::atomic<int> hits{ 0 };
		{
			ui::facade::PropertyDispatchScope scope(&queue);
			properties.reserve(kProps);
			for (int index = 0; index < kProps; ++index) {
				properties.push_back(std::make_unique<fusion::ui::Property<int>>(0));
				connections.push_back(properties.back()->OnChanged(
					[&lastValues, &hits, index](const int& current) {
						lastValues[static_cast<std::size_t>(index)] = current;
						hits.fetch_add(1, std::memory_order_relaxed);
					}));
			}
			// 同一帧（Drain 之前）：每个属性写 3 次，末值 = 3。
			for (int write = 1; write <= kWrites; ++write) {
				for (int index = 0; index < kProps; ++index) {
					*properties[static_cast<std::size_t>(index)] = write;
				}
			}
		}

		if (immediate) {
			Expect(hits.load() == kProps * kWrites, "immediate 模式：每次真值写各回调 1 次（A/B 对照）");
			Expect(queue.PostedCount() == 0, "immediate 模式：不入宿主队列");
		}
		else {
			Expect(hits.load() == 0, "写路径不直接进回调（帧尾前 0 次）");
			Expect(queue.PostedCount() == static_cast<std::uint64_t>(kProps),
				"1000 属性同帧写 3 次 → 入队 1000 条（per-property 去重）");
			const std::size_t drained = queue.Drain();
			Expect(drained == static_cast<std::size_t>(kProps), "帧尾 Drain 派发 1000 条");
			Expect(hits.load() == kProps, "总回调 = 1000（不是 3000）");
		}

		bool allFinal = true;
		for (int index = 0; index < kProps; ++index) {
			if (lastValues[static_cast<std::size_t>(index)] != kWrites) {
				allFinal = false;
			}
		}
		Expect(allFinal, "每个回调读到的都是末值 3");
		Expect(queue.PendingApprox() == 0, "Drain 后队列空");
	}

	// ------------------------------------------------------------------
	// 5) Property 先于帧尾销毁：摘除 + alive 二次校验
	// ------------------------------------------------------------------
	void RunDestroyBeforeFrameEnd() {
		const bool immediate = ImmediateMode();
		ui::facade::PropertyChangeQueue queue;
		int hits = 0;
		ui::Connection keepAlive;
		{
			ui::facade::PropertyDispatchScope scope(&queue);
			auto property = std::make_unique<fusion::ui::Property<int>>(0);
			keepAlive = property->OnChanged([&hits](const int&) { ++hits; });
			*property = 1;
			property.reset();   // 先于帧尾销毁：队列里那份视图必须失效
		}
		Expect(queue.CanceledCount() == 1, "Property 析构：从待派发队列摘除（登记取消 id）");
		const std::size_t drained = queue.Drain();
		Expect(hits == (immediate ? 1 : 0), "先于帧尾销毁：之后不再进回调、无崩溃");
		Expect(drained == 0, "摘除后帧尾不派发该属性（立即模式下本来就没入队）");
		Expect(queue.PendingApprox() == 0, "摘除后队列空");
		keepAlive.Disconnect();
	}

	// ------------------------------------------------------------------
	// 6) 两宿主队列 sink 隔离（= 两个窗口各自的帧尾）
	// ------------------------------------------------------------------
	void RunQueueIsolation() {
		const bool immediate = ImmediateMode();
		ui::facade::PropertyChangeQueue queueA;
		ui::facade::PropertyChangeQueue queueB;
		int hitsA = 0;
		int hitsB = 0;

		std::vector<std::unique_ptr<fusion::ui::Property<int>>> propertiesA;
		std::vector<ui::Connection> connectionsA;
		{
			ui::facade::PropertyDispatchScope scope(&queueA);
			for (int index = 0; index < 10; ++index) {
				propertiesA.push_back(std::make_unique<fusion::ui::Property<int>>(0));
				connectionsA.push_back(propertiesA.back()->OnChanged([&hitsA](const int&) { ++hitsA; }));
				*propertiesA.back() = 1;
			}
		}

		std::vector<std::unique_ptr<fusion::ui::Property<int>>> propertiesB;
		std::vector<ui::Connection> connectionsB;
		{
			ui::facade::PropertyDispatchScope scope(&queueB);
			for (int index = 0; index < 7; ++index) {
				propertiesB.push_back(std::make_unique<fusion::ui::Property<int>>(0));
				connectionsB.push_back(propertiesB.back()->OnChanged([&hitsB](const int&) { ++hitsB; }));
				*propertiesB.back() = 2;
			}
		}

		if (immediate) {
			Expect(queueA.PostedCount() == 0 && queueB.PostedCount() == 0,
				"immediate 模式：两队列都未入队（A/B 对照）");
			Expect(hitsA == 10 && hitsB == 7, "immediate 模式：写线程直接派发");
		}
		else {
			Expect(queueA.PostedCount() == 10 && queueB.PostedCount() == 7,
				"两宿主队列各自入队 10/7 条（订阅时按 host 路由，互不串）");
			queueA.Drain();
			Expect(hitsA == 10 && hitsB == 0, "Drain A 只派发 A 的 10 个属性");
			queueB.Drain();
			Expect(hitsB == 7, "Drain B 只派发 B 的 7 个属性");
		}
		Expect(queueA.PendingApprox() == 0 && queueB.PendingApprox() == 0, "两队列 Drain 后都空");
	}

	// ------------------------------------------------------------------
	// 7) 宿主 sink 覆盖 + FIFO 顺序；全局默认 sink 兼容
	// ------------------------------------------------------------------
	struct RecordingSink {
		std::vector<fusion::ui::PropertyBase> pending;

		static void Dispatch(void* context, fusion::ui::PropertyBase* property) {
			static_cast<RecordingSink*>(context)->pending.push_back(*property);
		}
	};

	void RunSinkOverride() {
		const bool immediate = ImmediateMode();
		ui::facade::PropertyChangeQueue queue;
		auto first = std::make_unique<fusion::ui::Property<int>>(0);
		auto second = std::make_unique<fusion::ui::Property<int>>(0);
		std::vector<int> order;
		ui::Connection firstConnection;
		ui::Connection secondConnection;
		{
			ui::facade::PropertyDispatchScope scope(&queue);
			firstConnection = first->OnChanged([&order] { order.push_back(1); });
			secondConnection = second->OnChanged([&order] { order.push_back(2); });
			*first = 10;
			*second = 20;
		}

		RecordingSink sink;
		queue.SetSink(&RecordingSink::Dispatch, &sink);
		const std::size_t drained = queue.Drain();
		if (immediate) {
			Expect(drained == 0 && sink.pending.empty(), "immediate 模式：sink 不参与（A/B 对照）");
			Expect(order == std::vector<int>{ 1, 2 }, "immediate 模式：写顺序即回调顺序");
		}
		else {
			Expect(drained == 2, "宿主 sink 覆盖：帧尾把 2 条交给 sink");
			Expect(sink.pending.size() == 2, "sink 收到 2 条（不直接调用户回调）");
			for (fusion::ui::PropertyBase& pending : sink.pending) {
				pending.DispatchNow();
			}
			Expect(order == std::vector<int>{ 1, 2 }, "按入队顺序派发（FIFO）");
		}
		firstConnection.Disconnect();
		secondConnection.Disconnect();
	}

	void RunGlobalDefaultSink() {
		const bool immediate = ImmediateMode();
		RecordingSink sink;
		fusion::ui::SetPropertyChangeSink(&RecordingSink::Dispatch, &sink);
		int hits = 0;
		{
			fusion::ui::Property<int> property{ 0 };
			auto connection = property.OnChanged([&hits](const int&) { ++hits; });
			property = 5;

			if (immediate) {
				Expect(hits == 1 && sink.pending.empty(), "immediate 模式：全局 sink 不参与（A/B 对照）");
			}
			else {
				Expect(hits == 0 && sink.pending.empty(), "全局默认 sink：写只入队，未进回调");
				fusion::ui::DrainDefaultPropertyDispatchQueue();
				Expect(sink.pending.size() == 1, "全局默认队列 Drain 把 1 条交给 sink");
				for (fusion::ui::PropertyBase& pending : sink.pending) {
					pending.DispatchNow();
				}
				Expect(hits == 1, "全局默认 sink 派发后回调 1 次");
			}
			connection.Disconnect();
		}   // Property 析构：向全局队列登记取消节点
		// 再 Drain 一次把取消节点收掉（宿主侧由 PropertyChangeQueue 析构统一回收；
		// 这里用进程级默认队列，必须显式驱动一次帧尾，CRT 才干净）。
		fusion::ui::DrainDefaultPropertyDispatchQueue();

		fusion::ui::SetPropertyChangeSink(nullptr, nullptr);
		ui::facade::SetDefaultPropertyDispatchQueue(nullptr);   // 恢复：后续用例回到立即派发
	}

	void RunCallbackRewriteNextFrame() {
		const bool immediate = ImmediateMode();
		ui::facade::PropertyChangeQueue queue;
		fusion::ui::Property<int> property{ 0 };
		int hits = 0;
		ui::Connection connection;
		{
			ui::facade::PropertyDispatchScope scope(&queue);
			connection = property.OnChanged([&](const int& current) {
				++hits;
				if (current == 1) {
					property = 2;   // 回调里再写
				}
			});
			property = 1;
		}
		if (immediate) {
			Expect(hits == 2, "immediate 模式：回调里写同属性同步递归（旧行为）");
		}
		else {
			queue.Drain();
			Expect(hits == 1, "帧尾回调里写同属性：本帧只派发 1 次");
			Expect(queue.PendingApprox() == 1, "回调里的写落到下一帧（队列里 1 条）");
			queue.Drain();
			Expect(hits == 2 && queue.PendingApprox() == 0, "下一帧派发该末值");
		}
		connection.Disconnect();
	}

	// ------------------------------------------------------------------
	// 8) 颜色：四种重载的分量断言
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

		const D2D1_COLOR_F clamped = ui::rgba(-20, 300, 28, 2.0f);
		Expect(Near(clamped.r, 0.0f) && Near(clamped.g, 1.0f) && Near(clamped.a, 1.0f),
			"分量 0-255、float alpha 0-1 越界夹取");
	}

	// ------------------------------------------------------------------
	// 9) 真实渲染色块 + 取色（WIC 位图上的 D2D 目标；无窗口）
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
	// 10) 写成本 before/after（无订阅 fast path）
	// ------------------------------------------------------------------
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

		auto connection = property.OnChanged([&hits = g_subscribedHits](const int&) { ++hits; });
		g_subscribedNs = MeasureNsPerWrite(kOps, [&property](int index) {
			property = kOps + index;
			g_benchSink += property.Get();
		});
		connection.Disconnect();
		Expect(g_subscribedHits == kOps, "订阅态基准：每次真值变化派发 1 次");
	}

} // namespace

#ifndef NDEBUG
namespace {
	struct MemDelta {
		const char* name = "";
		long blocks = 0;
		long long size = 0;
	};

	std::array<MemDelta, 24> g_memDeltas{};
	int g_memDeltaCount = 0;

	struct MemWatch {
		explicit MemWatch(const char* label) : name(label) {
			_CrtMemCheckpoint(&before);
		}

		~MemWatch() {
			_CrtMemState after;
			_CrtMemState diff;
			_CrtMemCheckpoint(&after);
			_CrtMemDifference(&diff, &before, &after);
			if (g_memDeltaCount < static_cast<int>(g_memDeltas.size())) {
				g_memDeltas[static_cast<std::size_t>(g_memDeltaCount)] = MemDelta{ name,
					static_cast<long>(diff.lCounts[1]), static_cast<long long>(diff.lSizes[1]) };
				++g_memDeltaCount;
			}
		}

		const char* name = "";
		_CrtMemState before{};
	};
}
#define MEM_WATCH(label) MemWatch memWatch##__LINE__(label)
#else
#define MEM_WATCH(label) do { } while (0)
#endif

int main() {
#ifndef NDEBUG
	_CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_DELAY_FREE_MEM_DF);
	_CrtSetReportMode(_CRT_WARN, _CRTDBG_MODE_FILE);
	_CrtSetReportFile(_CRT_WARN, _CRTDBG_FILE_STDERR);
#endif

	CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

	{
		MEM_WATCH("basics");
		RunPropertyBasics();
	}
	{
		MEM_WATCH("handles+slots");
		RunPropertyHandleAndSlots();
	}
	{
		MEM_WATCH("lifetime");
		RunLifetimeToken();
	}
	{
		MEM_WATCH("frame-end-dedupe");
		RunFrameEndDedupe();
	}
	{
		MEM_WATCH("destroy-before-tail");
		RunDestroyBeforeFrameEnd();
	}
	{
		MEM_WATCH("queue-isolation");
		RunQueueIsolation();
	}
	{
		MEM_WATCH("sink-override");
		RunSinkOverride();
	}
	{
		MEM_WATCH("global-default-sink");
		RunGlobalDefaultSink();
	}
	{
		MEM_WATCH("callback-rewrite");
		RunCallbackRewriteNextFrame();
	}
	{
		MEM_WATCH("colors");
		RunColorOverloads();
	}
	{
		MEM_WATCH("color-swatch");
		RunColorRenderSwatch();
	}
	{
		MEM_WATCH("bench");
		RunWriteCostBench();
	}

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
	utils::console("api: dispatch mode={}\n", ImmediateMode() ? "immediate(FUSION_PROPERTY_IMMEDIATE=1)" : "host-frame-tail").wait();
#ifndef NDEBUG
	for (int index = 0; index < g_memDeltaCount; ++index) {
		utils::console("api: memdelta {} blocks={} bytes={}\n",
			g_memDeltas[static_cast<std::size_t>(index)].name,
			g_memDeltas[static_cast<std::size_t>(index)].blocks,
			g_memDeltas[static_cast<std::size_t>(index)].size).wait();
	}
#endif

	for (std::size_t index = 0; index < g_checkCount; ++index) {
		const Check& check = g_checks[index];
		utils::console("api: {} {}\n", check.pass ? "PASS" : "FAIL", check.name).wait();
	}
	utils::console("api: checks={} failures={} result={}\n",
		g_checkCount, g_failures, g_failures == 0 ? "PASS" : "FAIL").wait();
	return g_failures == 0 ? 0 : 1;
}