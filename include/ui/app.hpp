#pragma once

// ui::App —— v2 的唯一边界门面（docs/API_DESIGN.md §1/§2）。
//
// 这一版是「影子层」：不重写渲染，内部仍然是 fusion::platform::detail::RunUiWindow +
// 现有的 fusion::ui::UiHost / Component / Layout 体系；对外只暴露 App/Container/Widgets/Events。
//
// 两种构造方式：
//   1) App(AppOptions)：内置影子场景。App 自己建 DirectWrite 工厂、在 Run() 时
//      组装 detail::ShadowHost，Root()/Add<T>() 可用（hello_app 走这条路）；
//   2) App(const platform::UiWindowConfig&, platform::UiWindowHooks)：外部接管宿主。
//      配置与 hooks 原样交给 platform 层，host 构建仍走用户给的 hooks.buildHost；
//      App 只负责「建窗 + 消息循环 + 生命周期」，并把自己的 hwnd 记录链在用户
//      onCreated 之后执行（用户 hook 先跑，行为与直接调用 RunUiWindow 时一致）。
//      这种模式没有内置场景，Root() 会 aver::verify 断言（gallery/demo 走这条路）。
//
// 生命周期：
//   · 构造：在**调用线程**上建窗（platform::detail::BeginUiWindow）并等到窗口
//     真正创建（onCreated 跑完）后返回；此时 HWND 与渲染线程都已就绪；
//   · 构建场景：构造返回后、Run() 之前调用 Root()/Add<T>()（仅内置场景模式）。
//     Add 只把 facade 与底层 detail::Xxx 建出来，真正的 fusion::ui::UiHost
//     在 Run() 时由渲染线程组装；
//   · Run()：在**构造线程**上跑消息循环（platform::detail::RunUiWindowLoop），
//     阻塞到窗口关闭 / Quit()；返回后可以安全析构；
//   · Quit()：任意线程可调用，向窗口投 WM_CLOSE（走平台的正常关闭序列）。
//
// 线程契约（R27）：
//   | 操作                    | 允许线程 | 同步机制            | 最坏阻塞 |
//   | title 属性 / Quit       | 任意     | SetWindowTextW / 投递 | 一次窗口消息 |
//   | 属性写（widget.text…）  | 任意     | 第 1 步直写底层 Property | 一次赋值 |
//   | Root()/Add<T>()         | 构造线程（Run 之前） | 第 4 步改为帧边界投递 | 本步同步建对象 |
//   | Run() / 析构            | 构造线程 | 同一线程泵消息（Win32 线程亲和） | 到窗口关闭 |
//   | 订阅/退订               | 任意     | 原子取消标志        | 一次原子操作 |
//   | 回调                    | 触发线程 | 不持 GUI 锁         | 0 |
//
// 本步明确没做的：Add/Remove 的帧边界投递（第 4 步）、属性无锁 cell（第 4 步）、
// 订阅表无锁化（第 5 步）、全部 24 控件与 Row/ScrollView（第 5/6 步）。

#include "platform/dwm.hpp"
#include "platform/ui_window.hpp"

