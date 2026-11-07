#pragma once

// ui::App —— v2 的唯一边界门面（docs/API_DESIGN.md §1/§2）。
//
// 这一版是「影子层」：不重写渲染，内部仍然是 fusion::platform::detail::RunUiWindow +
// 现有的 fusion::ui::UiHost / Component / Layout 体系；对外只暴露 App/Container/Widgets/Events。
//
// 生命周期：
//   · 构造：建 DirectWrite 工厂 → 起 UI 线程跑 RunUiWindow → 等到窗口真正创建
//     后返回（所以构造完成时 HWND、消息循环、渲染线程都已经就绪）；
//   · 构建场景：构造返回后、Run() 之前调用 Root()/Add<T>()。Add 只把 facade 与
//     底层 detail::Xxx 建出来，真正的 fusion::ui::UiHost 在 Run() 时由渲染线程组装；
//   · Run()：提交场景并阻塞，直到窗口关闭 / Quit()；返回后可以安全析构；
//   · Quit()：任意线程可调用，向窗口投 WM_CLOSE（走平台的正常关闭序列）。
//
// 线程契约（R27）：
//   | 操作                    | 允许线程 | 同步机制            | 最坏阻塞 |
//   | SetTitle / Quit         | 任意     | SetWindowTextW / 投递 | 一次窗口消息 |
//   | 属性写（widget.text…）  | 任意     | 第 1 步直写底层 Property | 一次赋值 |
//   | Root()/Add<T>()         | 调用线程（Run 之前） | 第 4 步改为帧边界投递 | 本步同步建对象 |
//   | 订阅/退订               | 任意     | 原子取消标志        | 一次原子操作 |
//   | 回调                    | 触发线程 | 不持 GUI 锁         | 0 |
//
// 本步明确没做的：Add/Remove 的帧边界投递（第 4 步）、属性无锁 cell（第 4 步）、
// 订阅表无锁化（第 5 步）、全部 24 控件与 Row/ScrollView（第 5/6 步）。

#include "platform/ui_window.hpp"