#include "ui/events.hpp"
#include "ui/layout.hpp"
#include "ui/property.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include "utils/aver.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ui {

	// 0xRRGGBB → 不透明颜色（R30 的 app.frame 用）。
	[[nodiscard]] inline D2D1_COLOR_F rgb(std::uint32_t hex) {
		return D2D1::ColorF(
			static_cast<float>((hex >> 16) & 0xFFu) / 255.0f,
			static_cast<float>((hex >> 8) & 0xFFu) / 255.0f,
			static_cast<float>(hex & 0xFFu) / 255.0f,
			1.0f);
	}

	// 窗口边框模式（R30）：System = 有边框，标题栏与三键交给 DWM；
	// Frameless = 无边框，必须同时 customCaption=true，才允许 TitleBar 自绘三键。
	enum class WindowFrame { System, Frameless };

	// 窗口外观（R30）：通过属性写，运行期生效。
	//   app.frame = ui::FrameStyle{
	//       .window = ui::WindowFrame::Frameless,
	//       .extendIntoClientArea = true, .customCaption = true, .darkMode = true,
	//       .captionColor = ui::rgb(0x202020), .borderColor = ui::rgb(0x2A2A2A) };
	// 默认 System = 系统标题栏 + DWM 三键。颜色 alpha == 0 表示"不设置"。
	struct FrameStyle {
		WindowFrame window = WindowFrame::System;
		bool extendIntoClientArea = false;
		// 自绘标题栏：平台据此接管 NCCALCSIZE/NCHITTEST（HTCLOSE/HTMAXBUTTON/…）。
		bool customCaption = false;
		bool darkMode = false;
		D2D1_COLOR_F captionColor{ 0.0f, 0.0f, 0.0f, 0.0f };
		D2D1_COLOR_F borderColor{ 0.0f, 0.0f, 0.0f, 0.0f };
	};

	// 内置影子场景的参数（App(AppOptions) 构造）。要用自己的 UiWindowConfig /
	// UiWindowHooks（原生子控件、自绘层、TSF 托管开关……）时用下面的
	// App(config, hooks) 构造：这时 AppOptions 不参与，配置与 hooks 原样下传。
	struct AppOptions {
		std::wstring title = L"Fusion App";
		struct {
			float w, h;
		} size{ 1148, 695 };
		bool resizable = true;
	};

	namespace detail {

		inline fusion::platform::dwm::FrameSpec ToFrameSpec(const FrameStyle& style) {
			fusion::platform::dwm::FrameSpec spec;
			spec.frameless = style.window == WindowFrame::Frameless;
			spec.extendIntoClientArea = style.extendIntoClientArea;
			spec.customCaption = style.customCaption;
			spec.darkMode = style.darkMode;
			spec.captionColor = style.captionColor;
			spec.borderColor = style.borderColor;
			return spec;
		}

		inline FrameStyle ToFrameStyle(const fusion::platform::dwm::FrameSpec& spec) {
			FrameStyle style;
			style.window = spec.frameless ? WindowFrame::Frameless : WindowFrame::System;
			style.extendIntoClientArea = spec.extendIntoClientArea;
			style.customCaption = spec.customCaption;
			style.darkMode = spec.darkMode;
			style.captionColor = spec.captionColor;
			style.borderColor = spec.borderColor;
			return style;
		}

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
			ColumnLayout(Column options, std::unordered_map<const fusion::ui::UIComponent*, WidgetFacade*> facades)
				: options_(options), facades_(std::move(facades)) {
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
				const auto found = facades_.find(&component);
				if (found != facades_.end() && found->second) {
					// 每次 Arrange 都读 facade 的实时高度：Add 之后改 preferredHeight，
					// 下一帧布局就跟着变（setter 已 RequestRedraw）。
					return found->second->PreferredHeight();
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
			std::unordered_map<const fusion::ui::UIComponent*, WidgetFacade*> facades_;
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

			// 帧首提交（第 4 步）：把每个 facade 的 WidgetCell inbox 写进底层
			// Property。只在渲染线程的帧首调用一次，之后布局/绘制读普通引用。
			void CommitFrame() {
				for (WidgetFacade* facade : facades_) {
					if (facade) {
						facade->CommitFrame();
					}
				}
				// OnFocus/OnBlur（5b）：宿主在帧首比较焦点变化，只对发生变化的
				// facade 派发一次；不冒泡、不阻塞帧。
				fusion::ui::UIComponent* focused = FocusedComponent();
				if (focused != lastFocused_) {
					for (WidgetFacade* facade : facades_) {
						if (facade && facade->Component() == lastFocused_) {
							facade->NotifyFocus(false);
						}
					}
					for (WidgetFacade* facade : facades_) {
						if (facade && facade->Component() == focused) {
							facade->NotifyFocus(true);
						}
					}
					lastFocused_ = focused;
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

				std::unordered_map<const fusion::ui::UIComponent*, WidgetFacade*> facadeByComponent;
				for (const SceneEntry& entry : entries) {
					if (entry.facade && entry.facade->Component()) {
						facadeByComponent.emplace(entry.facade->Component(), entry.facade);
					}
				}
				SetRootLayout(std::make_unique<ColumnLayout>(column, std::move(facadeByComponent)));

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
			fusion::ui::UIComponent* lastFocused_ = nullptr;
		};

	} // namespace detail

	class App {
	public:
		explicit App(AppOptions options = {});

		// 外部接管宿主：配置与 hooks 原样交给 platform 层，App 只做建窗/消息循环/
		// 生命周期。hooks.buildHost 是唯一的宿主来源（App 不装默认 SceneHost）；
		// hooks 里其余的 onCreated/onMessage/windowProc/onFrame/onAfterPresent/
		// onShutdown/wantsFrame/hostViewport/... 全部按原语义透传。
		// 本构造不读 AppOptions，也不创建 DirectWrite 工厂（宿主自己要负责排版）；
		// Root()/Add<T>() 在此模式下没有内置场景，Root() 会断言。
		explicit App(const fusion::platform::UiWindowConfig& config, fusion::platform::UiWindowHooks hooks = {});
		~App();

		App(const App&) = delete;
		App& operator=(const App&) = delete;
		App(App&&) = delete;
		App& operator=(App&&) = delete;

		// 根容器（仅 AppOptions 构造可用）。Column 参数只在第一次 Add 之前生效。
		// 外部 hooks 模式下没有内置场景：调用即 aver::verify 失败并终止。
		Container& Root(Column options = {});

		// 窗口标题 / 主题：对外是属性（R29），不是 Set 前缀的括号存取器。写法：
		//   app.title = std::format(L"你好，{}", name.text);
		//   ui::Theme t = app.theme;  app.theme = t;
		// 线程契约：任意线程可读写；写标题 = 一次 SetWindowTextW，写主题 = 一次值拷贝。
		Property<std::wstring> title;
		// 主题：建议在 Root()/Add() 之前写；运行期替换只影响之后创建的控件与根背景。
		// 外部 hooks 模式下外部宿主自己管主题，这里只更新属性值本身。
		Property<Theme> theme;
		// 窗口外观（R30）：任意线程可写；DWM 调用在窗口线程的消息里执行。
		//   app.frame = ui::FrameStyle{ .extendIntoClientArea = true, ... };
		Property<FrameStyle> frame;

		// 任意线程：正常关闭（投 WM_CLOSE，走平台的 DestroyWindow → join 渲染线程）。
		void Quit();

		// 阻塞跑消息循环；返回即退出（窗口关闭或 Quit）。只能调用一次。
		int Run();

	private:
		template <typename T>
		T& AddWidget(typename T::Options options);

		friend class Container;

		void ApplyTitle(const std::wstring& value);
		void OnWindowCreated(HWND hwnd);
		void AbortPendingScene();
		std::unique_ptr<fusion::ui::UiHost> BuildHost(fusion::ui::GraphicsContext graphics, fusion::ui::HostCallbacks callbacks);
		[[nodiscard]] D2D1_RECT_F RootViewport() const;

		AppOptions options_{};
		// false = 外部 hooks 接管宿主（App(config, hooks)）：没有内置场景。
		bool ownsScene_ = true;
		// 窗口标题的当前值（title 属性的存储）；UiWindowConfig 里只放它的 c_str()。
		std::wstring titleText_;
		std::wstring ownedClassName_;
		Theme theme_{};
		FrameStyle frame_{};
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
		// 建窗线程：Run()/析构必须回到这条线程上跑消息循环（Win32 线程亲和）。
		std::thread::id ownerThread_{};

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
		: title([this] { return titleText_; },
			[this](const std::wstring& value) { ApplyTitle(value); }),
		  theme([this] { return theme_; },
			[this](const Theme& value) {
				// 与旧的 SetTheme 语义一致：只影响之后创建的控件与根背景，
				// 已创建控件在构造时已经取走颜色/字号（主题是不追溯的值类型）。
				theme_ = value;
				widgetContext_.theme = value;
			}),
		  frame([this] { return frame_; },
			[this](const FrameStyle& value) {
				aver::verify(value.window == WindowFrame::System || value.customCaption,
					"FrameStyle 不合法：Frameless 窗口必须同时 customCaption=true（三键/缩放边命中归 platform）");
				frame_ = value;
				if (HWND hwnd = hwnd_.load(std::memory_order_acquire)) {
					// DWM 调用不能在属性线程做：发布 + 投递，窗口线程消费（R30/R27）。
					fusion::platform::dwm::RequestApply(hwnd, detail::ToFrameSpec(value));
				}
			}),
		  options_(std::move(options)) {
		aver::verify(!options_.title.empty(), "App 标题不能为空：窗口标题是用户唯一能看到的身份");
		aver::verify(options_.size.w >= 1.0f && options_.size.h >= 1.0f,
			"App 初始尺寸必须为正：逻辑宽高会直接乘 DPI 缩放去建窗口");

		Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory;
		const HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
			__uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwriteFactory.GetAddressOf()));
		aver::verify(SUCCEEDED(hr) && dwriteFactory,
			"App 构造失败：DirectWrite 工厂创建失败，所有文本控件都无法排版");
		widgetContext_.dwriteFactory = dwriteFactory;
		Microsoft::WRL::ComPtr<ID2D1Factory1> d2dFactory;
		const HRESULT d2dHr = D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED,
			__uuidof(ID2D1Factory1), reinterpret_cast<void**>(d2dFactory.GetAddressOf()));
		aver::verify(SUCCEEDED(d2dHr) && d2dFactory,
			"App 构造失败：D2D 工厂创建失败，Spinner 等需要几何的控件无法绘制");
		widgetContext_.d2dFactory = d2dFactory;
		// 窗口的设备上下文必须用**同一个**工厂实例建，控件建的几何/位图才能画上去。
		// 两套工厂并用时，Spinner 的 PathGeometry 会让整帧 EndDraw 返回
		// D2DERR_WRONG_FACTORY，其后绘制的静态段被整段丢弃（见 docs/RENDER_CACHE.md 第十一节）。
		hooks_.d2dFactory = d2dFactory;
		widgetContext_.theme = theme_;
		// 属性写后叫醒渲染线程：facade 的 setter 已经只做一次赋值 + 一次 notify。
		widgetContext_.requestRedraw = [] {
			fusion::platform::UiWindowLoop::Instance().RequestRedraw();
		};

		root_ = std::make_unique<Container>(this);

		titleText_ = options_.title;
		config_.title = titleText_.c_str();
		config_.logicalWidth = (std::max)(1, static_cast<int>(std::lround(options_.size.w)));
		config_.logicalHeight = (std::max)(1, static_cast<int>(std::lround(options_.size.h)));
		config_.resizable = options_.resizable;
		config_.clearColor = theme_.surfaceColor;
		config_.frame = detail::ToFrameSpec(frame_);

		hooks_.buildHost = [this](fusion::ui::GraphicsContext graphics, fusion::ui::HostCallbacks callbacks) {
			return BuildHost(std::move(graphics), std::move(callbacks));
		};
		hooks_.onCreated = [this](HWND hwnd) { OnWindowCreated(hwnd); };
		// 卡片布局在 fusion::ui::UiHost 内部自带 24 的视口内缩 + 2 的内容内缩；这里把
		// hostViewport 反向扩 26，让卡片内容坐标精确落在客户区 (0,0,w,h)，
		// Column 的 bounds 才是真正的"窗口内容区"。
		hooks_.hostViewport = [this]() { return RootViewport(); };
		// 第 4 步：WidgetCell 的帧首提交。平台在每帧渲染前调用 onFrame，
		// 此处只做 inbox -> Property 的一次赋值，不在渲染路径上加原子读。
		hooks_.onFrame = [](fusion::ui::UiHost& host) {
			static_cast<detail::ShadowHost&>(host).CommitFrame();
		};

		ownerThread_ = std::this_thread::get_id();
		const HWND created = fusion::platform::detail::BeginUiWindow(config_, hooks_);
		aver::verify(created != nullptr,
			"App 构造失败：窗口没有创建出来（RegisterClassExW 或 CreateWindowEx 失败）");
	}

	// 外部接管宿主：只建窗 + 跑消息循环，宿主完全由 hooks.buildHost 提供。
	// 与直接调 RunUiWindow(config, hooks) 的区别：建窗在构造时完成、消息循环推迟到
	// Run()（仍在构造线程），App 顺带记录 hwnd 供 Quit/title 属性/析构使用。
	inline App::App(const fusion::platform::UiWindowConfig& config, fusion::platform::UiWindowHooks hooks)
		: title([this] { return titleText_; },
			[this](const std::wstring& value) { ApplyTitle(value); }),
		  theme([this] { return theme_; },
			[this](const Theme& value) {
				theme_ = value;
				widgetContext_.theme = value;
			}),
		  frame([this] { return frame_; },
			[this](const FrameStyle& value) {
				aver::verify(value.window == WindowFrame::System || value.customCaption,
					"FrameStyle 不合法：Frameless 窗口必须同时 customCaption=true（三键/缩放边命中归 platform）");
				frame_ = value;
				if (HWND hwnd = hwnd_.load(std::memory_order_acquire)) {
					fusion::platform::dwm::RequestApply(hwnd, detail::ToFrameSpec(value));
				}
			}),
		  ownsScene_(false) {
		aver::verify(config.title != nullptr && config.title[0] != L'\0',
			"App(config, hooks) 失败：窗口标题为空，任务栏与 Alt-Tab 都无法识别这个窗口");
		aver::verify(config.logicalWidth >= 1 && config.logicalHeight >= 1,
			"App(config, hooks) 失败：初始逻辑尺寸必须为正，否则算出来的物理宽高不是合法窗口尺寸");

		config_ = config;
		frame_ = detail::ToFrameStyle(config.frame);
		// title/className 是裸指针：复制进 App 自己的成员再指回去，调用方传临时
		// std::wstring 时窗口过程也不会读到悬垂内存。
		titleText_ = config.title;
		config_.title = titleText_.c_str();
		ownedClassName_ = (config.className != nullptr && config.className[0] != L'\0')
			? config.className
			: L"FusionUiWindowClass";
		config_.className = ownedClassName_.c_str();

		hooks_ = std::move(hooks);
		std::function<void(HWND)> userOnCreated = std::move(hooks_.onCreated);
		hooks_.onCreated = [this, userOnCreated = std::move(userOnCreated)](HWND hwnd) {
			// 用户的 onCreated 保持原样先跑（建子窗口、挂 TSF、要焦点都在里面）。
			if (userOnCreated) {
				userOnCreated(hwnd);
			}
			OnWindowCreated(hwnd);
		};

		ownerThread_ = std::this_thread::get_id();
		const HWND created = fusion::platform::detail::BeginUiWindow(config_, hooks_);
		aver::verify(created != nullptr,
			"App(config, hooks) 构造失败：窗口没有创建出来（RegisterClassExW 或 CreateWindowEx 失败）");
	}

	inline App::~App() {
		// Run() 已经把消息循环跑完并 join 过渲染线程：这里没有收尾动作。
		if (ran_.load(std::memory_order_acquire)) {
			return;
		}
		// 没调用 Run() 就析构：窗口还开着、没人泵消息。先放行等场景的渲染线程，
		// 再投 WM_CLOSE，并在**构造线程**上把销毁消息泵完（Win32 线程亲和）。
		aver::verify(ownerThread_ == std::this_thread::get_id(),
			"App 析构必须在构造线程上：窗口与消息循环属于建窗线程，换线程析构会让渲染线程等不到 join");
		AbortPendingScene();
		if (HWND hwnd = hwnd_.load(std::memory_order_acquire)) {
			PostMessageW(hwnd, WM_CLOSE, 0, 0);
			fusion::platform::detail::RunUiWindowLoop();
		}
	}

	inline Container& App::Root(Column options) {
		aver::verify(ownsScene_,
			"App::Root 不可用：窗口由外部 hooks 接管（App(config, hooks)），没有内置场景；场景请由 hooks.buildHost 自己创建");
		// 单线程约束：结构/布局参数在 Run() 之前设置（第 4 步再谈帧边界投递）。
		if (scene_.empty()) {
			column_ = options;
			root_->SetLayoutOptions(options);
		}
		return *root_;
	}

	inline void App::ApplyTitle(const std::wstring& value) {
		titleText_ = value;
		if (HWND hwnd = hwnd_.load(std::memory_order_acquire)) {
			SetWindowTextW(hwnd, titleText_.c_str());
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
		aver::verify(ownerThread_ == std::this_thread::get_id(),
			"App::Run 必须在构造线程上调用：Win32 窗口的消息循环只能跑在建窗线程上");
		sceneCommitted_.store(true, std::memory_order_release);
		{
			std::lock_guard<std::mutex> lock(sceneMutex_);
			sceneReady_ = true;
		}
		sceneCv_.notify_all();
		exitCode_ = fusion::platform::detail::RunUiWindowLoop();
		return exitCode_;
	}

	inline void App::OnWindowCreated(HWND hwnd) {
		hwnd_.store(hwnd, std::memory_order_release);
		if (quitRequested_.load(std::memory_order_acquire)) {
			PostMessageW(hwnd, WM_CLOSE, 0, 0);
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