#include "ui/events.hpp"
#include "ui/layout.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include "utils/aver.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <semaphore>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ui {

	struct AppOptions {
		std::wstring title = L"Fusion App";
		struct {
			float w, h;
		} size{ 1148, 695 };
		bool resizable = true;
	};

	namespace detail {

		// 场景里的一项：facade 由 App 持有，底层 fusion::ui::UIComponent 由 Host 持有。
		// Run() 时渲染线程把 component 从 facade 手里接管（ReleaseComponent）。
		struct SceneEntry {
			std::string id;
			WidgetFacade* facade = nullptr;
			float height = 0.0f;
			bool focusable = false;
		};

		// Column 的布局实现。高度来源有两级：
		//   1) facade 的 PreferredHeight()（Add 时写进 heights_）；
		//   2) 没有登记时按控件类型查内置表。
		class ColumnLayout final : public fusion::ui::LayoutBase {
		public:
			ColumnLayout(Column options, std::unordered_map<const fusion::ui::UIComponent*, float> heights)
				: options_(options), heights_(std::move(heights)) {
			}

			float Arrange(std::span<fusion::ui::UIComponent*> items, const D2D1_RECT_F& bounds, float, float scrollOffset = 0.0f) override {
				const float left = bounds.left + options_.padding;
				const float right = (std::max)(left + 1.0f, bounds.right - options_.padding);
				float y = bounds.top + options_.padding - scrollOffset;
				float contentHeight = options_.padding;
				bool hasVisibleItem = false;
				for (fusion::ui::UIComponent* item : items) {
					if (!item || !item->Visible()) {
						continue;
					}
					const float height = (std::max)(1.0f, HeightOf(*item));
					item->SetLayoutManagedBounds(D2D1::RectF(left, y, right, y + height));
					y += height + options_.gap;
					if (hasVisibleItem) {
						contentHeight += options_.gap;
					}
					contentHeight += height;
					hasVisibleItem = true;
				}
				return contentHeight + options_.padding;
			}

		private:
			float HeightOf(const fusion::ui::UIComponent& component) const {
				const auto found = heights_.find(&component);
				if (found != heights_.end()) {
					return found->second;
				}
				return DefaultPreferredHeight(component);
			}

			// 控件自身没有 PreferredHeight() 时的内置高度表。
			static float DefaultPreferredHeight(const fusion::ui::UIComponent& component) {
				if (const auto* input = dynamic_cast<const fusion::ui::detail::TextInput*>(&component); input) {
					return input->IsMultiline() ? 132.0f : 60.0f;
				}
				if (dynamic_cast<const fusion::ui::detail::Button*>(&component)) {
					return 44.0f;
				}
				if (dynamic_cast<const fusion::ui::detail::TextBlock*>(&component)) {
					return 26.0f;
				}
				if (dynamic_cast<const fusion::ui::detail::ListBox*>(&component)) {
					return 132.0f;
				}
				if (dynamic_cast<const fusion::ui::detail::Checkbox*>(&component)) {
					return 32.0f;
				}
				if (dynamic_cast<const fusion::ui::detail::Switch*>(&component)) {
					return 32.0f;
				}
				return 32.0f;
			}

			Column options_{};
			std::unordered_map<const fusion::ui::UIComponent*, float> heights_;
		};

		// 最小 SceneHost：复用 gallery 的卡片/滚动/命中索引通路，但只搭一列内容。
		// 两张卡片都必须存在（fusion::ui::UiHost::Arrange 单栏分支仍会访问 leftCard_）；
		// singleColumn 模式会隐藏左卡、只显示右卡。
		class ShadowHost final : public fusion::ui::UiHost {
		public:
			ShadowHost(fusion::ui::GraphicsContext graphics, fusion::ui::HostCallbacks callbacks,
				std::vector<SceneEntry> entries, Column column, Theme theme)
				: fusion::ui::UiHost(std::move(graphics), std::move(callbacks)),
				  theme_(std::move(theme)),
				  column_(column) {
				InitializeScene();
				Build(std::move(entries), column_);
			}

			~ShadowHost() override {
				for (WidgetFacade* facade : facades_) {
					if (facade) {
						facade->OnHostDestroyed();
					}
				}
			}

		private:
			void Build(std::vector<SceneEntry> entries, Column column) {
				// 卡片本身透明：根背景由交换链的 clearColor 画，卡片只负责内容裁剪/
				// 滚动/命中。这样窗口边缘不会出现卡片的圆角描边。
				const D2D1_COLOR_F transparent{ 0.0f, 0.0f, 0.0f, 0.0f };
				D2D1_COLOR_F accentSoft = theme_.accentColor;
				accentSoft.a = 0.14f;

				auto leftCard = std::make_unique<fusion::ui::detail::ScrollArea>(transparent, transparent, theme_.accentColor, accentSoft);
				leftCard->bounds = D2D1::RectF(0.0f, 0.0f, 1.0f, 1.0f);
				leftCard->zIndex = 0;
				fusion::ui::detail::ScrollArea* leftRaw = leftCard.get();
				AddSceneComponent("ui.app.card.left", std::move(leftCard), fusion::ui::SceneGraph::Lane::Floating, false);

				auto rightCard = std::make_unique<fusion::ui::detail::ScrollArea>(transparent, transparent, theme_.accentColor, accentSoft);
				rightCard->bounds = D2D1::RectF(0.0f, 0.0f, 1.0f, 1.0f);
				rightCard->zIndex = 0;
				fusion::ui::detail::ScrollArea* rightRaw = rightCard.get();
				AddSceneComponent("ui.app.card.right", std::move(rightCard), fusion::ui::SceneGraph::Lane::Floating, false);

				SetCardSurfaces(leftRaw, rightRaw);
				SetContentLayout(true, 0.0f);
				SetCacheDiagnostics(false);

				std::unordered_map<const fusion::ui::UIComponent*, float> heights;
				for (const SceneEntry& entry : entries) {
					if (entry.facade && entry.facade->Component()) {
						heights.emplace(entry.facade->Component(), entry.height);
					}
				}
				SetRootLayout(std::make_unique<ColumnLayout>(column, std::move(heights)));

				for (SceneEntry& entry : entries) {
					if (!entry.facade) {
						continue;
					}
					facades_.push_back(entry.facade);
					std::unique_ptr<fusion::ui::UIComponent> component = entry.facade->ReleaseComponent();
					if (!component) {
						continue;
					}
					component->bounds = D2D1::RectF(0.0f, 0.0f, 1.0f, entry.height);
					component->zIndex = 1;
					AddSceneComponent(entry.id, std::move(component), fusion::ui::SceneGraph::Lane::RightCard, entry.focusable);
				}
			}

			Theme theme_{};
			Column column_{};
			std::vector<WidgetFacade*> facades_;
		};

	} // namespace detail

	class App {
	public:
		explicit App(AppOptions options = {});
		~App();

		App(const App&) = delete;
		App& operator=(const App&) = delete;
		App(App&&) = delete;
		App& operator=(App&&) = delete;

		// 根容器。Column 参数只在第一次 Add 之前生效。
		Container& Root(Column options = {});

		// 主题：建议在 Root()/Add() 之前调用；运行期替换只影响之后创建的控件与根背景。
		void SetTheme(Theme theme);
		[[nodiscard]] const Theme& GetTheme() const {
			return theme_;
		}

		// 任意线程：改窗口标题。窗口未就绪时忽略（构造返回后一定已就绪）。
		void SetTitle(std::wstring_view title);

		// 任意线程：正常关闭（投 WM_CLOSE，走平台的 DestroyWindow → join 渲染线程）。
		void Quit();

		// 阻塞跑消息循环；返回即退出（窗口关闭或 Quit）。只能调用一次。
		int Run();

	private:
		template <typename T>
		T& AddWidget(typename T::Options options);

		friend class Container;

		void RunUiThread();
		void OnWindowCreated(HWND hwnd);
		void AbortPendingScene();
		std::unique_ptr<fusion::ui::UiHost> BuildHost(fusion::ui::GraphicsContext graphics, fusion::ui::HostCallbacks callbacks);
		[[nodiscard]] D2D1_RECT_F RootViewport() const;

		AppOptions options_{};
		Theme theme_{};
		detail::WidgetContext widgetContext_{};
		std::unique_ptr<Container> root_;
		std::vector<detail::SceneEntry> scene_;
		std::vector<std::unique_ptr<WidgetFacade>> facades_;
		std::size_t sceneCounter_ = 0;
		Column column_{};

		std::atomic<bool> sceneCommitted_{ false };
		std::atomic<bool> quitRequested_{ false };
		std::atomic<bool> ran_{ false };
		std::atomic<HWND> hwnd_{ nullptr };
		std::atomic<bool> windowSignaled_{ false };
		std::binary_semaphore windowReady_{ 0 };
		std::thread uiThread_;

		fusion::platform::UiWindowConfig config_{};
		fusion::platform::UiWindowHooks hooks_{};

		std::mutex sceneMutex_;
		std::condition_variable sceneCv_;
		bool sceneReady_ = false;
		bool abortPending_ = false;
		int exitCode_ = 0;
	};

	// ------------------------------------------------------------------
	// App 实现
	// ------------------------------------------------------------------

	inline App::App(AppOptions options)
		: options_(std::move(options)) {
		aver::verify(!options_.title.empty(), "App 标题不能为空：窗口标题是用户唯一能看到的身份");
		aver::verify(options_.size.w >= 1.0f && options_.size.h >= 1.0f,
			"App 初始尺寸必须为正：逻辑宽高会直接乘 DPI 缩放去建窗口");

		Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory;
		const HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
			__uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwriteFactory.GetAddressOf()));
		aver::verify(SUCCEEDED(hr) && dwriteFactory,
			"App 构造失败：DirectWrite 工厂创建失败，所有文本控件都无法排版");
		widgetContext_.dwriteFactory = dwriteFactory;
		widgetContext_.theme = theme_;
		// 属性写后叫醒渲染线程：facade 的 setter 已经只做一次赋值 + 一次 notify。
		widgetContext_.requestRedraw = [] {
			fusion::platform::UiWindowLoop::Instance().RequestRedraw();
		};

		root_ = std::make_unique<Container>(this);

		config_.title = options_.title.c_str();
		config_.logicalWidth = (std::max)(1, static_cast<int>(std::lround(options_.size.w)));
		config_.logicalHeight = (std::max)(1, static_cast<int>(std::lround(options_.size.h)));
		config_.resizable = options_.resizable;
		config_.clearColor = theme_.surfaceColor;

		hooks_.buildHost = [this](fusion::ui::GraphicsContext graphics, fusion::ui::HostCallbacks callbacks) {
			return BuildHost(std::move(graphics), std::move(callbacks));
		};
		hooks_.onCreated = [this](HWND hwnd) { OnWindowCreated(hwnd); };
		// 卡片布局在 fusion::ui::UiHost 内部自带 24 的视口内缩 + 2 的内容内缩；这里把
		// hostViewport 反向扩 26，让卡片内容坐标精确落在客户区 (0,0,w,h)，
		// Column 的 bounds 才是真正的"窗口内容区"。
		hooks_.hostViewport = [this]() { return RootViewport(); };

		uiThread_ = std::thread([this]() { RunUiThread(); });
		windowReady_.acquire();
		aver::verify(hwnd_.load(std::memory_order_acquire) != nullptr,
			"App 构造失败：窗口没有创建出来（CreateWindowEx 失败或 RunUiWindow 提前退出）");
	}

	inline App::~App() {
		// Run() 正常返回后 uiThread_ 已经 join；没调用 Run() 就析构时在这里收口。
		if (uiThread_.joinable()) {
			AbortPendingScene();
			if (HWND hwnd = hwnd_.load(std::memory_order_acquire)) {
				PostMessageW(hwnd, WM_CLOSE, 0, 0);
			}
			uiThread_.join();
		}
	}

	inline Container& App::Root(Column options) {
		// 单线程约束：结构/布局参数在 Run() 之前设置（第 4 步再谈帧边界投递）。
		if (scene_.empty()) {
			column_ = options;
			root_->SetLayoutOptions(options);
		}
		return *root_;
	}

	inline void App::SetTheme(Theme theme) {
		theme_ = theme;
		widgetContext_.theme = theme;
	}

	inline void App::SetTitle(std::wstring_view title) {
		std::wstring copy(title);
		if (HWND hwnd = hwnd_.load(std::memory_order_acquire)) {
			SetWindowTextW(hwnd, copy.c_str());
		}
	}

	inline void App::Quit() {
		quitRequested_.store(true, std::memory_order_release);
		// 如果宿主还没建（Run 之前就 Quit），把渲染线程从 buildHost 的等待里放出来，
		// 否则 WM_DESTROY 里 join 渲染线程会死锁。
		AbortPendingScene();
		if (HWND hwnd = hwnd_.load(std::memory_order_acquire)) {
			PostMessageW(hwnd, WM_CLOSE, 0, 0);
		}
	}

	inline int App::Run() {
		bool alreadyRan = ran_.exchange(true, std::memory_order_acq_rel);
		aver::verify(!alreadyRan, "App::Run 只能调用一次：第二次调用没有可运行的消息循环");
		sceneCommitted_.store(true, std::memory_order_release);
		{
			std::lock_guard<std::mutex> lock(sceneMutex_);
			sceneReady_ = true;
		}
		sceneCv_.notify_all();
		if (uiThread_.joinable()) {
			uiThread_.join();
		}
		return exitCode_;
	}

	inline void App::RunUiThread() {
		exitCode_ = fusion::platform::RunUiWindow(config_, hooks_);
		bool expected = false;
		if (windowSignaled_.compare_exchange_strong(expected, true)) {
			// RunUiWindow 没走到 onCreated 就退出了（创建失败）：放行构造函数，
			// 由那里的 aver::verify 报出真正原因。
			windowReady_.release();
		}
	}

	inline void App::OnWindowCreated(HWND hwnd) {
		hwnd_.store(hwnd, std::memory_order_release);
		if (quitRequested_.load(std::memory_order_acquire)) {
			PostMessageW(hwnd, WM_CLOSE, 0, 0);
		}
		bool expected = false;
		if (windowSignaled_.compare_exchange_strong(expected, true)) {
			windowReady_.release();
		}
	}

	inline void App::AbortPendingScene() {
		{
			std::lock_guard<std::mutex> lock(sceneMutex_);
			abortPending_ = true;
			sceneReady_ = true;
		}
		sceneCv_.notify_all();
	}

	inline std::unique_ptr<fusion::ui::UiHost> App::BuildHost(fusion::ui::GraphicsContext graphics, fusion::ui::HostCallbacks callbacks) {
		std::vector<detail::SceneEntry> entries;
		Column column;
		Theme theme;
		{
			std::unique_lock<std::mutex> lock(sceneMutex_);
			sceneCv_.wait(lock, [this]() { return sceneReady_; });
			if (abortPending_) {
				return nullptr;  // Quit/析构发生在 Run() 之前：不建宿主，直接走关闭路径。
			}
			entries = std::move(scene_);
			column = column_;
			theme = theme_;
		}
		auto host = std::make_unique<detail::ShadowHost>(std::move(graphics),
			std::move(callbacks), std::move(entries), column, theme);
		fusion::platform::UiWindowLoop::Instance().RequestRedraw();
		return host;
	}

	inline D2D1_RECT_F App::RootViewport() const {
		const HWND hwnd = hwnd_.load(std::memory_order_acquire);
		if (!hwnd) {
			return D2D1::RectF();
		}
		RECT client{};
		GetClientRect(hwnd, &client);
		const float dpiScale = fusion::platform::detail::QueryDpiScale(hwnd);
		const float width = static_cast<float>(client.right - client.left) / dpiScale;
		const float height = static_cast<float>(client.bottom - client.top) / dpiScale;
		// 24（fusion::ui::UiHost 视口内缩）+ 2（ScrollArea 内容内缩）= 26。
		constexpr float kCardInset = 26.0f;
		return D2D1::RectF(-kCardInset, -kCardInset, width + kCardInset, height + kCardInset);
	}

	template <typename T>
	T& App::AddWidget(typename T::Options options) {
		static_assert(std::is_base_of_v<WidgetFacade, T>,
			"Container::Add<T> 的 T 必须是 ui::WidgetFacade 的派生类（ui::TextBlock/Button/...）");
		aver::verify(!sceneCommitted_.load(std::memory_order_acquire),
			"控件只能在 App::Run() 之前添加：结构变更投递到帧边界要到第 4 步");

		auto facade = std::make_unique<T>(widgetContext_, std::move(options));
		T& handle = *facade;
		fusion::ui::UIComponent* component = handle.Component();
		aver::verify(component != nullptr, "控件 facade 没有创建出底层 fusion::ui::UIComponent，场景无法组装");

		detail::SceneEntry entry;
		entry.id = "ui.app.widget." + std::to_string(sceneCounter_++);
		entry.facade = facade.get();
		entry.height = handle.PreferredHeight();
		entry.focusable = component->IsFocusable();
		facades_.push_back(std::move(facade));
		scene_.push_back(std::move(entry));
		return handle;
	}

	template <typename T>
	T& Container::Add(typename T::Options options) {
		aver::verify(owner_ != nullptr,
			"Container 没有绑定 App：只能通过 ui::App::Root() 获取根容器");
		return owner_->AddWidget<T>(std::move(options));
	}

} // namespace ui