#ifndef FUSION_UI_API_APP_HPP
#define FUSION_UI_API_APP_HPP

// ui::App —— v2 的唯一边界门面（docs/API_DESIGN.md §1/§2）。
//
// 这一版是「影子层」：不重写渲染，内部仍然是 fusion::platform::detail::RunUiWindow +
// 现有的 fusion::ui::UiHost / Component / Layout 体系；对外只暴露 App/Container/Widgets/Events。
//
// 两种构造方式：
//   1) App(AppOptions)：内置影子场景。App 自己建 DirectWrite 工厂、在 Run() 时
//      组装 facade::ShadowHost，Root()/Add<T>() 可用（hello_app 走这条路）；
//   2) App(const platform::UiWindowConfig&, platform::UiWindowHooks)：完整入口（5d）。
//      不设 hooks.buildHost 时 App 拥有场景（Root() 可用）；设了则退回弃用的外部宿主。
//      配置与 hooks 原样交给 platform 层，host 构建仍走用户给的 hooks.buildHost；
//      App 只负责「建窗 + 消息循环 + 生命周期」，并把自己的 hwnd 记录链在用户
//      onCreated 之后执行（用户 hook 先跑，行为与直接调用 RunUiWindow 时一致）。
//      这种模式没有内置场景，Root() 会 aver::verify 断言（gallery/demo 走这条路）。
//
// 生命周期：
//   · 构造：在**调用线程**上建窗（platform::detail::BeginUiWindow）并等到窗口
//     真正创建（onCreated 跑完）后返回；此时 HWND 与渲染线程都已就绪；
//   · 构建场景：构造返回后、Run() 之前调用 Root()/Add<T>()（仅内置场景模式）。
//     Add 只把 facade 与底层 facade::Xxx 建出来，真正的 fusion::ui::UiHost
//     在 Run() 时由渲染线程组装；
//   · Run()：在**构造线程**上跑消息循环（platform::detail::RunUiWindowLoop），
//     阻塞到窗口关闭 / Quit()；返回后可以安全析构；
//   · Quit()：任意线程可调用，向窗口投 WM_CLOSE（走平台的正常关闭序列）。
//
// 线程契约（R4，详见 docs/LIFECYCLE.md §2.2）：
//   | 操作                    | 允许线程 | 同步机制            | 最坏阻塞 |
//   | title 属性 / Quit       | 任意     | SetWindowTextW / 投递 | 一次窗口消息 |
//   | 属性写（widget.text…）  | 任意     | 第 1 步直写底层 Property | 一次赋值 |
//   | Add<T>/Remove/Clear     | 任意     | 无锁 MPSC 栈 + 帧首 swap | 一次 CAS |
//   | Root()/子容器 Add(...)  | 构造线程（Run 之前） | 单线程，无并发       | 本步同步建对象 |
//   | Run() / 析构            | 构造线程 | 同一线程泵消息（Win32 线程亲和） | 到窗口关闭 |
//   | 订阅/退订               | 任意     | 原子取消标志        | 一次原子操作 |
//   | 回调                    | 触发线程 | 不持 GUI 锁         | 0 |
//   | WindowHandle()          | 任意     | 原子读 hwnd_        | 0 |
//
// 结构变更（控件 Add/Remove/Clear）：调用线程只构造 facade + 把意图压进无锁 MPSC 栈，
// 绝不改 children_/scene_/facades_；渲染线程在帧首一次 exchange 取走、反转成 FIFO 合并执行。
// 组件删除当帧即不可见/不可命中（DetachComponentForRemoval 原子写）。

#include "platform/dwm.hpp"
#include "platform/ui_window.hpp"

#include "fusion/ui/core/canvas_layer.hpp"
#include "fusion/ui/gfx/color.hpp"
#include "fusion/ui/core/events.hpp"
#include "fusion/ui/core/layer.hpp"
#include "fusion/ui/api/layout.hpp"
#include "fusion/ui/components/data/scroll_bar.hpp"
#include "fusion/ui/api/menu_bar.hpp"
#include "fusion/ui/theme/theme.hpp"
#include "fusion/ui/theme/theme_service.hpp"
#include "fusion/ui/api/widgets.hpp"



namespace fusion::ui {

	// 颜色（ui::rgb / ui::rgba）统一在 ui/gfx/color.hpp（api/1b 从本文件迁出，保留兼容：
	// 只要 include 了 ui/api/app.hpp 就仍然能写 ui::rgb(0xRRGGBB)）。

	// 窗口边框模式（R30）：System = 有边框，标题栏与三键交给 DWM；
	// Frameless = 无边框，必须同时 customCaption=true，才允许 TitleBar 自绘三键。
	enum class WindowFrame { System, Frameless };

	// R53：`| ui::ChromeWindow` / `| ui::FramelessWindow` 在 App 构造后、Run 之前
	// 调用 `App::ApplyChrome` 要求并覆盖的 chrome 模式。
	enum class ChromeMode { System, Frameless };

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
		// 5f-3：Frameless 下三键是 ui::TitleBar 里的 ImageButton（UI 命中），
		// 平台把 caption 右侧 captionButtonsWidth 区域返回 HTCLIENT。
		bool uiCaptionButtons = false;
		// R35：caption 带内的控件区域（客户区逻辑坐标）；命中返回 HTCLIENT，
		// 其余 caption 带 HTCAPTION。空矩形 = 不启用。
		D2D1_RECT_F captionContentRect{};
		// Frameless 的标题栏高度（DIP）。窗口创建时由平台按系统公式
		// （platform::dwm::StandardCaptionHeight）写入；TitleBar 的 height<=0 时读它。
		// System + extendIntoClientArea（demo）仍可显式给值，作为扩展帧边距。
		float captionHeightLogical = 0.0f;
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
		// 由 App 托管 TSF/IME（默认 true）：平台负责 InitTextService /
		// AttachTextServiceHost / 焦点绑定 / 系统插入符。只有"自己已经有一套 TSF"
		// 的迁移期应用（demo）才显式设 false，M1 后必须删掉手工接线。
		bool manageTextService = true;
		// 右上角 "Dirty redraws" 诊断浮层（R15 取证）。默认关；demo 设 true。
		bool showDiagnostics = false;
		// 8 步自检：每帧帧首（CommitFrame/Arrange 之前）回调，能拿到 UiHost 的
		// 只读统计（HitIndexRebuilds / LastFrameCpuMs / OverBudgetFrameCount…）。
		std::function<void(fusion::ui::UiHost&)> onFrame;
		// 帧尾（EndDraw/Present 之后）：读数才是本帧最终值。
		std::function<void()> onAfterPresent;
	};

	namespace facade {

		inline fusion::platform::dwm::FrameSpec ToFrameSpec(const FrameStyle& style) {
			fusion::platform::dwm::FrameSpec spec;
			spec.frameless = style.window == WindowFrame::Frameless;
			spec.extendIntoClientArea = style.extendIntoClientArea;
			spec.customCaption = style.customCaption;
			spec.uiCaptionButtons = style.uiCaptionButtons;
			spec.captionContentRect = style.captionContentRect;
			spec.captionHeightLogical = style.captionHeightLogical;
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
			style.uiCaptionButtons = spec.uiCaptionButtons;
			style.captionContentRect = spec.captionContentRect;
			style.captionHeightLogical = spec.captionHeightLogical;
			style.darkMode = spec.darkMode;
			style.captionColor = spec.captionColor;
			style.borderColor = spec.borderColor;
			return style;
		}

		// 场景里的一项：facade 由 App 持有，底层 fusion::ui::UIComponent 由 Host 持有。
		// Run() 时渲染线程把 component 从 facade/容器手里接管（ReleaseComponent）。
		struct SceneEntry {
			std::string id;
			WidgetFacade* facade = nullptr;
			// ScrollView 这类"容器自己也带一个组件"的项：facade 为空、container 非空。
			ui::Container* container = nullptr;
			float height = 0.0f;
			bool focusable = false;
			// R31：控件所属 Layer（0 = 窗口主层）。
			int layer = 0;
		};

		// 最小 SceneHost：宿主只认一棵内容根（ui::Container 树）+ 命中索引；
		// 场景内容全部由用户的 Column/Row/ScrollView/Overlay 组合表达。
		class ShadowHost final : public fusion::ui::UiHost {
		public:
			ShadowHost(fusion::ui::GraphicsContext graphics, fusion::ui::HostCallbacks callbacks,
				std::vector<SceneEntry> entries, ui::Container* root,
				std::vector<WidgetFacade*> facades, std::atomic<bool>* layoutRequested, Theme theme,
				bool showDiagnostics, ui::facade::LayerHost* layerHost)
				: fusion::ui::UiHost(std::move(graphics), std::move(callbacks)),
				  theme_(std::move(theme)),
				  root_(root),
				  facades_(std::move(facades)),
				  layoutRequested_(layoutRequested),
				  showDiagnostics_(showDiagnostics),
				  layerHost_(layerHost) {
				InitializeScene();
				Build(std::move(entries));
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
				// 动画帧首（R9 顺序固定：userOnFrame → PumpAnimations → CommitFrame）。
				// 动画值写回 Property，必须早于下面的 WidgetCell 提交，本帧才看到新值。
				PumpAnimations();
				for (WidgetFacade* facade : facades_) {
					if (facade) {
						facade->CommitFrame();
					}
				}
				// R31：widget.layer 运行期迁移（帧边界生效）。
				if (layerHost_) {
					for (WidgetFacade* facade : facades_) {
						if (!facade) {
							continue;
						}
						auto* component = facade->Component();
						if (!component) {
							continue;
						}
						const int wanted = facade->LayerIndex();
						if (layerHost_->ComponentLayer(component) != wanted) {
							layerHost_->MoveComponent(component, wanted);
						}
					}
					layerHost_->Sync();
				}
				// ScrollView 的滚轮改了 offset：下一帧必须重排，子项 bounds 才会跟着滚。
				// 不在这里比较的话，滚动只改了 ScrollArea 自己，子控件原地不动。
				if (root_ && root_->SyncScrollState()) {
					RequestLayout();
				}
				// App 线程改了布局输入（容器属性 / Overlay z 序）：帧首合并成一次重排。
				if (layoutRequested_ && layoutRequested_->exchange(false, std::memory_order_acq_rel)) {
					RequestLayout();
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

			// 动态 Add：facade 在帧首被宿主接管后登记，之后和初始场景一样参与
			// WidgetCell 提交 / 焦点通知 / layer 迁移。
			void RegisterFacade(WidgetFacade* facade) {
				if (facade) {
					facades_.push_back(facade);
				}
			}

			// 动态 Remove：帧首摘掉，CommitFrame 的 facade 循环不再碰已删项。
			void UnregisterFacade(WidgetFacade* facade) {
				std::erase(facades_, facade);
			}

		private:
			void Build(std::vector<SceneEntry> entries) {
				SetCacheDiagnostics(showDiagnostics_);
				// R36：滚动条走独立 Lane（LayerHost 由 App 提供；没有 lane 时退回内容层）。
				// R36/P0：LaneHost 仍要供给（显式 ScrollBarLane 使用者/测试需要），但**自动接管**关掉：
				// 层坐标系在 DPI 192 下把条按 ~0.5x 偏移画进内容（R55 事故），修好前先走内容层。
				SetScrollBarLayerHost(layerHost_);
				// 帧首唯一布局入口：root 是一棵用户容器树（默认单个 Column 铺满内容区）。
				// 24 DIP 是内置场景内容区的边距（迁移前两张卡片的位置就是视口内缩 24）。
				SetRootContent(root_, 24.0f);

				for (SceneEntry& entry : entries) {
					std::unique_ptr<fusion::ui::UIComponent> component;
					if (entry.facade) {
						component = entry.facade->ReleaseComponent();
					}
					else if (entry.container) {
						component = entry.container->ReleaseComponent();
					}
					if (!component) {
						continue;
					}
					// 宿主级 Alt 路由：把当前场景里的 MenuBar 交给宿主，WM_SYSKEYDOWN/
					// WM_KEYDOWN 先过它、再由焦点控件消费（R30/R28 的宿主层职责）。
					if (auto* menuBar = dynamic_cast<fusion::ui::MenuBarHost*>(component.get())) {
						SetMenuBar(menuBar);
					}
					component->bounds = D2D1::RectF(0.0f, 0.0f, 1.0f, entry.height);
					// 容器自带的表面（滚动容器的 ScrollBar 表面）必须画在子项**下面**，
					// 且命中索引要求 z>0 才可命中：容器 1、控件 2，Overlay 子项从 3 起。
					component->zIndex = entry.container ? 1 : 2;
					const bool popup = entry.facade && entry.facade->popupLane;
					const bool floating = (entry.facade && entry.facade->floatingLane)
						|| dynamic_cast<fusion::ui::MenuBarHost*>(component.get()) != nullptr;
					if (popup) {
						component->zIndex = 2000;   // R36：在诊断浮层（1000）之上
					}
					auto* rawComponent = component.get();
					AddSceneComponent(entry.id, std::move(component),
						popup ? fusion::ui::SceneGraph::Lane::Popup
							: (floating ? fusion::ui::SceneGraph::Lane::Floating : fusion::ui::SceneGraph::Lane::Default),
						entry.focusable);
					if (entry.layer > 0 && layerHost_ && rawComponent) {
						rawComponent->SetHostLayer(entry.layer);
						const D2D1_RECT_F local = (entry.facade && entry.facade->HasExplicitBounds())
							? entry.facade->ExplicitBounds()
							: D2D1::RectF(0.0f, 0.0f, 1.0f, entry.height);
						layerHost_->AttachComponent(entry.layer, rawComponent, local);
					}
				}
			}

			Theme theme_{};
			ui::Container* root_ = nullptr;
			std::vector<WidgetFacade*> facades_;
			std::atomic<bool>* layoutRequested_ = nullptr;
			fusion::ui::UIComponent* lastFocused_ = nullptr;
			bool showDiagnostics_ = false;
			ui::facade::LayerHost* layerHost_ = nullptr;
		};

	} // namespace facade

	class App : private LayerSceneSink {
	public:
		explicit App(AppOptions options = {});

		// 完整入口（5d）：App 拥有场景，hooks 只做平台胶水。
		//   · 不设 hooks.buildHost：App 用内置 ShadowHost + 根 Container，Root()/Add<T>()
		//     可用；hooks 可传 d2dFactory（窗口/控件同源）、TSF（config.manageTextService）、
		//     额外 Layer/原生子面板、onCreated/onFrame 等。
		//   · 设了 hooks.buildHost：走**弃用**的外部宿主路径（gallery/demo 迁移期），
		//     App 不拥有场景、Root() 断言；M1 完成后删除该入口。
		// 本构造读 config（标题/尺寸/TSF 托管），不读 AppOptions。
		explicit App(const fusion::platform::UiWindowConfig& config, fusion::platform::UiWindowHooks hooks = {});
		~App();

		App(const App&) = delete;
		App& operator=(const App&) = delete;
		App(App&&) = delete;
		App& operator=(App&&) = delete;

		// 根容器（App 拥有场景时可用：AppOptions 构造，或 App(config, hooks) 且不设
		// buildHost）。Column 参数只在第一次 Add 之前生效；弃用的外部宿主模式调用即断言。
		Container& Root(Column options = {});

		// 窗口标题 / 主题：对外是属性（R29），不是 Set 前缀的括号存取器。写法：
		//   app.title = std::format(L"你好，{}", name.text);
		//   ui::Theme t = app.theme;  app.theme = t;
		// 线程契约：任意线程可读写；写标题 = 一次 SetWindowTextW，写主题 = 一次值拷贝。
		Property<std::wstring&> title;
		// 主题（R19）：赋值即请求切换，**帧首**统一生效（同一帧所有控件同一主题）；
		// 已创建的控件不重建、不重排，绘制期按 token 角色换色。
		Property<Theme&> theme;
		// 主题模式：Light / Dark / System（System 跟随 AppsUseLightTheme + WM_SETTINGCHANGE）。
		Property<ThemeMode&> themeMode;
		// App 拥有的主题注册表（构造即注册 light/dark/high-contrast）。
		//   app.themes.Register(L"brand", custom); app.theme = *app.themes.Find(L"brand");
		ThemeRegistry themes;
		// 主题帧尾回调（EndDraw/Present 之后派发；同一帧多次切换只派发末值）。
		Connection OnThemeChanged(std::function<void(const Theme&)> callback);
		Connection OnThemeChanged(LifetimeToken& lifetime, std::function<void(const Theme&)> callback);
		// 窗口外观（R30）：任意线程可写；DWM 调用在窗口线程的消息里执行。
		//   app.frame = ui::FrameStyle{ .extendIntoClientArea = true, ... };
		Property<FrameStyle&> frame;

		// R53：装饰器要求并覆盖的窗口 chrome。attach-before-Run；同步下发
		// dwm::ApplyFrameStyle + SWP_FRAMECHANGED，保证扩展帧/三键立即生效。
		// System：frameless=false / extendIntoClientArea=true / customCaption=false；
		// Frameless：frameless=true / customCaption=true / extendIntoClientArea=true。
		void ApplyChrome(ChromeMode mode);

		// R53：band 菜单的唯一来源。赋值在帧边界重建 MenuBar；默认空 = 只显示图标+标题。
		//   app.menus = { { .text = L"文件(F)", .children = { ... } }, ... };
		// 线程契约：任意线程可写（值拷贝 + 一次 RequestLayout）；读 = 一次 vector 拷贝。
		Property<std::vector<MenuBar::Item>&> menus;
		// 菜单版本号：facade 的帧回调据此决定是否 MenuBar::SetItems（同一帧只重建一次）。
		[[nodiscard]] std::uint64_t MenusRevision() const {
			return menusRevision_.load(std::memory_order_acquire);
		}

		// R53：facade 在 App 构造后、Run 之前挂窗口过程/帧回调。
		// 线程契约：attach-before-Run（构造线程）；窗口过程按注册顺序、帧回调按注册顺序。
		// 平台已复制 hooks_.windowProc/onFrame，但 dispatcher 捕获 this，后续 attach 仍生效。
		using WindowProcHook = std::function<bool(HWND, UINT, WPARAM, LPARAM, LRESULT&)>;
		using FrameCallback = std::function<void()>;
		void AddWindowProcHook(WindowProcHook hook);
		void AddFrameCallback(FrameCallback callback);

		// 任意线程：正常关闭（投 WM_CLOSE，走平台的 DestroyWindow → join 渲染线程）。
		void Quit();
		// 5f-3 窗口动作（R29：动作保留括号）：任意线程可调用；最小化/最大化走
		// ShowWindow（跨线程允许），关闭复用 Quit() 的正常关闭序列。
		void minimize();
		void maximize();
		void close();

		// ---- 动态删除（R4：结构变更投递到帧边界合并）----
		// 与 Container::Remove 同一语义：调用立即不可见/不可命中，销毁落到帧边界。
		// **任意线程**可调用；返回 true = 已受理（帧首合并执行），找不到/已销毁返回 false。
		bool Remove(WidgetFacade& widget);
		bool Remove(fusion::ui::UIComponent& component);
		// 删除根容器下的全部控件与子容器（根容器保留）。任意线程可调用（投递一次 Clear）。
		void Clear();
		// 仍在场景里的 facade 数（已投递删除的项在帧边界后从这里消失）。
		[[nodiscard]] std::size_t SceneWidgetCount() const {
			return facades_.size();
		}

		// 阻塞跑消息循环；返回即退出（窗口关闭或 Quit）。只能调用一次。
		int Run();

		// 只读窗口句柄（平台胶水/诊断用，例如 TitleBar 取系统图标与 DPI 度量）。
		// 窗口在 App 构造返回后就已创建；Run() 之前也可用。
		[[nodiscard]] HWND WindowHandle() const {
			// R53：惰性建窗。装饰器必须在首次 WindowHandle()/Run() 之前用 `|`；
			// 提前调这里会把窗口建出来，之后 ApplyChrome 会 aver::verify 失败。
			const_cast<App*>(this)->EnsureWindow();
			return hwnd_.load(std::memory_order_acquire);
		}

		// R31：Layer API（CreateLayer 是动作；layers 只读）。
		LayerCollection layers;
		Layer& CreateLayer(LayerOptions options = {});

		// R16：App 拥有的字体注册表。构建控件之前调用
		//   app.fonts.LoadFontFile(path) / app.fonts.DefaultFont = spec;
		// 已存在控件保持自己的 spec（只影响之后新建的控件）。
		ui::FontRegistry fonts;

		// 诊断：所有可见层 draw/present 的实测总和（R15 分层记账）。
		[[nodiscard]] double SumLayerDrawMs() const {
			return layerHost_ ? layerHost_->SumDrawMs() : 0.0;
		}

		[[nodiscard]] std::vector<facade::LayerHost::LayerStats> LayerStats() const {
			return layerHost_ ? layerHost_->Stats() : std::vector<facade::LayerHost::LayerStats>{};
		}

		// 诊断：控件当前所属层（0 = 主层），用于验证 widget.layer 运行期迁移。
		[[nodiscard]] int ComponentLayer(const fusion::ui::UIComponent* component) const {
			return layerHost_ ? layerHost_->ComponentLayer(component) : 0;
		}

		// R36：ScrollBar Lane 的入口。每窗口一条 Lane，与内容层共用同一 GPU 设备
		// （LayerHost 的 swapchain/DComp visual 记账）。运行期可 Attach/Detach。
		[[nodiscard]] facade::LayerHost* LayerHostForLane() const {
			return layerHost_.get();
		}

	private:
		template <typename T>
		T& AddWidget(typename T::Options options, Container& parent);

		// 阶段 2：新组件（ComponentLike）走 FacadeComponent 骨架。
		template <class T>
		fusion::ui::FacadeComponent<T>& AddComponent(typename T::Options options, Container& parent);

		// 两条 Add 的公共收尾：父子关系、场景项、结构队列或直接接管。
		WidgetFacade& AdoptWidget(WidgetFacade& handle,
			std::unique_ptr<WidgetFacade> owned, Container& parent);

		// ---- 结构变更队列（R4：任意线程投递，帧边界 FIFO 合并执行）----
		// 无锁 MPSC 栈（Treiber push + 渲染线程一次 exchange 取走整条链）。
		//   · 只有**渲染线程**会改 children_/scene_/facades_；调用线程只写本节点。
		//   · Add 的 facade 在应用前由节点持有（unique_ptr），调用方拿到的引用始终有效，
		//     可以继续写属性（属性路径本身任意线程安全）。
		//   · 节点在帧首应用完之后由 unique_ptr 释放；App 析构时排放空。
		struct StructureOp {
			enum class Kind { AddWidget, RemoveWidget, RemoveComponent, RemoveContainer, Clear };
			Kind kind = Kind::AddWidget;
			Container* parent = nullptr;          // AddWidget / Remove* 的目标父容器（可空 = 全树查找）
			WidgetFacade* facade = nullptr;       // RemoveWidget 的键
			fusion::ui::UIComponent* component = nullptr;   // RemoveComponent 的键
			Container* container = nullptr;       // RemoveContainer / Clear 的目标
			std::unique_ptr<WidgetFacade> ownedFacade;      // AddWidget：应用前由节点持有
			facade::SceneEntry entry;             // AddWidget 的场景项
			std::atomic<StructureOp*> next{ nullptr };
		};
		// 纯结构删除项（帧首在渲染线程执行；字段只在渲染线程读）。
		struct PendingRemoval {
			WidgetFacade* facade = nullptr;
			Container* container = nullptr;
			fusion::ui::UIComponent* component = nullptr;
		};

		// 任意线程：压栈 + 叫醒渲染线程（一次 CAS）。
		void PushStructureOp(std::unique_ptr<StructureOp> op);
		// 析构：丢弃尚未应用的节点（facade 随节点释放）。
		void DiscardPendingStructureOps();
		// 结构变更的线程契约：只要求 App 拥有场景；线程不受限（R4）。
		void VerifyStructureAllowed() const;
		// 调用线程入口（Container::Remove/Clear、App::Remove/Clear）：Run 前同步、Run 后投递。
		bool RemoveWidgetFrom(Container& parent, WidgetFacade& widget);
		bool RemoveWidgetEverywhere(WidgetFacade& widget);
		bool RemoveComponentFrom(Container& parent, fusion::ui::UIComponent& component);
		bool RemoveComponentEverywhere(fusion::ui::UIComponent& component);
		void ClearContainer(Container& container);
		// Container::Remove 的落点：立刻停可见/动画，销毁按模式立即或入队。
		void RetireWidget(WidgetFacade& widget, fusion::ui::UIComponent* component);
		void RetireContainer(Container& container);
		// 帧首（userOnFrame 之后、CommitFrame/Arrange 之前）合并执行。
		void ApplyStructureChanges(fusion::ui::UiHost& host);
		void ApplyStructureOp(fusion::ui::UiHost& host, StructureOp& op);
		void ApplyRemovalNow(fusion::ui::UiHost& host, const PendingRemoval& item);
		void ClearContainerNow(fusion::ui::UiHost& host, Container& container);
		void RemoveContainerNow(fusion::ui::UiHost& host, Container& container);
		void AdoptPendingEntry(fusion::ui::UiHost& host, facade::SceneEntry entry);
		[[nodiscard]] bool IsContainerAlive(const Container* container) const;
		Container* FindContainerOwning(const WidgetFacade& widget);
		void EraseFacade(WidgetFacade& widget);
		void EraseContainer(Container& container);
		void DetachComponentForRemoval(fusion::ui::UIComponent* component);

		// 创建子容器（Column/Row/ScrollView/Overlay/Flow/Grid），由父 Container::Add 调用。
		Container& CreateContainer(Container& parent, ContainerKind kind, Column column, Row row, ScrollView scroll);

		// 给 ComponentFacade 分配内嵌容器（ContainerKind::Free）：facade 自身不持有
		// unique_ptr（不完整类型析构问题），容器统一由 App 的 containers_ 持有。
		Container* CreateInnerContainer(ComponentFacade& owner);

		friend class Container;
		friend class ComponentFacade;

		void ApplyTitle(const std::wstring& value);
		void OnWindowCreated(HWND hwnd);
		void AbortPendingScene();
		// 布局输入变了（容器属性、Overlay z 序、ScrollView 滚动…）：置位 + 叫醒渲染线程。
		void RequestLayout();
		// 建控件工厂（DirectWrite + D2D）。App 拥有场景时必须在 Run() 之前建好：
		// facade 构造要用它们；窗口的设备上下文也必须用同一个 d2dFactory（5c 的坑）。
		void CreateWidgetFactories();
		std::unique_ptr<fusion::ui::UiHost> BuildHost(fusion::ui::GraphicsContext graphics, fusion::ui::HostCallbacks callbacks);
		// R19：帧首把 pending 主题落成一次切换（更新 widgetContext / 发布绘制期 token 表 /
		// 作废一次渲染缓存）；帧尾由 InstallPropertyDispatch 派发 OnThemeChanged。
		void ApplyThemeFrameBegin(fusion::ui::UiHost& host);
		[[nodiscard]] D2D1_RECT_F RootViewport() const;

		// api/1b：本窗口专属的 Property 帧尾派发队列接线。
		// 包住 hooks_.onFrame（帧首：此期间的订阅/写进本宿主队列）与 hooks_.onAfterPresent
		// （帧尾：EndDraw/Present 之后 Drain，回调不持锁）。多窗口各一份，互不串。
		void InstallPropertyDispatch();
		// R53：惰性建窗。无装饰器时在 Root/WindowHandle/Run 首次需要时调用；
		// 有 `|` 装饰器时由装饰器写完 frame 后调用。幂等。
		void EnsureWindow();
		[[nodiscard]] bool WindowCreated() const {
			return hwnd_.load(std::memory_order_acquire) != nullptr;
		}

		// R31：Layer 基础设施（必须在 Canvas 构造前就绪）。
		void InitLayerInfra();
		void EnsureCompositionLayers();
		Layer* CreateCanvasLayer(facade::CanvasComponent* canvas, float width, float height, CanvasMode mode);
		Layer* MakeLayerRecord(LayerOptions options, facade::CanvasComponent* canvas);
		void AdoptLayerWidget(std::unique_ptr<WidgetFacade> facade, int layerId) override;

		// 声明在最前：析构顺序保证它比场景/宿主（以及其中的 Property 订阅）活得久。
		std::unique_ptr<fusion::ui::facade::PropertyChangeQueue> propertyQueue_;
		// App 安装为全局默认前保存的旧值（析构时恢复，多 App 不互相污染）。
		fusion::ui::facade::PropertyChangeQueue* previousDefaultPropertyQueue_ = nullptr;

		AppOptions options_{};
		// false = 外部 hooks 接管宿主（App(config, hooks)）：没有内置场景。
		bool ownsScene_ = true;
		// R52：System + extendIntoClientArea 的受支持层结构（内容层 SwapChain +
		// 场景层 Composition + caption 带透明）。构造期决定，见 EnsureCompositionLayers
		// 与 docs/TEMPLATE_CAPTION_CANVAS.md。
		bool systemCaptionLayers_ = false;
		// 右上角诊断浮层（R15）：ShadowHost 建好后据此 SetCacheDiagnostics。
		bool showDiagnostics_ = false;
		// 窗口标题的当前值（title 属性的存储）；UiWindowConfig 里只放它的 c_str()。
		std::wstring titleText_;
		std::wstring ownedClassName_;
		// 已生效主题（渲染线程帧首写；旧代码读它做自绘/标题栏颜色）。
		Theme theme_ = Theme::Light();
		// R19：主题切换管线（Property<Theme>/Property<ThemeMode>、帧边界、System 模式）。
		ThemeService themeService_{ &themes };
		bool themePublished_ = false;
		FrameStyle frame_{};
		facade::WidgetContext widgetContext_{};
		std::unique_ptr<facade::LayerHost> layerHost_;
		std::unique_ptr<Layer> hostLayer_;
		std::vector<std::unique_ptr<Layer>> ownedLayers_;
		std::unique_ptr<Container> root_;
		// 所有子容器都由 App 持有（根容器单独在 root_）；Container 之间只存裸指针。
		std::vector<std::unique_ptr<Container>> containers_;
		std::vector<facade::SceneEntry> scene_;
		std::vector<std::unique_ptr<WidgetFacade>> facades_;
		// R4：Run() 之后的结构变更（Add/Remove/Clear）压进这条无锁栈，帧首 FIFO 应用。
		std::atomic<StructureOp*> pendingOps_{ nullptr };
		// 节点 id 生成器：任意线程 Add 都要递增（fetch_add）。
		std::atomic<std::size_t> sceneCounter_{ 0 };
		Column column_{};

		std::atomic<bool> sceneCommitted_{ false };

		std::atomic<bool> layoutRequested_{ false };
		std::atomic<bool> quitRequested_{ false };
		std::atomic<bool> ran_{ false };
		std::atomic<HWND> hwnd_{ nullptr };
		// 建窗线程：Run()/析构必须回到这条线程上跑消息循环（Win32 线程亲和）。
		std::thread::id ownerThread_{};

		fusion::platform::UiWindowConfig config_{};
		fusion::platform::UiWindowHooks hooks_{};
		// R53：band 菜单来源 + facade 在构造后 attach 的 hook（attach-before-Run）。
		std::vector<MenuBar::Item> menus_{};
		std::atomic<std::uint64_t> menusRevision_{ 0 };
		std::vector<WindowProcHook> windowProcHooks_{};
		std::vector<FrameCallback> frameCallbacks_{};

		std::atomic<bool> sceneReady_{ false };
		std::atomic<bool> abortPending_{ false };
		int exitCode_ = 0;
	};

	// ------------------------------------------------------------------
	// App 实现
	// ------------------------------------------------------------------

	inline App::App(AppOptions options)
		: title([this] { return titleText_; },
			[this](const std::wstring& value) { ApplyTitle(value); }),
		  theme([this] { return themeService_.Current(); },
			[this](const Theme& value) {
				// R19：赋值只进 pending；帧首 ApplyThemeFrameBegin 一次切换，
				// 同一帧内所有控件看到同一主题（禁止半帧混色）。
				themeService_.theme = value;
			}),
		  themeMode([this] { return static_cast<ThemeMode>(themeService_.mode); },
			[this](const ThemeMode& value) { themeService_.mode = value; }),
		  themes(),
		  frame([this] { return frame_; },
			[this](const FrameStyle& value) {
				aver::verify(value.window == WindowFrame::System || value.customCaption,
					"FrameStyle 不合法：Frameless 窗口必须同时 customCaption=true（三键/缩放边命中归 platform）");
				FrameStyle resolved = value;
				HWND hwnd = hwnd_.load(std::memory_order_acquire);
				if (resolved.window == WindowFrame::Frameless && hwnd != nullptr) {
					// Frameless 的标题栏高度不是常量：按系统公式算（物理像素）再转 DIP；
					// 总是重算，不信任调用方从 FrameSpec 默认值带过来的 36。
					const float scale = static_cast<float>(GetDpiForWindow(hwnd)) / 96.0f;
					resolved.captionHeightLogical = static_cast<float>(fusion::platform::dwm::StandardCaptionHeight(hwnd))
						/ (scale > 0.0f ? scale : 1.0f);
				}
				frame_ = resolved;
				if (hwnd != nullptr) {
					// DWM 调用不能在属性线程做：发布 + 投递，窗口线程消费（R30/R27）。
					fusion::platform::dwm::RequestApply(hwnd, facade::ToFrameSpec(resolved));
				}
			}),
		  options_(std::move(options)) {
		aver::verify(!options_.title.empty(), "App 标题不能为空：窗口标题是用户唯一能看到的身份");
		aver::verify(options_.size.w >= 1.0f && options_.size.h >= 1.0f,
			"App 初始尺寸必须为正：逻辑宽高会直接乘 DPI 缩放去建窗口");

		InitLayerInfra();
		// api/1b：本窗口专属的 Property 帧尾派发队列。先装成全局默认（无宿主上下文
		// 的订阅/写走它，单窗口即正确）；多窗口时各 App 有自己的队列，宿主帧内
		// 用 PropertyDispatchScope 路由，互不串。
		propertyQueue_ = std::make_unique<fusion::ui::facade::PropertyChangeQueue>();
		previousDefaultPropertyQueue_ = fusion::ui::facade::DefaultPropertyDispatchQueue();
		fusion::ui::facade::SetDefaultPropertyDispatchQueue(propertyQueue_.get());
		Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory;
		const HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
			__uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwriteFactory.GetAddressOf()));
		aver::verify(SUCCEEDED(hr) && dwriteFactory,
			"App 构造失败：DirectWrite 工厂创建失败，所有文本控件都无法排版");
		widgetContext_.dwriteFactory = dwriteFactory;
		// ComponentFacade::Add 需要 App 才能建内嵌容器与登记场景项。
		widgetContext_.app = this;
		// D2D 工厂 + 窗口注入 + 主题/唤醒回调，统一在 CreateWidgetFactories 里（5d：
		// App(config, hooks) 的内置场景模式也走这一条）。
		CreateWidgetFactories();

		root_ = std::make_unique<Container>(this, ContainerKind::Column, column_);

		titleText_ = options_.title;
		config_.title = titleText_.c_str();
		config_.logicalWidth = (std::max)(1, static_cast<int>(std::lround(options_.size.w)));
		config_.logicalHeight = (std::max)(1, static_cast<int>(std::lround(options_.size.h)));
		config_.resizable = options_.resizable;
		showDiagnostics_ = options_.showDiagnostics;
		config_.showDiagnostics = options_.showDiagnostics;
		// TSF 由 App/平台托管（默认 true）。自己已经有一套 TSF 的迁移期应用显式设 false。
		config_.manageTextService = options_.manageTextService;
		config_.clearColor = theme_.tokens.background;
		config_.frame = facade::ToFrameSpec(frame_);

		hooks_.buildHost = [this](fusion::ui::GraphicsContext graphics, fusion::ui::HostCallbacks callbacks) {
			return BuildHost(std::move(graphics), std::move(callbacks));
		};
		hooks_.onCreated = [this](HWND hwnd) { OnWindowCreated(hwnd); };
		// 卡片布局在 fusion::ui::UiHost 内部自带 24 的视口内缩 + 2 的内容内缩；这里把
		// hostViewport 反向扩 26，让卡片内容坐标精确落在客户区 (0,0,w,h)，
		// Column 的 bounds 才是真正的"窗口内容区"。
		hooks_.hostViewport = [this]() { return RootViewport(); };
		// R19：根背景随主题切换（swapchain clear color 每帧从已生效主题取）。
		hooks_.clearColor = [this]() { return theme_.tokens.background; };
		themeService_.SetRequestFrame([] { fusion::platform::UiWindowLoop::Instance().RequestRedraw(); });
		::ui::facade::g_propertyBatchRequestFrame = [] {
			fusion::platform::UiWindowLoop::Instance().RequestRedraw();
		};
		// 第 4 步：WidgetCell 的帧首提交。平台在每帧渲染前调用 onFrame，
		// 此处只做 inbox -> Property 的一次赋值，不在渲染路径上加原子读。
		std::function<void(fusion::ui::UiHost&)> frameCallback = std::move(options_.onFrame);
		hooks_.onFrame = [this, frameCallback = std::move(frameCallback)](fusion::ui::UiHost& host) {
			// R31：onFrame 里创建的 ui::animate 属于本窗口（每个 App 一个 runtime 实例）。
			AnimationRuntime::ScopedCurrentRuntime runtimeScope(&host.AnimationRuntimeRef());
			// 8 步自检：用户回调先跑（只读取统计，不改场景结构）。
			if (frameCallback) {
				frameCallback(host);
			}
			// R4：结构变更在 userOnFrame 之后、CommitFrame/Arrange 之前合并执行，
			// 保证本帧的绘制与命中看到的是删除/添加之后的世界。任意线程的投递都在这里收口。
			ApplyStructureChanges(host);
			// 先提交 WidgetCell（按钮文字等），再画层——否则层画的是上一帧的
			// 文本缓冲，点击后"文字变了但屏幕不变"。
			// R4：ui::property::all 批内推迟提交，整批结束后的下一帧一次性 apply。
			if (::ui::facade::g_propertyBatchDepth.load(std::memory_order_acquire) == 0
				&& !::ui::facade::g_propertyBatchPending.load(std::memory_order_acquire)) {
				fusion::ui::facade::g_propertyCommitActive.store(true, std::memory_order_release);
				if (::ui::facade::g_propertyBatchPending.load(std::memory_order_acquire)) {
					fusion::ui::facade::g_propertyCommitActive.store(false, std::memory_order_release);
				}
				else {
					static_cast<facade::ShadowHost&>(host).CommitFrame();
					fusion::ui::facade::g_propertyCommitActive.store(false, std::memory_order_release);
				}
			}
			if (layerHost_) {
				layerHost_->Sync();
				layerHost_->Render();
			}
		};
		hooks_.wantsFrame = [this] { return layerHost_ && layerHost_->WantsFrame(); };
		if (options_.onAfterPresent) {
			hooks_.onAfterPresent = [callback = std::move(options_.onAfterPresent)] {
				if (callback) {
					callback();
				}
			};
		}
		hooks_.onShutdown = [this] {
			if (layerHost_) {
				layerHost_->DestroyAll();
			}
		};
		EnsureCompositionLayers();

		ownerThread_ = std::this_thread::get_id();
		InstallPropertyDispatch();
		const HWND created = fusion::platform::detail::BeginUiWindow(config_, hooks_);
		aver::verify(created != nullptr,
			"App 构造失败：窗口没有创建出来（RegisterClassExW 或 CreateWindowEx 失败）");
	}

	// 完整入口（5d）：不设 hooks.buildHost -> App 拥有场景；设了 -> 弃用的外部宿主。
	// 与直接调 RunUiWindow(config, hooks) 的区别：建窗在构造时完成、消息循环推迟到
	// Run()（仍在构造线程），App 顺带记录 hwnd 供 Quit/title 属性/析构使用。
	inline App::App(const fusion::platform::UiWindowConfig& config, fusion::platform::UiWindowHooks hooks)
		: title([this] { return titleText_; },
			[this](const std::wstring& value) { ApplyTitle(value); }),
		  theme([this] { return themeService_.Current(); },
			[this](const Theme& value) { themeService_.theme = value; }),
		  themeMode([this] { return static_cast<ThemeMode>(themeService_.mode); },
			[this](const ThemeMode& value) { themeService_.mode = value; }),
		  themes(),
		  frame([this] { return frame_; },
			[this](const FrameStyle& value) {
				aver::verify(value.window == WindowFrame::System || value.customCaption,
					"FrameStyle 不合法：Frameless 窗口必须同时 customCaption=true（三键/缩放边命中归 platform）");
				FrameStyle resolved = value;
				HWND hwnd = hwnd_.load(std::memory_order_acquire);
				if (resolved.window == WindowFrame::Frameless && hwnd != nullptr) {
					// Frameless 的标题栏高度不是常量：按系统公式算（物理像素）再转 DIP。
					const float scale = static_cast<float>(GetDpiForWindow(hwnd)) / 96.0f;
					resolved.captionHeightLogical = static_cast<float>(fusion::platform::dwm::StandardCaptionHeight(hwnd))
						/ (scale > 0.0f ? scale : 1.0f);
				}
				frame_ = resolved;
				if (hwnd != nullptr) {
					fusion::platform::dwm::RequestApply(hwnd, facade::ToFrameSpec(resolved));
				}
			}),
		  menus([this] { return menus_; },
			[this](const std::vector<MenuBar::Item>& value) {
				menus_ = value;
				menusRevision_.fetch_add(1, std::memory_order_acq_rel);
				RequestLayout();
			}),
		  ownsScene_(false) {
		aver::verify(config.title != nullptr && config.title[0] != L'\0',
			"App(config, hooks) 失败：窗口标题为空，任务栏与 Alt-Tab 都无法识别这个窗口");
		aver::verify(config.logicalWidth >= 1 && config.logicalHeight >= 1,
			"App(config, hooks) 失败：初始逻辑尺寸必须为正，否则算出来的物理宽高不是合法窗口尺寸");

		InitLayerInfra();
		// ComponentFacade::Add 需要 App 才能建内嵌容器与登记场景项（同 AppOptions 构造）。
		widgetContext_.app = this;
		// api/1b：本窗口专属的 Property 帧尾派发队列（同 AppOptions 构造）。
		propertyQueue_ = std::make_unique<fusion::ui::facade::PropertyChangeQueue>();
		previousDefaultPropertyQueue_ = fusion::ui::facade::DefaultPropertyDispatchQueue();
		fusion::ui::facade::SetDefaultPropertyDispatchQueue(propertyQueue_.get());
		config_ = config;
		frame_ = facade::ToFrameStyle(config.frame);
		showDiagnostics_ = config.showDiagnostics;
		// title/className 是裸指针：复制进 App 自己的成员再指回去，调用方传临时
		// std::wstring 时窗口过程也不会读到悬垂内存。
		titleText_ = config.title;
		config_.title = titleText_.c_str();
		if (config.className != nullptr && config.className[0] != L'\0') {
			ownedClassName_ = config.className;
		}
		else {
			// R53：不填 className 时自动生成唯一类名（同进程多 App 也不撞类）。
			static std::atomic<std::uint64_t> classCounter{ 0 };
			ownedClassName_ = L"FusionUiWindowClass_"
				+ std::to_wstring(classCounter.fetch_add(1, std::memory_order_acq_rel) + 1);
		}
		config_.className = ownedClassName_.c_str();

		hooks_ = std::move(hooks);
		// R53：把用户的 windowProc/onFrame 包成 dispatcher，平台复制的是 dispatcher
		// （captures this），所以构造后 attach 的 facade hook 仍能在运行时生效。
		// 空 vector 走快路径；用户 hook 先执行，facade hook 只在其未消费时追加观察。
		{
			auto userWindowProc = std::move(hooks_.windowProc);
			hooks_.windowProc = [this, userWindowProc = std::move(userWindowProc)](
				HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, LRESULT& result) -> bool {
				if (userWindowProc && userWindowProc(hwnd, msg, wParam, lParam, result)) {
					return true;
				}
				if (!windowProcHooks_.empty()) {
					for (auto& hook : windowProcHooks_) {
						if (hook && hook(hwnd, msg, wParam, lParam, result)) {
							return true;
						}
					}
				}
				return false;
			};
			auto userOnFrame = std::move(hooks_.onFrame);
			hooks_.onFrame = [this, userOnFrame = std::move(userOnFrame)](fusion::ui::UiHost& host) {
				if (userOnFrame) {
					userOnFrame(host);
				}
				if (!frameCallbacks_.empty()) {
					for (auto& callback : frameCallbacks_) {
						if (callback) {
							callback();
						}
					}
				}
			};
		}
		// 5d：App(config, hooks) 也走"App 拥有场景"。hooks.buildHost 是弃用入口：
		// 只有它还留着时才退回外部宿主（gallery/demo 迁移期），M1 后删除。
		ownsScene_ = !hooks_.buildHost;
		// R53：窗口在 EnsureWindow() 才创建；systemCaptionLayers_/layers 也等
		// `|` 装饰器写完 frame 之后再做，避免"先建窗再改扩展帧"留下原生 caption（双行）。
		if (ownsScene_) {
			// hooks 只做平台胶水：d2dFactory（用户注入优先，否则 App 建并注入窗口）、
			// TSF（config.manageTextService）、额外 Layer/原生子面板、onFrame 回调。
			root_ = std::make_unique<Container>(this, ContainerKind::Column, column_);
			CreateWidgetFactories();
			hooks_.buildHost = [this](fusion::ui::GraphicsContext graphics, fusion::ui::HostCallbacks callbacks) {
				return BuildHost(std::move(graphics), std::move(callbacks));
			};
			hooks_.appOwnsScene = true;
			std::function<void(fusion::ui::UiHost&)> userOnFrame = std::move(hooks_.onFrame);
			std::function<bool()> userWantsFrame = std::move(hooks_.wantsFrame);
			std::function<void()> userOnShutdown = std::move(hooks_.onShutdown);
			hooks_.onFrame = [this, userOnFrame = std::move(userOnFrame)](fusion::ui::UiHost& host) {
				if (userOnFrame) {
					userOnFrame(host);
				}
				// 任意线程投递的 Add/Remove/Clear 在此合并执行（R4，见 docs/LIFECYCLE.md）。
				ApplyStructureChanges(host);
				static_cast<facade::ShadowHost&>(host).CommitFrame();
				if (layerHost_) {
					layerHost_->Sync();
					layerHost_->Render();
				}
			};
			hooks_.wantsFrame = [this, userWantsFrame = std::move(userWantsFrame)] {
				return (userWantsFrame && userWantsFrame()) || (layerHost_ && layerHost_->WantsFrame());
			};
			hooks_.onShutdown = [this, userOnShutdown = std::move(userOnShutdown)] {
				if (layerHost_) {
					layerHost_->DestroyAll();
				}
				if (userOnShutdown) {
					userOnShutdown();
				}
			};
			if (!hooks_.hostViewport) {
				hooks_.hostViewport = [this]() { return RootViewport(); };
			}
			fusion::platform::detail::Trace("app: internal scene host (root Container)\n");
		}
		else {
			// 弃用路径：外部 hooks.buildHost 自带宿主。保留到 M1 完成后删除，
			// 不许再有人新增这种用法（场景必须由 App 拥有）。
			fusion::platform::detail::Trace("app: external hooks.buildHost (deprecated)\n");
		}
		std::function<void(HWND)> userOnCreated = std::move(hooks_.onCreated);
		hooks_.onCreated = [this, userOnCreated = std::move(userOnCreated)](HWND hwnd) {
			// 用户的 onCreated 保持原样先跑（建子窗口、挂 TSF、要焦点都在里面）。
			if (userOnCreated) {
				userOnCreated(hwnd);
			}
			OnWindowCreated(hwnd);
		};

		ownerThread_ = std::this_thread::get_id();
		// R19：外部 hooks 模式也要有主题切换（根背景 + 帧边界生效）。
		// R49：应用显式给了**透明**根背景时（demo 用原生 Win32 子面板 + DWM 三键），
		// 不能再用不透明主题色清屏——不透明内容会盖住 GDI 子窗口与 DWM 非客户区，
		// 表现为左栏面板消失、三键不见。此时保留下面的 config.clearColor（alpha=0）。
		if (config_.clearColor.a > 0.0f) {
			hooks_.clearColor = [this]() { return theme_.tokens.background; };
		}
		themeService_.SetRequestFrame([] { fusion::platform::UiWindowLoop::Instance().RequestRedraw(); });
		InstallPropertyDispatch();
		// R53：惰性建窗——不在这里 CreateWindow；等 Root()/WindowHandle()/Run()
		// 或 `|` 装饰器先写 frame 后调用 EnsureWindow()。
	}

	// R53：惰性建窗的唯一入口。默认路径（无装饰器）与现有 App 完全一致；
// 有 `|` 时 ApplyChrome 已经先写好 frame，这里再创建窗口。
	inline void App::EnsureWindow() {
		if (hwnd_.load(std::memory_order_acquire) != nullptr) {
			return;
		}
		// R52：System + extendIntoClientArea 的受支持层结构必须在 CreateWindow 前定。
		if (ownsScene_ && config_.layers.empty()
			&& frame_.window == WindowFrame::System && frame_.extendIntoClientArea) {
			systemCaptionLayers_ = true;
			if (frame_.captionHeightLogical <= 0.0f) {
				frame_.captionHeightLogical =
					static_cast<float>(fusion::platform::dwm::StandardCaptionHeight(nullptr));
			}
			config_.frame = facade::ToFrameSpec(frame_);
			config_.noRedirectionBitmap = true;
			config_.clearColor = D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f);
			hooks_.clearColor = [] { return D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f); };
			config_.protectDwmCaptionButtons = true;
		}
		fusion::platform::detail::Trace("ensure window: frameless={} extend={} custom={} noRedir={} capDip={} layers={}\n",
			config_.frame.frameless, config_.frame.extendIntoClientArea, config_.frame.customCaption,
			config_.noRedirectionBitmap, config_.frame.captionHeightLogical, config_.layers.size());
		EnsureCompositionLayers();
		const HWND created = fusion::platform::detail::BeginUiWindow(config_, hooks_);
		aver::verify(created != nullptr,
			"App 窗口创建失败：RegisterClassExW 或 CreateWindowEx 失败");
	}

	inline App::~App() {
		// R4：尚未应用的结构变更节点（持有尚未接管的 facade）必须在这里释放；
		// 放在任何窗口/场景收尾之前，避免节点里的 facade 去碰已经销毁的宿主。
		DiscardPendingStructureOps();
		// api/1b：恢复全局默认队列（多 App 不互相污染），必须在场景/窗口收尾之前做。
		if (fusion::ui::facade::DefaultPropertyDispatchQueue() == propertyQueue_.get()) {
			fusion::ui::facade::SetDefaultPropertyDispatchQueue(previousDefaultPropertyQueue_);
		}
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
			"App::Root 不可用：外部 hooks.buildHost 自带宿主（弃用路径），场景由它创建；"
			"请改用 App(config, hooks) 且不设 buildHost，让 App 拥有场景");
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

	// R53：facade 的窗口过程 hook。attach-before-Run；空 vector 时 dispatcher 直接走用户 hook。
	// R53：装饰器要求并覆盖 frame/caption 度量；同步下发 DWM frame + FRAMECHANGED。
	inline void App::ApplyChrome(ChromeMode mode) {
		aver::verify(!ran_.load(std::memory_order_acquire),
			"App::ApplyChrome 只允许 attach-before-Run");
		aver::verify(!WindowCreated(),
			"ChromeWindow/FramelessWindow 必须在窗口创建前使用：`|` 之前不要调用 WindowHandle()/Run()，"
			"否则原生 caption 已经出来，装饰器无法再改成单行 band");
		FrameStyle frame = frame_;
		if (mode == ChromeMode::System) {
			frame.window = WindowFrame::System;
			frame.extendIntoClientArea = true;
			frame.customCaption = false;
		}
		else {
			frame.window = WindowFrame::Frameless;
			frame.customCaption = true;
			frame.extendIntoClientArea = true;
			frame.uiCaptionButtons = true;
		}
		// 96dpi 基准 DIP；真正窗口 DPI 在 BeginUiWindow/OnWindowCreated 里换算。
		frame.captionHeightLogical =
			static_cast<float>(fusion::platform::dwm::StandardCaptionHeight(nullptr));
		config_.captionHeight = frame.captionHeightLogical;
		const UINT systemDpi = GetDpiForSystem();
		const float systemScale = systemDpi > 0 ? static_cast<float>(systemDpi) / 96.0f : 1.0f;
		config_.captionButtonsWidth = mode == ChromeMode::System
			? 3.0f * static_cast<float>(GetSystemMetricsForDpi(SM_CXSIZE, systemDpi)) / systemScale
			: 0.0f;
		aver::verify(config_.noRedirectionBitmap,
			"Chrome 装饰器要求 noRedirectionBitmap=true（默认 true）：装饰器在 CreateWindow 前覆盖，"
			"若用户显式设 false 无法补救");
		frame_ = frame;
		config_.frame = facade::ToFrameSpec(frame);
		fusion::platform::detail::Trace("apply chrome: mode={} frameless={} extend={} custom={} capDip={}\n",
			mode == ChromeMode::System ? 1 : 2, frame.window == WindowFrame::Frameless,
			frame.extendIntoClientArea, frame.customCaption, frame.captionHeightLogical);
		// 先写 frame，再建窗：这样 WM_NCCALCSIZE/CreateWindow 时扩展帧已经生效，不会双行。
		EnsureWindow();
	}

	inline void App::AddWindowProcHook(WindowProcHook hook) {
		aver::verify(!ran_.load(std::memory_order_acquire),
			"App::AddWindowProcHook 只允许 attach-before-Run：Run() 之后窗口过程不再接受新 hook");
		if (hook) {
			windowProcHooks_.push_back(std::move(hook));
		}
	}

	// R53：facade 的帧回调。用户 onFrame 先跑，再按注册顺序跑这里的回调，最后才是
	// ApplyStructureChanges/CommitFrame（R9 顺序不变）。
	inline void App::AddFrameCallback(FrameCallback callback) {
		aver::verify(!ran_.load(std::memory_order_acquire),
			"App::AddFrameCallback 只允许 attach-before-Run：Run() 之后不再接受新帧回调");
		if (callback) {
			frameCallbacks_.push_back(std::move(callback));
			RequestLayout();
		}
	}

	inline void App::minimize() {
		if (HWND hwnd = hwnd_.load(std::memory_order_acquire)) {
			ShowWindow(hwnd, SW_MINIMIZE);
		}
	}

	inline void App::maximize() {
		if (HWND hwnd = hwnd_.load(std::memory_order_acquire)) {
			ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
		}
	}

	inline void App::close() {
		Quit();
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
		EnsureWindow();
		bool alreadyRan = ran_.exchange(true, std::memory_order_acq_rel);
		aver::verify(!alreadyRan, "App::Run 只能调用一次：第二次调用没有可运行的消息循环");
		aver::verify(ownerThread_ == std::this_thread::get_id(),
			"App::Run 必须在构造线程上调用：Win32 窗口的消息循环只能跑在建窗线程上");
		sceneCommitted_.store(true, std::memory_order_release);
		sceneReady_.store(true, std::memory_order_release);
		sceneReady_.notify_all();
		exitCode_ = fusion::platform::detail::RunUiWindowLoop();
		return exitCode_;
	}

	inline void App::OnWindowCreated(HWND hwnd) {
		// 窗口图标：用户传给 config 的优先；否则保留 onCreated 里已经设过的图标；
		// 再否则用系统默认 IDI_APPLICATION（R33：迁移版标题栏/任务栏不能丢图标）。
		// 注意 WM_GETICON 只有 ICON_SMALL/BIG 两个槽，不负责释放；系统图标不能 Destroy。
		if (config_.iconSmall != nullptr) {
			SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(config_.iconSmall));
		}
		else if (SendMessageW(hwnd, WM_GETICON, ICON_SMALL, 0) == 0) {
			SendMessageW(hwnd, WM_SETICON, ICON_SMALL,
				reinterpret_cast<LPARAM>(LoadIconW(nullptr, IDI_APPLICATION)));
		}
		if (config_.iconBig != nullptr) {
			SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(config_.iconBig));
		}
		else if (SendMessageW(hwnd, WM_GETICON, ICON_BIG, 0) == 0) {
			SendMessageW(hwnd, WM_SETICON, ICON_BIG,
				reinterpret_cast<LPARAM>(LoadIconW(nullptr, IDI_APPLICATION)));
		}
		// R13：窗口创建后按**真实 hwnd** 的 DPI 重算标题栏高度（装饰器在 CreateWindow
	// 之前只能用 96dpi 种子）。Frameless 供 TitleBar；System+extend 供 NC 命中/band。
		if (frame_.window == WindowFrame::Frameless
			|| (frame_.window == WindowFrame::System && frame_.extendIntoClientArea)) {
			const float scale = static_cast<float>(GetDpiForWindow(hwnd)) / 96.0f;
			frame_.captionHeightLogical = static_cast<float>(fusion::platform::dwm::StandardCaptionHeight(hwnd))
				/ (scale > 0.0f ? scale : 1.0f);
			config_.captionHeight = frame_.captionHeightLogical;
			config_.frame = facade::ToFrameSpec(frame_);
			fusion::platform::dwm::RequestApply(hwnd, config_.frame);
		}
		hwnd_.store(hwnd, std::memory_order_release);
		if (systemCaptionLayers_) {
			// R52：扩展帧是"创建后才落地"的：第一条 WM_NCCALCSIZE 还按标准标题栏算，
			// 客户区会从系统标题栏下方开始（出现两行 band）。这里强制重算一次 NC 区，
			// 让客户区真的从窗口顶端开始——app 不需要自己调 SetWindowPos。
			SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
				SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
		}
		if (quitRequested_.load(std::memory_order_acquire)) {
			PostMessageW(hwnd, WM_CLOSE, 0, 0);
		}
	}

	inline void App::AbortPendingScene() {
		abortPending_.store(true, std::memory_order_release);
		sceneReady_.store(true, std::memory_order_release);
		sceneReady_.notify_all();
	}

	inline void App::RequestLayout() {
		layoutRequested_.store(true, std::memory_order_release);
		if (widgetContext_.requestRedraw) {
			widgetContext_.requestRedraw();
		}
	}

	// ------------------------------------------------------------------
	// R31：Layer 基础设施
	// ------------------------------------------------------------------
	inline void App::InitLayerInfra() {
		layerHost_ = std::make_unique<facade::LayerHost>();
		hostLayer_ = std::make_unique<Layer>(static_cast<LayerSceneSink*>(this), &widgetContext_, 0, false);
		widgetContext_.layerHost = layerHost_.get();
		widgetContext_.hostLayer = hostLayer_.get();
		widgetContext_.createCanvasLayer = [this](facade::CanvasComponent* canvas, float width, float height, CanvasMode mode) -> Layer* {
			if (mode == CanvasMode::Composited) {
				return hostLayer_.get();
			}
			return MakeLayerRecord(LayerOptions{ .width = width, .height = height, .z = 10 }, canvas);
		};
	}

	// DComp visual 只有"窗口交换链本身也走合成"时才挂得上：App 拥有场景时
	// 默认给两个平台层（Host 主层 + 一个空的 Composition 层），这样 rootVisual
	// 存在，Swapchain Canvas 的 visual 才有地方挂。
	inline void App::EnsureCompositionLayers() {
		if (!ownsScene_ || !config_.layers.empty()) {
			return;
		}
		if (systemCaptionLayers_) {
			// R52：System + 扩展帧的受支持层结构。
			//   [内容层 SwapChain/App]：只在 caption 带**以下**铺主题背景（不透明），
			//                           caption 带本身保持透明；
			//   [场景层 Composition/Host]：场景控件（band 标题/菜单/正文）画在这里，
			//                           Composition 层清屏是透明的。
			// 两层都不覆盖 caption 带 → DWM 的标题与三键像素可见（R14/R51/R52）。
			fusion::platform::UiWindowLayer content{};
			content.surface = fusion::platform::UiWindowLayer::Surface::SwapChain;
			content.role = fusion::platform::UiWindowLayer::Role::App;
			content.draw = [this](ID2D1DeviceContext* context, const D2D1_RECT_F& bounds) {
				D2D1_COLOR_F background = theme_.tokens.background;
				background.a = 1.0f;
				Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
				if (SUCCEEDED(context->CreateSolidColorBrush(background, &brush))) {
					const float caption = (std::max)(0.0f, frame_.captionHeightLogical);
					context->FillRectangle(
						D2D1::RectF(0.0f, caption, bounds.right, bounds.bottom), brush.Get());
				}
			};
			config_.layers.push_back(content);
			fusion::platform::UiWindowLayer scene{};
			scene.surface = fusion::platform::UiWindowLayer::Surface::Composition;
			scene.role = fusion::platform::UiWindowLayer::Role::Host;
			config_.layers.push_back(scene);
			return;
		}
		fusion::platform::UiWindowLayer host{};
		host.surface = fusion::platform::UiWindowLayer::Surface::SwapChain;
		host.role = fusion::platform::UiWindowLayer::Role::Host;
		fusion::platform::UiWindowLayer composition{};
		composition.surface = fusion::platform::UiWindowLayer::Surface::Composition;
		composition.role = fusion::platform::UiWindowLayer::Role::App;
		config_.layers.push_back(host);
		config_.layers.push_back(composition);
	}

	inline Layer* App::MakeLayerRecord(LayerOptions options, facade::CanvasComponent* canvas) {
		aver::verify(!sceneCommitted_.load(std::memory_order_acquire),
			"App::CreateLayer 只能在 App::Run() 之前调用：层表是结构变更");
		const int id = layerHost_->Allocate(options.width, options.height, options.z, canvas);
		auto owned = std::make_unique<Layer>(static_cast<LayerSceneSink*>(this), &widgetContext_, id, canvas != nullptr);
		Layer* layer = owned.get();
		layer->BindHostCallbacks(
			[this, id](int z) { layerHost_->SetZ(id, z); },
			[this, id](bool visible) { layerHost_->SetVisible(id, visible); },
			[this, id] { layerHost_->MarkDirty(id); });
		layer->z = options.z;
		ownedLayers_.push_back(std::move(owned));
		layers.items_.push_back(layer);
		return layer;
	}

	inline Layer& App::CreateLayer(LayerOptions options) {
		return *MakeLayerRecord(options, nullptr);
	}

	inline void App::AdoptLayerWidget(std::unique_ptr<WidgetFacade> facade, int layerId) {
		aver::verify(!sceneCommitted_.load(std::memory_order_acquire),
			"Layer::Add/Canvas::Add 只能在 App::Run() 之前调用");
		aver::verify(facade != nullptr, "Layer::Add 失败：控件 facade 为空");
		WidgetFacade* rawFacade = facade.get();
		rawFacade->SetLayerIndex(layerId);
		fusion::ui::UIComponent* component = rawFacade->Component();
		// 8a：Canvas/Layer 上直接 Add 的控件同样可拖（与 Container::Add 一致）。
		if (component != nullptr) {
			component->SetDragTarget(static_cast<DragTarget*>(rawFacade));
		}

		facade::SceneEntry entry;
		entry.id = "ui.app.layer.widget." + std::to_string(sceneCounter_++);
		entry.facade = rawFacade;
		entry.height = rawFacade->PreferredHeight();
		entry.focusable = component != nullptr && component->IsFocusable();
		entry.layer = layerId;
		scene_.push_back(std::move(entry));
		facades_.push_back(std::move(facade));
	}

	inline void App::CreateWidgetFactories() {
		if (!widgetContext_.dwriteFactory) {
			Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory;
			const HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
				__uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwriteFactory.GetAddressOf()));
			aver::verify(SUCCEEDED(hr) && dwriteFactory,
				"App 失败：DirectWrite 工厂创建失败，所有文本控件都无法排版");
			widgetContext_.dwriteFactory = dwriteFactory;
		}
		if (!widgetContext_.d2dFactory) {
			if (hooks_.d2dFactory) {
				// 用户注入的工厂优先：窗口设备上下文也用它（一个窗口只允许一个工厂实例，
				// 否则控件建的 PathGeometry 会触发 D2DERR_WRONG_FACTORY）。
				widgetContext_.d2dFactory = hooks_.d2dFactory;
			}
			else {
				Microsoft::WRL::ComPtr<ID2D1Factory1> d2dFactory;
				const HRESULT d2dHr = D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED,
					__uuidof(ID2D1Factory1), reinterpret_cast<void**>(d2dFactory.GetAddressOf()));
				aver::verify(SUCCEEDED(d2dHr) && d2dFactory,
					"App 失败：D2D 工厂创建失败，Spinner 等需要几何的控件无法绘制");
				widgetContext_.d2dFactory = d2dFactory;
				hooks_.d2dFactory = d2dFactory;
			}
		}
		widgetContext_.theme = theme_;
		widgetContext_.tokens = theme_.tokens;
		// R16：字体注册表由 App 拥有；DefaultFont 的 family 跟随当前主题。
		if (widgetContext_.fonts == nullptr) {
			FontSpec defaultFont = FontRegistry::BuiltinDefault();
			if (!theme_.fontFamily.empty()) {
				defaultFont.families = { theme_.fontFamily, L"Microsoft YaHei", L"Segoe UI Emoji" };
			}
			fonts.Initialize(widgetContext_.dwriteFactory, std::move(defaultFont));
			widgetContext_.fonts = &fonts;
		}
		// 属性写后叫醒渲染线程：facade 的 setter 只做一次赋值 + 一次 notify。
		widgetContext_.requestRedraw = [] {
			fusion::platform::UiWindowLoop::Instance().RequestRedraw();
		};
		// 布局输入（bounds / align / preferred*）变了下一次帧首必须重排，不能只重绘。
		widgetContext_.requestLayout = [this] { RequestLayout(); };
	}

	inline std::unique_ptr<fusion::ui::UiHost> App::BuildHost(fusion::ui::GraphicsContext graphics, fusion::ui::HostCallbacks callbacks) {
		// 只有 App 拥有场景时才会走到这里；外部 hooks.buildHost 走弃用路径、不经过本函数。
		fusion::platform::detail::Trace("app: build internal scene host\n");
		std::vector<facade::SceneEntry> entries;
		std::vector<WidgetFacade*> facades;
		Container* root = nullptr;
		Theme theme;
		{
			while (!sceneReady_.load(std::memory_order_acquire)) {
				sceneReady_.wait(false, std::memory_order_acquire);
			}
			if (abortPending_.load(std::memory_order_acquire)) {
				return nullptr;  // Quit/析构发生在 Run() 之前：不建宿主，直接走关闭路径。
			}
			entries = std::move(scene_);
			for (const auto& facade : facades_) {
				if (facade) {
					facades.push_back(facade.get());
				}
			}
			root = root_.get();
			theme = theme_;
		}
		// R16：宿主 5 个固定格式从 DefaultFont 派生（同一注册表，缓存命中）。
		graphics.fonts = widgetContext_.fonts;
		auto host = std::make_unique<facade::ShadowHost>(std::move(graphics),
			std::move(callbacks), std::move(entries), root, std::move(facades), &layoutRequested_, theme,
			showDiagnostics_, layerHost_.get());
		fusion::platform::UiWindowLoop::Instance().RequestRedraw();
		return host;
	}

	inline void App::InstallPropertyDispatch() {
		fusion::ui::facade::PropertyChangeQueue* queue = propertyQueue_.get();
		aver::verify(queue != nullptr,
			"App::InstallPropertyDispatch 失败：Property 帧尾派发队列没有创建");
		// 在用户 hooks 之外再包一层：多窗口时各窗口只动自己的队列。
		std::function<void(fusion::ui::UiHost&)> userOnFrame = std::move(hooks_.onFrame);
		std::function<void()> userAfterPresent = std::move(hooks_.onAfterPresent);
		hooks_.onFrame = [this, queue, userOnFrame = std::move(userOnFrame)](fusion::ui::UiHost& host) {
			// 帧首：用户 onFrame / CommitFrame 期间创建的订阅与属性写都进本窗口队列。
			fusion::ui::facade::PropertyDispatchScope scope(queue);
			// R19：主题先在帧首一次生效（早于用户 onFrame / CommitFrame / Arrange / 绘制）。
			ApplyThemeFrameBegin(host);
			if (userOnFrame) {
				userOnFrame(host);
			}
		};
		hooks_.onAfterPresent = [this, queue, userAfterPresent = std::move(userAfterPresent)] {
			// 帧尾：EndDraw/Present 之后统一派发（不持锁）；回调里再写落到下一帧。
			fusion::ui::facade::PropertyDispatchScope scope(queue);
			queue->Drain();
			// R19.7：OnThemeChanged 帧尾派发（同一帧多次切换只派发一次末值）。
			themeService_.DispatchThemeChanged();
			if (userAfterPresent) {
				userAfterPresent();
			}
		};
	}

	inline void App::ApplyThemeFrameBegin(fusion::ui::UiHost& host) {
		const bool changed = themeService_.ApplyPendingTheme();
		if (!changed && themePublished_) {
			return;
		}
		const ::ui::ThemeTokens previousTokens = theme_.tokens;
		theme_ = themeService_.Current();
		// 新建控件从 tokens 取色；已存在控件由绘制期角色映射换色。
		// 但"已存在"控件手里拿的是**构造期** tokens 的颜色值（widgetContext_.tokens），
		// 必须先把这套调色板登记成"源颜色 → 角色"，绘制期 ResolveThemeColor 才查得到
		// 角色；否则控件颜色不在源表里，切主题后仍保持旧色（典型现象：`app.theme`
		// 改了 secondary，已创建的次要按钮还是原来的底色）。
		::fusion::ui::facade::PublishThemeTokens(widgetContext_.tokens);
		widgetContext_.theme = theme_;
		widgetContext_.tokens = theme_.tokens;
		// 渲染线程发布本窗口当前 tokens（线程局部；多窗口互不串）。
		::fusion::ui::facade::PublishThemeTokens(theme_.tokens);
		themePublished_ = true;
		if (changed) {
			// 只作废"颜色已烘焙"的渲染缓存/静态段；布局与命中索引不动（纯颜色切换不重排）。
			host.InvalidateRenderCachesForTheme();
			// R27：只有几何类 token（radius/controlHeight/spacing/字号/阴影）变了才允许重排。
			// 重排后 ScrollArea 视口/滚动范围会变，clip 由下一帧按新 bounds 重算（host 负责）。
			if (!::ui::ChangedTokensAreGeometryOnly(previousTokens, theme_.tokens)) {
				host.RequestLayout();
			}
			fusion::platform::UiWindowLoop::Instance().RequestRedraw();
		}
	}

	inline Connection App::OnThemeChanged(std::function<void(const Theme&)> callback) {
		return themeService_.OnThemeChanged(std::move(callback));
	}

	inline Connection App::OnThemeChanged(LifetimeToken& lifetime, std::function<void(const Theme&)> callback) {
		return themeService_.OnThemeChanged(lifetime, std::move(callback));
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

	// ------------------------------------------------------------------
	// Container 树（布局在 facade 层递归，host 只认根容器）
	// ------------------------------------------------------------------

inline Container::Container(App* owner, ContainerKind kind, Column options)
		: owner_(owner), kind_(kind), column_(options),
		  anchors(ui::anchors::EnsureContainerSet(anchorSet_, this)) {
		policy_ = MakeLayoutPolicy(kind_);
		overflowX = Property<Overflow&>(
			[this] { return overflowXValue_; },
			[this](Overflow value) { overflowXValue_ = value; RequestRedraw(); });
		overflowY = Property<Overflow&>(
			[this] { return overflowYValue_; },
			[this](Overflow value) { overflowYValue_ = value; RequestRedraw(); });
		scrollOffsetX = Property<float&>(
			[this] { return scrollOffsetXValue_; },
			[this](float value) {
				scrollOffsetXValue_ = (std::max)(0.0f, value);
				RequestRedraw();
			});
		scrollOffsetY = Property<float&>(
			[this] { return scrollOffsetYValue_; },
			[this](float value) {
				scrollOffsetYValue_ = (std::max)(0.0f, value);
				RequestRedraw();
			});
		scrollOffset = Property<float&>(
			[this] { return ScrollOffset(); },
			[this](float value) {
				if (scrollRaw_) {
					scrollRaw_->ApplyScrollOffset(value);
				}
				scrollOffsetYValue_ = value;
				RequestRedraw();
			});
	}

	inline Container::~Container() {
		anchors::ReleaseContainerSet(anchorSet_);
	}

	inline void Container::RequestRedraw() const {
		if (owner_) {
			owner_->RequestLayout();
		}
		else if (redrawRequest_) {
			redrawRequest_();
		}
	}

	inline std::optional<Theme> Container::EffectiveTheme() const {
		return ownTheme_.has_value() ? ownTheme_ : inheritedTheme_;
	}

	inline void Container::SetInheritedTheme(std::optional<Theme> value) {
		inheritedTheme_ = std::move(value);
		themeScopeDirty_ = true;
	}

	inline void Container::ApplyThemeScope() {
		themeScopeDirty_ = false;
		const std::optional<Theme> effective = EffectiveTheme();
		const auto applyToComponent = [&](fusion::ui::UIComponent* component) {
			if (!component) {
				return;
			}
			if (effective.has_value()) {
				component->themeScope = effective->tokens;
			}
			else {
				component->themeScope.reset();
			}
			// 颜色变了：作废该控件的命令缓存（几何/布局不变，命中索引不动）。
			component->ClearRenderCache();
		};
		applyToComponent(scrollRaw_);
		for (Child& child : children_) {
			if (child.facade) {
				applyToComponent(child.facade->Component());
			}
			else if (child.container) {
				child.container->SetInheritedTheme(effective);
				child.container->ApplyThemeScope();
			}
		}
		RequestRedraw();
	}

	inline bool Container::ChildVisible(const Child& child) const {
		if (child.facade) {
			const auto* component = child.facade->Component();
			return component == nullptr || component->Visible();
		}
		if (child.raw) {
			return child.raw->Visible();
		}
		return child.container != nullptr;
	}

	inline fusion::ui::UIComponent* Container::ChildComponent(const Child& child) const {
		if (child.facade) {
			return child.facade->Component();
		}
		if (child.raw) {
			return child.raw;
		}
		return nullptr;
	}

	inline float Container::ChildMeasureWidth(const Child& child) const {
		if (child.facade) {
			// 契约 §3.5：锚定节点在 Measure 阶段不参与父级自然尺寸累加。
			if (child.facade->HasAnyAnchor()) {
				return 0.0f;
			}
			// 契约 §2.5 优先级：显式 width > ideal > preferred。
			// （R62 的一等尺寸写在 `width` 上，不是 `preferredWidth`；漏了它会让
			//  Flow/Grid 的 Measure 把"120 宽的标签"当成 0 宽，折行行数算错。）
			if (const float fixed = child.facade->FixedWidthOrZero(); fixed > 0.0f) {
				return fixed;
			}
			if (child.facade->IdealWidth().IsFixed()) {
				return child.facade->ClampWidth(child.facade->IdealWidth().value);
			}
			return child.facade->PreferredWidth();
		}
		if (child.raw) {
			const D2D1_RECT_F rawBounds = child.raw->Bounds();
			return (std::max)(0.0f, rawBounds.right - rawBounds.left);
		}
		if (child.container != nullptr) {
			if (child.container->IdealWidth().IsFixed()) {
				return child.container->IdealWidth().value;
			}
			return child.container->PreferredWidth();
		}
		return 0.0f;
	}

	inline float Container::ChildMeasureHeight(const Child& child, float availableWidth) const {
		if (child.facade) {
			if (child.facade->HasAnyAnchor()) {
				return 0.0f;
			}
			// 契约 §2.5 优先级：显式 height > ideal > 内容测量（与宽度同口径）。
			if (const float fixed = child.facade->FixedHeightOrZero(); fixed > 0.0f) {
				return fixed;
			}
			if (child.facade->IdealHeight().IsFixed()) {
				return child.facade->ClampHeight(child.facade->IdealHeight().value);
			}
			return child.facade->PreferredHeight(availableWidth);
		}
		if (child.raw) {
			if (child.rawHeight > 0.0f) {
				return child.rawHeight;
			}
			const D2D1_RECT_F rawBounds = child.raw->Bounds();
			return (std::max)(0.0f, rawBounds.bottom - rawBounds.top);
		}
		if (child.container != nullptr) {
			if (child.container->IdealHeight().IsFixed()) {
				return child.container->IdealHeight().value;
			}
			return child.container->PreferredHeight(availableWidth);
		}
		return 0.0f;
	}

	namespace facade {
		// 一个子项在网格里占的格位（1-based、左闭右开 `[start, end)`，与 `ui::GridSpan` 同语义）。
		struct GridPlacement {
			int columnStart = 1;
			int columnEnd = 2;
			int rowStart = 1;
			int rowEnd = 2;
		};

		// 轨道列表为空时补一条隐式轨道：列取 `Fr(1)`（吃满可用宽，CSS 隐式列的等价物），
		// 行取 `Auto`（按内容高）。没有这一步，`Add<ui::Grid>({})` 会让 Arrange 去索引
		// 空的 `spec.columns` / `spec.rows`——同样是越界，只是换了个位置。
		inline std::vector<GridTrack> NormalizeGridTracks(const std::vector<GridTrack>& tracks,
			GridTrack implicit) {
			if (!tracks.empty()) {
				return tracks;
			}
			std::vector<GridTrack> fallback;
			fallback.push_back(implicit);
			return fallback;
		}

		// **唯一的自动排布实现**：显式项先占位，其余按 Add 顺序填第一个空位，
		// 网格满了压到最后一格（溢出可见，不静默丢子项）。
		//
		// Measure（PreferredWidth / PreferredHeight）与 Arrange 必须共用这一份。
		// v7 的 "vector subscript out of range" 就是两边各写一套的后果：测量用的是
		// 一个只自增、不回绕的游标，`rows = {Auto, Auto}` 配 3 个自动子项时游标走到
		// 索引 2，`rowHeights[2]`（size 2）直接越界——Debug 弹断言，Release 静默踩内存。
		inline std::vector<GridPlacement> ResolveGridPlacements(const std::vector<GridSpan>& columns,
			const std::vector<GridSpan>& rows, int columnCount, int rowCount) {
			columnCount = (std::max)(1, columnCount);
			rowCount = (std::max)(1, rowCount);
			const std::size_t count = columns.size();
			std::vector<GridPlacement> placements(count);
			std::vector<bool> occupied(static_cast<std::size_t>(columnCount) * static_cast<std::size_t>(rowCount), false);

			const auto cellIndex = [columnCount](int row, int column) {
				return static_cast<std::size_t>((row - 1) * columnCount + (column - 1));
			};
			const auto spanEnd = [](int start, int end, int limit) {
				const int wanted = end > start ? end : start + 1;
				return (std::clamp)(wanted, start + 1, limit + 1);
			};
			const auto isFree = [&](const GridPlacement& placement) {
				for (int row = placement.rowStart; row < placement.rowEnd; ++row) {
					for (int column = placement.columnStart; column < placement.columnEnd; ++column) {
						if (occupied[cellIndex(row, column)]) {
							return false;
						}
					}
				}
				return true;
			};
			const auto occupy = [&](const GridPlacement& placement) {
				for (int row = placement.rowStart; row < placement.rowEnd; ++row) {
					for (int column = placement.columnStart; column < placement.columnEnd; ++column) {
						occupied[cellIndex(row, column)] = true;
					}
				}
			};

			// 1) 显式区间夹进网格（越界的 1-based 值不会变成非法下标）。
			for (std::size_t index = 0; index < count; ++index) {
				GridPlacement& placement = placements[index];
				if (!columns[index].IsAuto()) {
					placement.columnStart = (std::clamp)(columns[index].start, 1, columnCount);
					placement.columnEnd = spanEnd(placement.columnStart, columns[index].end, columnCount);
				}
				if (index < rows.size() && !rows[index].IsAuto()) {
					placement.rowStart = (std::clamp)(rows[index].start, 1, rowCount);
					placement.rowEnd = spanEnd(placement.rowStart, rows[index].end, rowCount);
				}
			}
			// 2) 行列都显式的先占位。
			for (std::size_t index = 0; index < count; ++index) {
				if (!columns[index].IsAuto() && index < rows.size() && !rows[index].IsAuto()) {
					occupy(placements[index]);
				}
			}
			// 3) 其余按顺序找第一个空位。
			for (std::size_t index = 0; index < count; ++index) {
				GridPlacement& placement = placements[index];
				const bool explicitColumn = !columns[index].IsAuto();
				const bool explicitRow = index < rows.size() && !rows[index].IsAuto();
				if (explicitColumn && explicitRow) {
					continue;
				}
				const int columnSpan = (std::max)(1, placement.columnEnd - placement.columnStart);
				const int rowSpan = (std::max)(1, placement.rowEnd - placement.rowStart);
				bool found = false;
				if (explicitColumn) {
					for (int row = 1; row + rowSpan - 1 <= rowCount && !found; ++row) {
						GridPlacement candidate = placement;
						candidate.rowStart = row;
						candidate.rowEnd = row + rowSpan;
						if (isFree(candidate)) {
							placement = candidate;
							found = true;
						}
					}
				}
				else if (explicitRow) {
					for (int column = 1; column + columnSpan - 1 <= columnCount && !found; ++column) {
						GridPlacement candidate = placement;
						candidate.columnStart = column;
						candidate.columnEnd = column + columnSpan;
						if (isFree(candidate)) {
							placement = candidate;
							found = true;
						}
					}
				}
				else {
					for (int row = 1; row <= rowCount && !found; ++row) {
						for (int column = 1; column <= columnCount && !found; ++column) {
							const GridPlacement candidate{ column, column + 1, row, row + 1 };
							if (isFree(candidate)) {
								placement = candidate;
								found = true;
							}
						}
					}
				}
				if (!found) {
					placement.columnStart = columnCount;
					placement.columnEnd = columnCount + 1;
					placement.rowStart = rowCount;
					placement.rowEnd = rowCount + 1;
				}
				occupy(placement);
			}
			return placements;
		}
	} // namespace facade

	inline float Container::PreferredHeight(float availableWidth) const {
		if (preferredHeightValue_ > 0.0f) {
			return preferredHeightValue_;
		}
		const float padding = kind_ == ContainerKind::Row ? row_.padding
			: kind_ == ContainerKind::ScrollView ? scroll_.padding
			: kind_ == ContainerKind::Flow ? flow_.padding
			: kind_ == ContainerKind::Grid ? grid_.padding
			: column_.padding;
		const float gap = kind_ == ContainerKind::Row ? row_.gap
			: kind_ == ContainerKind::ScrollView ? scroll_.gap
			: kind_ == ContainerKind::Flow ? flow_.gapY
			: kind_ == ContainerKind::Grid ? grid_.gapY
			: column_.gap;
		// ---- Flow（契约 §3.2.1）：按假想可用宽度 W 折行，返回理想高度 ----
		if (kind_ == ContainerKind::Flow) {
			const float flowWidth = availableWidth > 0.0f
				? (std::max)(1.0f, availableWidth - padding * 2.0f) : 0.0f;
			float lineWidth = 0.0f;
			float lineHeight = 0.0f;
			float total = 0.0f;
			bool hasLine = false;
			for (const Child& child : children_) {
				if (!ChildVisible(child)) {
					continue;
				}
				float width = ChildMeasureWidth(child);
				if (width <= 0.0f && child.facade) {
					width = (std::max)(0.0f, child.facade->ContentSize(0.0f).width);
				}
				const float height = ChildMeasureHeight(child, width);
				if (flowWidth > 0.0f && hasLine && lineWidth + flow_.gapX + width > flowWidth) {
					total += lineHeight + flow_.gapY;
					lineWidth = width;
					lineHeight = height;
				}
				else {
					lineWidth += (hasLine ? flow_.gapX : 0.0f) + width;
					lineHeight = (std::max)(lineHeight, height);
				}
				hasLine = true;
			}
			return total + (hasLine ? lineHeight : 0.0f) + padding * 2.0f;
		}
		// ---- Grid（契约 §3.3.1）：按行取最大子项高 ----
		if (kind_ == ContainerKind::Grid) {
			const std::vector<GridTrack> rowTracks = facade::NormalizeGridTracks(grid_.rows, GridTrack::Auto());
			const std::vector<GridTrack> columnTracks = facade::NormalizeGridTracks(grid_.columns, GridTrack::Fr(1.0f));
			const int rowCount = static_cast<int>(rowTracks.size());

			// 只看真正参与网格流的子项（锚定子项由 SolveAnchoredChildren 接管，不占格位）。
			std::vector<const Child*> items;
			std::vector<GridSpan> columnSpans;
			std::vector<GridSpan> rowSpans;
			items.reserve(children_.size());
			for (const Child& child : children_) {
				if (!ChildVisible(child)) {
					continue;
				}
				GridSpan column;
				GridSpan row;
				if (child.facade) {
					if (child.facade->HasAnyAnchor()) {
						continue;
					}
					column = child.facade->gridColumn;
					row = child.facade->gridRow;
				}
				else if (child.container) {
					column = child.container->gridColumn;
					row = child.container->gridRow;
				}
				items.push_back(&child);
				columnSpans.push_back(column);
				rowSpans.push_back(row);
			}

			std::vector<float> rowHeights(static_cast<std::size_t>(rowCount), 0.0f);
			for (int index = 0; index < rowCount; ++index) {
				if (rowTracks[static_cast<std::size_t>(index)].kind == GridTrack::Kind::Fixed) {
					rowHeights[static_cast<std::size_t>(index)] =
						(std::max)(0.0f, rowTracks[static_cast<std::size_t>(index)].value);
				}
			}
			const std::vector<facade::GridPlacement> placements = facade::ResolveGridPlacements(
				columnSpans, rowSpans, static_cast<int>(columnTracks.size()), rowCount);
			for (std::size_t index = 0; index < items.size(); ++index) {
				const facade::GridPlacement& placement = placements[index];
				const int span = (std::max)(1, placement.rowEnd - placement.rowStart);
				const float share = ChildMeasureHeight(*items[index], 0.0f) / static_cast<float>(span);
				for (int row = placement.rowStart; row < placement.rowEnd && row <= rowCount; ++row) {
					float& target = rowHeights[static_cast<std::size_t>(row - 1)];
					target = (std::max)(target, share);
				}
			}
			float sum = 0.0f;
			for (const float height : rowHeights) {
				sum += height;
			}
			return sum + grid_.gapY * static_cast<float>(rowCount - 1) + padding * 2.0f;
		}
		// 子项可用宽度：父级没给就用本容器的 preferredWidth（仍未知则 0 = 按内容自身宽度）。
		const float contentWidth = availableWidth > 0.0f
			? (std::max)(1.0f, availableWidth - padding * 2.0f)
			: 0.0f;
		if (kind_ == ContainerKind::Row || kind_ == ContainerKind::Overlay) {
			float best = 0.0f;
			for (const Child& child : children_) {
				if (ChildVisible(child)) {
					best = (std::max)(best, ChildMeasureHeight(child, contentWidth));
				}
			}
			return best + padding * 2.0f;
		}
		float sum = 0.0f;
		bool first = true;
		for (const Child& child : children_) {
			if (!ChildVisible(child)) {
				continue;
			}
			if (!first) {
				sum += gap;
			}
			first = false;
			sum += ChildMeasureHeight(child, contentWidth);
		}
		return sum + padding * 2.0f;
	}

	inline float Container::PreferredWidth() const {
		if (preferredWidthValue_ > 0.0f) {
			return preferredWidthValue_;
		}
		float best = 0.0f;
		if (kind_ == ContainerKind::Grid) {
			const std::vector<GridTrack> columnTracks = facade::NormalizeGridTracks(grid_.columns, GridTrack::Fr(1.0f));
			const std::vector<GridTrack> rowTracks = facade::NormalizeGridTracks(grid_.rows, GridTrack::Auto());
			const int columnCount = static_cast<int>(columnTracks.size());

			std::vector<const Child*> items;
			std::vector<GridSpan> columnSpans;
			std::vector<GridSpan> rowSpans;
			items.reserve(children_.size());
			for (const Child& child : children_) {
				if (!ChildVisible(child)) {
					continue;
				}
				GridSpan column;
				GridSpan row;
				if (child.facade) {
					if (child.facade->HasAnyAnchor()) {
						continue;
					}
					column = child.facade->gridColumn;
					row = child.facade->gridRow;
				}
				else if (child.container) {
					column = child.container->gridColumn;
					row = child.container->gridRow;
				}
				items.push_back(&child);
				columnSpans.push_back(column);
				rowSpans.push_back(row);
			}

			std::vector<float> columnWidths(static_cast<std::size_t>(columnCount), 0.0f);
			for (int index = 0; index < columnCount; ++index) {
				if (columnTracks[static_cast<std::size_t>(index)].kind == GridTrack::Kind::Fixed) {
					columnWidths[static_cast<std::size_t>(index)] =
						(std::max)(0.0f, columnTracks[static_cast<std::size_t>(index)].value);
				}
			}
			const std::vector<facade::GridPlacement> placements = facade::ResolveGridPlacements(
				columnSpans, rowSpans, columnCount, static_cast<int>(rowTracks.size()));
			for (std::size_t index = 0; index < items.size(); ++index) {
				const facade::GridPlacement& placement = placements[index];
				const int span = (std::max)(1, placement.columnEnd - placement.columnStart);
				const float share = ChildMeasureWidth(*items[index]) / static_cast<float>(span);
				for (int column = placement.columnStart; column < placement.columnEnd && column <= columnCount; ++column) {
					float& target = columnWidths[static_cast<std::size_t>(column - 1)];
					target = (std::max)(target, share);
				}
			}
			float sum = 0.0f;
			for (const float width : columnWidths) {
				sum += width;
			}
			return sum + grid_.gapX * static_cast<float>(columnCount - 1) + grid_.padding * 2.0f;
		}
		if (kind_ == ContainerKind::Column || kind_ == ContainerKind::Overlay
			|| kind_ == ContainerKind::ScrollView || kind_ == ContainerKind::Free) {
			for (const Child& child : children_) {
				if (ChildVisible(child)) {
					best = (std::max)(best, ChildMeasureWidth(child));
				}
			}
			const float padding = kind_ == ContainerKind::Column || kind_ == ContainerKind::Free
				? column_.padding
				: kind_ == ContainerKind::ScrollView ? scroll_.padding : 0.0f;
			return best + padding * 2.0f;
		}
		const float padding = row_.padding;
		float sum = 0.0f;
		float weightTotal = 0.0f;
		bool first = true;
		for (const Child& child : children_) {
			if (!ChildVisible(child)) {
				continue;
			}
			if (!first) {
				sum += row_.gap;
			}
			first = false;
			float width = ChildMeasureWidth(child);
			if (child.facade && child.facade->Stretch() > 0.0f) {
				width = (std::max)(width, child.facade->MinWidth());
				weightTotal += child.facade->Stretch();
			}
			else if (child.container && child.container->Stretch() > 0.0f) {
				width = (std::max)(width, child.container->MinWidth());
				weightTotal += child.container->Stretch();
			}
			sum += width;
		}
		// 含 stretch 子项的 Row 没有"固有宽度"：它的宽度由父容器分配。
		// 之前这里返回"仅 gap 之和"（例如 3 个零固有宽子项 = 16），ScrollView 会把它
		// 当成 intrinsic width 把整行夹到 16，子项再按权重分到 0 宽——表现为
		// "控件明明创建了却只剩一条细线"（3 个 Layout family 按钮就是这样消失的）。
		if (weightTotal > 0.0f) {
			return 0.0f;
		}
		return sum + padding * 2.0f;
	}

inline std::unique_ptr<LayoutPolicy> MakeLayoutPolicy(ContainerKind kind) {
		switch (kind) {
		case ContainerKind::Column: return std::make_unique<ColumnLayout>();
		case ContainerKind::Row: return std::make_unique<RowLayout>();
		case ContainerKind::ScrollView: return std::make_unique<ScrollLayout>();
		case ContainerKind::Overlay: return std::make_unique<OverlayLayout>();
		case ContainerKind::Flow: return std::make_unique<FlowLayout>();
		case ContainerKind::Grid: return std::make_unique<GridLayout>();
		case ContainerKind::Free: return std::make_unique<FreeLayout>();
		}
		return std::make_unique<ColumnLayout>();
	}

	inline void Container::SetOverflowOptions(Overflow x, Overflow y) {
		overflowXValue_ = x;
		overflowYValue_ = y;
	}

	inline bool Container::IsScrollContainer() const {
		return OverflowClips(overflowXValue_) || OverflowClips(overflowYValue_);
	}

	inline fusion::ui::UIComponent* Container::ScrollComponent() const {
		return static_cast<fusion::ui::UIComponent*>(scrollRaw_);
	}

	inline bool Container::NeedsVerticalScrollBar() const {
		if (!OverflowScrolls(overflowYValue_)) {
			return false;
		}
		const float viewport = (std::max)(1.0f, (bounds_.bottom - bounds_.top) - 4.0f);
		return contentHeight_ > viewport + 0.5f;
	}

	inline bool Container::NeedsHorizontalScrollBar() const {
		if (!OverflowScrolls(overflowXValue_)) {
			return false;
		}
		const float viewport = (std::max)(1.0f, (bounds_.right - bounds_.left) - 4.0f);
		return contentWidth_ > viewport + 0.5f;
	}

	inline D2D1_RECT_F Container::ContentClipRect() const {
		// ScrollView 的历史口径（终稿 §九-3）：内容区 = bounds，2px 内缩与 18px
		// 条槽仍由 ScrollLayout 内部保留，强行统一到 10 会改 demo 视觉（R8 红线）。
		if (kind_ == ContainerKind::ScrollView) {
			return bounds_;
		}
		if (!OverflowClips(overflowXValue_) && !OverflowClips(overflowYValue_)) {
			return bounds_;
		}
		D2D1_RECT_F rect = D2D1::RectF(
			bounds_.left + kContentInset, bounds_.top + kContentInset,
			(std::max)(bounds_.left + kContentInset, bounds_.right - kContentInset),
			(std::max)(bounds_.top + kContentInset, bounds_.bottom - kContentInset));
		if (!overlay) {
			if (NeedsVerticalScrollBar()) {
				rect.right = (std::max)(rect.left + 1.0f, rect.right - fusion::ui::kScrollbarReserveExtent);
			}
			if (NeedsHorizontalScrollBar()) {
				rect.bottom = (std::max)(rect.top + 1.0f, rect.bottom - fusion::ui::kScrollbarReserveExtent);
			}
		}
		return rect;
	}

	inline float Container::HorizontalAdapter::ViewportHeight() const {
		// 横向"视口高度"= 可用宽度（ScrollableContent 的纵向语义只在这里被复用）。
		float viewport = (std::max)(1.0f, (owner_.bounds_.right - owner_.bounds_.left) - 2.0f * kContentInset);
		if (owner_.NeedsVerticalScrollBar() && !owner_.overlay) {
			viewport = (std::max)(1.0f, viewport - fusion::ui::kScrollbarReserveExtent);
		}
		return viewport;
	}

	inline void Container::HorizontalAdapter::SetScrollY(float value) {
		const float viewport = ViewportHeight();
		const float maxScroll = (std::max)(0.0f, owner_.contentWidth_ - viewport);
		const float clamped = (std::clamp)(value, 0.0f, maxScroll);
		if (std::fabs(clamped - owner_.scrollOffsetXValue_) <= 0.01f) {
			return;
		}
		owner_.scrollOffsetXValue_ = clamped;
		owner_.RequestRedraw();
	}

	inline void Container::HorizontalAdapter::OnScrollbarReveal() {
		// 条的 reveal 由 ScrollBar 自己维护；这里只需下一帧重排内容。
		owner_.RequestRedraw();
	}

	inline std::array<fusion::ui::detail::ScrollBar*, 2> Container::ScrollBars() const {
		std::array<fusion::ui::detail::ScrollBar*, 2> bars{};
		if (scrollRaw_ != nullptr) {
			bars[0] = &scrollRaw_->VerticalBar();
			if (horizontalAdapter_ != nullptr) {
				bars[1] = &scrollRaw_->HorizontalBar();
			}
		}
		return bars;
	}

	inline void Container::SetScrollBarLaneHost(::ui::facade::LayerHost* host) {
		laneHost_ = host;
		for (const Child& child : children_) {
			if (child.container != nullptr) {
				child.container->SetScrollBarLaneHost(host);
			}
		}
	}

	inline bool Container::ScrollLaneCreated() const {
		return scrollBarLane_ != nullptr && scrollBarLane_->Created();
	}

	inline int Container::ScrollLaneDrawsForTest() const {
		return scrollBarLane_ != nullptr ? scrollBarLane_->ViewDrawsForTest() : 0;
	}

	inline void Container::SyncScrollBarLane() {
		if (!laneAutoAttach_) {
			return;   // App 内置场景：R55 内容层路径（lane 坐标系修好后再打开）
		}
		if (laneHost_ == nullptr || scrollRaw_ == nullptr) {
			return;
		}
		if (!OverflowScrolls(overflowXValue_) && !OverflowScrolls(overflowYValue_)) {
			return;
		}
		if (scrollBarLane_ == nullptr) {
			scrollBarLane_ = std::make_unique<fusion::ui::ScrollBarLane>(laneHost_,
				fusion::ui::ScrollBarLane::Options{ .z = 1, .vertical = true });
		}
		scrollBarLane_->SetHostBounds(bounds_);
		scrollBarLane_->SetHostVisible(scrollRaw_->Visible());
		if (NeedsVerticalScrollBar()) {
			(void)scrollBarLane_->Attach(scrollRaw_->VerticalBar());
		}
		else {
			scrollBarLane_->DetachBar(true);
		}
		if (horizontalAdapter_ != nullptr && NeedsHorizontalScrollBar()) {
			(void)scrollBarLane_->Attach(scrollRaw_->HorizontalBar());
		}
		else {
			scrollBarLane_->DetachBar(false);
		}
	}

	inline fusion::ui::ClipViewport Container::ClipViewportNow() const {
		fusion::ui::ClipViewport viewport;
		// ScrollView / 溢出容器都用自己的 ScrollSurface 的 2px 内缩视口；
		// 普通容器没有裁剪，视口 = 自己的内容区。
		viewport.clip = scrollRaw_ != nullptr ? scrollRaw_->ContentClipBounds() : ContentClipRect();
		viewport.scrollX = scrollOffsetXValue_;
		viewport.scrollY = scrollRaw_ != nullptr ? scrollRaw_->ScrollOffset() : scrollOffsetYValue_;
		viewport.generation = clipGeneration_;
		return viewport;
	}

	inline void Container::BindScrollBar(fusion::ui::detail::ScrollBar& bar) {
		aver::verify(scrollRaw_ != nullptr,
			"Container::BindScrollBar 失败：该容器没有溢出能力（请先设 overflowX/overflowY）");
		bar.Bind(scrollRaw_);
	}

	inline void Container::PlaceChild(const Child& child, const D2D1_RECT_F& bounds) {
		fusion::ui::UIComponent* component = ChildComponent(child);
		if (component == nullptr) {
			return;
		}
		// Parent() 语义 = "最近的滚动视口"（终稿 §二·法则 4 注），只用于滚动悬停/
		// 弹层锚点兜底；裁剪一律走内联裁剪链，不再沿 parent 推导。
		if (scrollRaw_ != nullptr && component->Parent() != scrollRaw_) {
			component->parent = scrollRaw_;
		}
		component->SetLayoutManagedBounds(bounds);
		// 契约 §3.5：先定框、再排内。Component 层 facade 的内嵌容器在这里递归布局，
		// 与容器的 ArrangeChild（子容器递归）是同一条时序。
		if (child.facade != nullptr) {
			child.facade->ArrangeInner(bounds);
		}
	}

	inline void Container::ArrangeChild(const Child& child, const D2D1_RECT_F& bounds) {
		PlaceChild(child, bounds);
		if (child.container != nullptr) {
			child.container->ArrangeInternal(bounds);
		}
	}

	inline float Container::Arrange(const D2D1_RECT_F& rect, float scrollOffset) {
		(void)scrollOffset;
		const float contentHeight = ArrangeInternal(rect);
		// 裁剪链在整棵树排完后从根一次写入：O(N)、不查表、不 dynamic_cast。
		WriteClipChains(ClipChain{});
		return contentHeight;
	}

	inline void Container::WriteClipChains(const ClipChain& inherited) {
		ClipChain chain = inherited;
		if (kind_ == ContainerKind::ScrollView && scrollRaw_ != nullptr) {
			// ScrollView 的历史口径：内容区 = 内部 ScrollArea 的 2px 内缩（+条预留）。
			fusion::ui::ClipViewport viewport;
			viewport.clip = scrollRaw_->ContentClipBounds();
			viewport.scrollX = 0.0f;
			viewport.scrollY = scrollRaw_->ScrollOffset();
			viewport.generation = clipGeneration_++;
			chain.Push(viewport);
		}
		else if (kind_ != ContainerKind::ScrollView && IsScrollContainer()) {
			fusion::ui::ClipViewport viewport;
			viewport.clip = ContentClipRect();
			viewport.scrollX = scrollOffsetXValue_;
			viewport.scrollY = scrollOffsetYValue_;
			viewport.generation = clipGeneration_++;
			chain.Push(viewport);
		}
		for (const Child& child : children_) {
			fusion::ui::UIComponent* component = ChildComponent(child);
			if (component != nullptr && component->Visible()) {
				const bool floating = child.facade != nullptr && child.facade->floatingLane;
				if (component->HasOpenPopup() || floating) {
					// 终稿 §九-1：弹层/悬浮件必须画到 bounds 外也完整可见 → 链深恒 0。
					component->SetClipChain({});
				}
				else {
					component->SetClipChain(
						std::span<const fusion::ui::ClipViewport>(chain.viewports.data(), chain.depth));
				}
			}
			if (child.container != nullptr) {
				child.container->WriteClipChains(chain);
			}
		}
	}

	inline float Container::ArrangeInternal(const D2D1_RECT_F& rect) {
		// R19.5：子树主题在布局帧首下发（此时组件已由宿主接管；只换颜色作用域）。
		if (themeScopeDirty_) {
			ApplyThemeScope();
		}
		const float width = (std::max)(1.0f, rect.right - rect.left);
		const float height = (std::max)(1.0f, rect.bottom - rect.top);
		bounds_ = D2D1::RectF(rect.left, rect.top, rect.left + width, rect.top + height);
		if (policy_ == nullptr) {
			policy_ = MakeLayoutPolicy(kind_);
		}
		// ScrollView：历史路径（内部 ScrollArea 自己管滚动量/内容高，18px 条槽不变）。
		if (kind_ == ContainerKind::ScrollView) {
			contentHeight_ = policy_->Arrange(*this, bounds_, 0.0f, 0.0f);
			contentWidth_ = bounds_.right - bounds_.left;
			if (scrollRaw_ != nullptr) {
				scrollOffsetYValue_ = scrollRaw_->ScrollOffset();
			}
			SyncScrollBarLane();
			return contentHeight_;
		}
		if (scrollRaw_ != nullptr) {
			scrollRaw_->SetLayoutManagedBounds(bounds_);
		}
		// 横向滚动：ScrollableContent 契约不变，用适配器把 ScrollY 映射到 scrollOffsetX。
		if (OverflowScrolls(overflowXValue_) && scrollRaw_ != nullptr && horizontalAdapter_ == nullptr) {
			horizontalAdapter_ = std::make_unique<HorizontalAdapter>(*this);
			scrollRaw_->BindHorizontal(horizontalAdapter_.get());
		}
		// 先用上一帧的内容高度决定"要不要预留条"，只有跨过阈值才重排第二遍
		// （避免每个容器每帧两遍布局让缓存整片作废）。
		const bool reserveBefore = NeedsVerticalScrollBar();
		const bool horizontalBefore = NeedsHorizontalScrollBar();
		D2D1_RECT_F content = ContentClipRect();
		float scrollY = scrollOffsetYValue_;
		if (scrollRaw_ != nullptr) {
			scrollRaw_->contentHeight = contentHeight_;
			scrollRaw_->ApplyScrollOffset(scrollY);
			scrollY = scrollRaw_->ScrollOffset();
			scrollOffsetYValue_ = scrollY;
		}
		auto clampHorizontal = [&] {
			if (!OverflowScrolls(overflowXValue_) || horizontalAdapter_ == nullptr) {
				scrollOffsetXValue_ = 0.0f;
				return;
			}
			const float viewportWidth = (std::max)(1.0f,
				(bounds_.right - bounds_.left) - 2.0f * kContentInset
				- (NeedsVerticalScrollBar() && !overlay ? fusion::ui::kScrollbarReserveExtent : 0.0f));
			const float maxScroll = (std::max)(0.0f, contentWidth_ - viewportWidth);
			scrollOffsetXValue_ = (std::clamp)(scrollOffsetXValue_, 0.0f, maxScroll);
		};
		contentHeight_ = policy_->Arrange(*this, content, scrollOffsetXValue_, scrollY);
		clampHorizontal();
		if (scrollRaw_ != nullptr) {
			scrollRaw_->contentHeight = contentHeight_;
			scrollRaw_->ApplyScrollOffset(scrollY);
			scrollOffsetYValue_ = scrollRaw_->ScrollOffset();
		}
		if (NeedsVerticalScrollBar() != reserveBefore || NeedsHorizontalScrollBar() != horizontalBefore) {
			content = ContentClipRect();
			contentHeight_ = policy_->Arrange(*this, content, scrollOffsetXValue_, scrollOffsetYValue_);
			clampHorizontal();
			if (scrollRaw_ != nullptr) {
				scrollRaw_->contentHeight = contentHeight_;
				scrollRaw_->ApplyScrollOffset(scrollOffsetYValue_);
				scrollOffsetYValue_ = scrollRaw_->ScrollOffset();
			}
		}
		SyncScrollBarLane();
		return contentHeight_;
	}

	// ------------------------------------------------------------------
	// LayoutPolicy 实现（从 app.hpp 旧的四个 Arrange 分支原样搬入）
	// ------------------------------------------------------------------

	inline float ColumnLayout::Arrange(Container& owner, const D2D1_RECT_F& contentRect, float scrollX, float scrollY) {
		(void)scrollX;
		using Child = Container::Child;
		const float padding = owner.column_.padding;
		const D2D1_RECT_F inner = D2D1::RectF(
			contentRect.left + padding, contentRect.top + padding,
			(std::max)(contentRect.left + padding, contentRect.right - padding),
			(std::max)(contentRect.top + padding, contentRect.bottom - padding));
		// 主轴（高）= 标准 Flexbox 分配；交叉轴（宽）= 撑满列宽或按 align 落点。
		struct Slot {
			const Child* child = nullptr;
			// 0 = 撑满列宽；>0 = 用控件自己的 preferredWidth（基线 VerticalStackLayout
			// 对 Left/Center/Right 对齐的子项就是这么排的）。
			float width = 0.0f;
			Align align = Align::Stretch;
			// R62：显式尺寸不夹到可用宽/高（Inherit 取父外框，允许含 padding）；
			// heightExact 标记"主轴尺寸已经定死"，不再走 ChildMeasureHeight。
			bool widthExact = false;
			bool heightExact = false;
		};
		std::vector<Slot> slots;
		std::vector<facade::FlexItem> flex;
		slots.reserve(owner.children_.size());
		flex.reserve(owner.children_.size());
		const float available = (std::max)(1.0f, inner.right - inner.left);
		// 契约 §3.8：有 anchors 的子项剥离出流式，最后按拓扑序解。
		owner.SplitAnchoredChildren();
		// 纵向**不做**弹性推断：列的主轴尺寸就是内容高度（文本行、卡片、按钮行都有
		// 自己的高），让没写 grow 的容器去吃剩余高度会把"一行 20px 的标签"拉成整屏，
		// 也会把上层控件（Empty/Card）的内部几何挤出 bounds（实测按钮变成点不到）。
		// 要占剩余高度请显式写 `.grow`（= 旧 `stretch`），语义与迁移前一致。
		for (const Child& child : owner.children_) {
			if (!owner.ChildVisible(child) || child.anchored) {
				continue;
			}
			Slot slot;
			slot.child = &child;
			facade::FlexItem item;
			if (child.facade) {
				item.grow = child.facade->Stretch();
				item.minExtent = child.facade->MinHeight();
				item.maxExtent = child.facade->MaxHeight();
				slot.align = child.facade->align;
				// R62：交叉轴（宽）——数字 > Inherit > Auto > preferredWidth。
				const Size widthSpec = child.facade->WidthSpec();
				const Size heightSpec = child.facade->HeightSpec();
				if (const float fixedWidth = child.facade->FixedWidthOrZero(); fixedWidth > 0.0f) {
					slot.width = (std::min)(fixedWidth, available);
				}
				else if (widthSpec.IsInherit()) {
					// 继承父容器同轴外框尺寸（父级 auto 时它已经在自己的 rect 里解析过）。
					slot.width = (std::max)(1.0f, contentRect.right - contentRect.left);
					slot.widthExact = true;
				}
				else if (widthSpec.IsAuto()) {
					slot.width = available;
				}
				else if (item.grow <= 0.0f && child.facade->PreferredWidth() > 0.0f) {
					slot.width = (std::min)(child.facade->PreferredWidth(), available);
				}
				// R62：主轴（高）——显式固定高不参与弹性分配，且不被 stretch 覆盖；
				// min/max 已在 FixedHeightOrZero() 里夹过，这里清零避免二次夹紧。
				if (const float fixedHeight = child.facade->FixedHeightOrZero(); fixedHeight > 0.0f) {
					item.grow = 0.0f;
					item.minExtent = 0.0f;
					item.maxExtent = 0.0f;
					item.natural = fixedHeight;
					slot.heightExact = true;
				}
				else if (heightSpec.IsInherit()) {
					item.grow = 0.0f;
					item.natural = (std::max)(1.0f, contentRect.bottom - contentRect.top);
					slot.heightExact = true;
				}
				else if (heightSpec.IsAuto()) {
					// Auto = 撑满父级可用内高（含 padding 扣减），等价于 stretch=1。
					item.grow = 1.0f;
				}
			}
			else if (child.container) {
				item.grow = child.container->Stretch();
				item.minExtent = child.container->MinHeight();
				item.maxExtent = child.container->MaxHeight();
				const float explicitWidth = child.container->ExplicitWidth();
				if (item.grow <= 0.0f && explicitWidth > 0.0f) {
					slot.width = (std::min)(explicitWidth, available);
				}
			}
			else if (child.raw) {
				switch (child.raw->HorizontalLayoutAlign()) {
				case fusion::ui::LayoutHorizontalAlign::Left: slot.align = Align::Left; break;
				case fusion::ui::LayoutHorizontalAlign::Center: slot.align = Align::Center; break;
				case fusion::ui::LayoutHorizontalAlign::Right: slot.align = Align::Right; break;
				default: slot.align = Align::Stretch; break;
				}
				if (slot.align != Align::Stretch) {
					const D2D1_RECT_F rawBounds = child.raw->Bounds();
					slot.width = (std::min)((std::max)(1.0f, rawBounds.right - rawBounds.left), available);
				}
			}
			// 只有固定项需要自然高度：拉伸项的主轴尺寸由剩余空间按比例给（旧实现拿
			// minHeight 当基准再叠剩余，嵌套的中间容器就永远吃不到那块空间）。
			if (item.grow <= 0.0f && !slot.heightExact) {
				// 契约 §3.2/§3.3：Flow/Grid 的高度依赖**最终**宽度，所以测量宽度必须
				// 先按 min/max 夹紧（否则"容器宽 500 却按 964 折行"，高度会停在一行）。
				float measureWidth = available;
				if (child.facade != nullptr) {
					measureWidth = child.facade->ClampWidth(available);
				}
				else if (child.container != nullptr) {
					const Container* box = child.container;
					if (box->MaxWidth() > 0.0f) {
						measureWidth = (std::min)(measureWidth, box->MaxWidth());
					}
					if (box->MinWidth() > 0.0f) {
						measureWidth = (std::max)(measureWidth, box->MinWidth());
					}
					measureWidth = (std::max)(1.0f, measureWidth);
				}
				item.natural = (std::max)(1.0f, owner.ChildMeasureHeight(child, measureWidth));
			}
			slots.push_back(slot);
			flex.push_back(item);
		}
		facade::DistributeFlexMainAxis(flex, inner.bottom - inner.top, owner.column_.gap);
		float y = inner.top - scrollY;
		float used = 0.0f;
		bool anyGrow = false;
		for (std::size_t index = 0; index < flex.size(); ++index) {
			const Slot& slot = slots[index];
			const float height = flex[index].extent;
			if (flex[index].grow > 0.0f) {
				anyGrow = true;
			}
			float width = slot.widthExact
				? slot.width
				: (slot.width > 0.0f ? (std::min)(slot.width, available) : available);
			// 契约 §2.5：min/max 是**协商约束**，对"撑满列宽"和"容器子项"同样生效
			// （只写 grow 的旧场景 min/max 都是 0，行为与 v6 逐字一致）。
			if (slot.child->facade != nullptr) {
				width = slot.child->facade->ClampWidth(width);
			}
			else if (slot.child->container != nullptr) {
				const Container* box = slot.child->container;
				if (box->MaxWidth() > 0.0f) {
					width = (std::min)(width, box->MaxWidth());
				}
				if (box->MinWidth() > 0.0f) {
					width = (std::max)(width, box->MinWidth());
				}
			}
			float x = inner.left;
			if (slot.align == Align::Center) {
				x = inner.left + (available - width) * 0.5f;
			}
			else if (slot.align == Align::Right) {
				x = inner.right - width;
			}
			owner.ArrangeChild(*slot.child, D2D1::RectF(x, y, x + width, y + height));
			y += height + owner.column_.gap;
			used += height;
		}
		if (flex.size() > 1) {
			used += owner.column_.gap * static_cast<float>(flex.size() - 1);
		}
		// Column 的子项默认撑满可用宽，自然宽度 = 内容区宽度（不会横向溢出）。
		owner.contentWidth_ = contentRect.right - contentRect.left;
		owner.SolveAnchoredChildren(contentRect);
		if (anyGrow) {
			// 有拉伸子项时，整列高度由父容器分配（已经吃掉剩余空间）；
			// 再把自然内容高度报给外层，会让滚动容器多出一条不需要的滚动条。
			return (inner.bottom - inner.top) + padding * 2.0f;
		}
		return used + padding * 2.0f;
	}

	inline float RowLayout::Arrange(Container& owner, const D2D1_RECT_F& contentRect, float scrollX, float scrollY) {
		(void)scrollY;
		using Child = Container::Child;
		const float padding = owner.row_.padding;
		const D2D1_RECT_F inner = D2D1::RectF(
			contentRect.left + padding, contentRect.top + padding,
			(std::max)(contentRect.left + padding, contentRect.right - padding),
			(std::max)(contentRect.top + padding, contentRect.bottom - padding));
		const float available = (std::max)(1.0f, inner.right - inner.left);
		// R62：交叉轴（高）也要能被 width/height 显式指定，所以带一个 Slot。
		struct Slot {
			const Child* child = nullptr;
			float height = 0.0f;      // >0 且 heightExact = 用固定高；否则撑满 inner
			bool heightExact = false;
			bool heightIntrinsic = false;   // 未写高：height 待定，按子树内容测量
		};
		std::vector<Slot> slots;
		std::vector<facade::FlexItem> flex;
		slots.reserve(owner.children_.size());
		flex.reserve(owner.children_.size());
		// 横向可滚动时"剩余宽度"不存在（宽度由内容决定），不做弹性推断。
		const bool mainAxisScrolls = OverflowScrolls(owner.overflowXValue_);
		owner.SplitAnchoredChildren();
		for (const Child& child : owner.children_) {
			if (!owner.ChildVisible(child) || child.anchored) {
				continue;
			}
			Slot slot;
			slot.child = &child;
			facade::FlexItem item;
			bool mainExact = false;
			if (child.facade) {
				item.grow = child.facade->Stretch();
				item.minExtent = child.facade->MinWidth();
				item.maxExtent = child.facade->MaxWidth();
				// R62：主轴（宽）——数字 > Inherit > Auto > 内容宽；显式数字不被 stretch 覆盖。
				const Size widthSpec = child.facade->WidthSpec();
				const Size heightSpec = child.facade->HeightSpec();
				if (const float fixedWidth = child.facade->FixedWidthOrZero(); fixedWidth > 0.0f) {
					item.grow = 0.0f;
					item.minExtent = 0.0f;
					item.maxExtent = 0.0f;
					item.natural = fixedWidth;
					mainExact = true;
				}
				else if (widthSpec.IsInherit()) {
					item.grow = 0.0f;
					item.natural = (std::max)(1.0f, contentRect.right - contentRect.left);
					mainExact = true;
				}
				else if (widthSpec.IsAuto()) {
					// Auto = 撑满父级可用内宽，等价于 stretch=1（多子项时按权重分）。
					item.grow = 1.0f;
				}
				// R62：交叉轴（高）——固定高/继承父高用数值；显式 `Auto` 才撑满行高；
				// **未写**则保持自身固有高（兄弟姐妹再高也不把按钮拉长）。
				if (const float fixedHeight = child.facade->FixedHeightOrZero(); fixedHeight > 0.0f) {
					slot.height = fixedHeight;
					slot.heightExact = true;
				}
				else if (heightSpec.IsInherit()) {
					slot.height = (std::max)(1.0f, contentRect.bottom - contentRect.top);
					slot.heightExact = true;
				}
				else if (!heightSpec.IsAuto()) {
					// 未写高：按自身内容排；测量为 0（Spacer/纯装饰）时才退回撑满行高。
					slot.height = 0.0f;
					slot.heightExact = true;
					slot.heightIntrinsic = true;
				}
			}
			else if (child.container) {
				item.grow = child.container->Stretch();
				item.minExtent = child.container->MinWidth();
				item.maxExtent = child.container->MaxWidth();
				item.inferGrow = !mainAxisScrolls && item.grow <= 0.0f
					&& child.container->ExplicitWidth() <= 0.0f;
			}
			if (item.grow <= 0.0f && !item.inferGrow && !mainExact) {
				float natural = (std::max)(0.0f, owner.ChildMeasureWidth(child));
				// 8b：preferredWidth 未显式设置、也不参与 stretch 时，用内容实际宽度
				// （文本排版后的宽度）；显式 preferredWidth 永远优先。
				if (natural <= 0.0f && child.facade) {
					natural = (std::max)(0.0f, child.facade->ContentWidth(available));
				}
				item.natural = natural;
			}
			slots.push_back(slot);
			flex.push_back(item);
		}
		facade::DistributeFlexMainAxis(flex, available, owner.row_.gap);
		float used = 0.0f;
		for (std::size_t index = 0; index < flex.size(); ++index) {
			used += flex[index].extent;
		}
		if (flex.size() > 1) {
			used += owner.row_.gap * static_cast<float>(flex.size() - 1);
		}
		// 横向滚动：这里按 scrollX 平移；自然内容宽 = 子项宽度和（含 gap/padding）。
		owner.contentWidth_ = (std::max)(inner.right - inner.left, used) + padding * 2.0f;
		float x = inner.left - scrollX;
		for (std::size_t index = 0; index < flex.size(); ++index) {
			const float width = flex[index].extent;
			float height = inner.bottom - inner.top;
			if (slots[index].heightExact) {
				height = slots[index].height;
			}
			if (slots[index].heightIntrinsic) {
				// 未写高：用自身固有高（此时宽度已定，文本会按宽折行）；纯占位（Spacer）
				// 没有固有高，保持撑满行高。
				const float intrinsic = owner.ChildMeasureHeight(*slots[index].child, width);
				height = intrinsic > 0.0f ? intrinsic : (inner.bottom - inner.top);
			}
			const float bottom = inner.top + height;
			const D2D1_RECT_F childRect = D2D1::RectF(x, inner.top, x + width, bottom);
			owner.ArrangeChild(*slots[index].child, childRect);
			x += width + owner.row_.gap;
		}
		owner.SolveAnchoredChildren(contentRect);
		return (inner.bottom - inner.top) + padding * 2.0f;
	}

	inline float ScrollLayout::Arrange(Container& owner, const D2D1_RECT_F& rect, float scrollX, float scrollY) {
		(void)scrollX;
		(void)scrollY;
		if (owner.scrollRaw_ == nullptr) {
			return 0.0f;
		}
		// 与 0cb699c 的 ScrollArea/VerticalStackLayout 同口径：内容区先按
		// ScrollArea 的 2px 裁剪 + VerticalStackLayout padding 合计（调用方给 26），
		// 内容溢出时右侧再让出 18px 滚动条槽（终稿 §九-3：ScrollView 历史口径保留）。
		constexpr float kScrollbarGutter = 18.0f;
		const float padX = owner.scroll_.paddingX >= 0.0f ? owner.scroll_.paddingX : owner.scroll_.padding;
		const float padY = owner.scroll_.paddingY >= 0.0f ? owner.scroll_.paddingY : owner.scroll_.padding;
		owner.scrollRaw_->SetLayoutManagedBounds(rect);
		const float available = (std::max)(1.0f, (rect.right - rect.left) - padX * 2.0f);
		const float viewportHeight = (std::max)(1.0f, (rect.bottom - rect.top) - padY * 2.0f);
		std::vector<const Container::Child*> visible;
		visible.reserve(owner.children_.size());
		owner.SplitAnchoredChildren();
		for (const Container::Child& child : owner.children_) {
			if (owner.ChildVisible(child) && !child.anchored) {
				visible.push_back(&child);
			}
		}
		auto measure = [&](float width) {
			float content = padY * 2.0f;
			bool first = true;
			for (const Container::Child* child : visible) {
				if (!first) {
					content += owner.scroll_.gap;
				}
				first = false;
				content += (std::max)(1.0f, owner.ChildMeasureHeight(*child, width));
			}
			return content;
		};
		float width = (std::max)(1.0f, available - kScrollbarGutter);
		float contentHeight = measure(width);
		if (contentHeight <= viewportHeight) {
			width = available;
			contentHeight = measure(width);
		}
		const float left = rect.left + padX;
		const float right = left + width;
		// 先发布内容高度（滚动条/上限都读它），再按当前 offset 夹一次。
		owner.scrollRaw_->contentHeight = contentHeight;
		owner.scrollRaw_->ApplyScrollOffset(owner.scrollRaw_->ScrollOffset());
		const float offset = owner.scrollRaw_->ScrollOffset();
		float y = rect.top + padY - offset;
		for (const Container::Child* child : visible) {
			const float height = (std::max)(1.0f, owner.ChildMeasureHeight(*child, width));
			// 与 Column 一致：显式 preferredWidth 的项不拉满整行（基线 Reset 按钮等），
			// 再按 ui::Align 决定左/中/右落点。
			const float availableInner = (std::max)(1.0f, right - left);
			float childWidth = availableInner;
			Align childAlign = Align::Stretch;
			if (child->facade) {
				childAlign = child->facade->align;
				if (child->facade->Stretch() <= 0.0f && child->facade->PreferredWidth() > 0.0f) {
					childWidth = (std::min)(availableInner, child->facade->PreferredWidth());
				}
			}
			else if (child->container && child->container->Stretch() <= 0.0f && child->container->ExplicitWidth() > 0.0f) {
				childWidth = (std::min)(availableInner, child->container->ExplicitWidth());
			}
			else if (child->raw) {
				const D2D1_RECT_F rawBounds = child->raw->Bounds();
				switch (child->raw->HorizontalLayoutAlign()) {
				case fusion::ui::LayoutHorizontalAlign::Left: childAlign = Align::Left; break;
				case fusion::ui::LayoutHorizontalAlign::Center: childAlign = Align::Center; break;
				case fusion::ui::LayoutHorizontalAlign::Right: childAlign = Align::Right; break;
				default: childAlign = Align::Stretch; break;
				}
				if (childAlign != Align::Stretch) {
					childWidth = (std::min)(availableInner, (std::max)(1.0f, rawBounds.right - rawBounds.left));
				}
			}
			float childLeft = left;
			if (childAlign == Align::Center) {
				childLeft = left + (availableInner - childWidth) * 0.5f;
			}
			else if (childAlign == Align::Right) {
				childLeft = right - childWidth;
			}
			const D2D1_RECT_F childRect = D2D1::RectF(childLeft, y, childLeft + childWidth, y + height);
			owner.ArrangeChild(*child, childRect);
			y += height + owner.scroll_.gap;
		}
		owner.contentWidth_ = rect.right - rect.left;
		owner.lastScrollOffset_ = offset;
		owner.SolveAnchoredChildren(rect);
		return contentHeight;
	}

	inline float OverlayLayout::Arrange(Container& owner, const D2D1_RECT_F& rect, float scrollX, float scrollY) {
		(void)scrollX;
		(void)scrollY;
		// 普通控件是 z=2、滚动容器是 z=1；Overlay 必须压在所有常规内容之上。
		int z = 3;
		float contentHeight = 0.0f;
		owner.SplitAnchoredChildren();
		for (const Container::Child& child : owner.children_) {
			if (!owner.ChildVisible(child) || child.anchored) {
				continue;
			}
			if (child.facade) {
				auto* component = child.facade->Component();
				if (!component) {
					continue;
				}
				D2D1_RECT_F childRect = child.facade->HasExplicitBounds() ? child.facade->ExplicitBounds() : rect;
				if (!child.facade->HasExplicitBounds()) {
					// R62：Overlay 子项没写 bounds 时也能用 width/height 定尺寸
					// （左上角保持容器原点，其余由 size 决定）。
					const float fixedWidth = child.facade->FixedWidthOrZero();
					const float fixedHeight = child.facade->FixedHeightOrZero();
					if (fixedWidth > 0.0f) {
						childRect.right = childRect.left + fixedWidth;
					}
					if (fixedHeight > 0.0f) {
						childRect.bottom = childRect.top + fixedHeight;
					}
				}
				owner.PlaceChild(child, childRect);
				if (child.facade->popupLane) {
					if (component->ZIndex() != 2000) {
						component->zIndex = 2000;   // R36：弹层最高
					}
				}
				else if (component->PopupOrder() == 0) {
					if (component->ZIndex() != z) {
						component->zIndex = z;
					}
					++z;
				}
				contentHeight = (std::max)(contentHeight, childRect.bottom - rect.top);
			}
			else if (child.raw) {
				const D2D1_RECT_F childRect = child.raw->Bounds();
				owner.PlaceChild(child, childRect);
				contentHeight = (std::max)(contentHeight, childRect.bottom - rect.top);
			}
			else if (child.container) {
				contentHeight = (std::max)(contentHeight, child.container->ArrangeInternal(rect));
			}
		}
		float maxRight = rect.right;
	for (const Container::Child& child : owner.children_) {
		const auto* component = owner.ChildComponent(child);
		if (component != nullptr && component->Visible()) {
			maxRight = (std::max)(maxRight, component->Bounds().right);
		}
	}
	owner.contentWidth_ = maxRight - rect.left;
	owner.SolveAnchoredChildren(rect);
	return contentHeight;
	}

	inline void Container::CreateScrollComponent(const facade::WidgetContext& context) {
		if (!IsScrollContainer() || scrollArea_) {
			return;
		}
		D2D1_COLOR_F accentSoft = context.tokens.primary;
		accentSoft.a = 0.14f;
		scrollArea_ = std::make_unique<fusion::ui::detail::ScrollSurface>(
			context.tokens.card, context.tokens.border,
			context.tokens.primary, accentSoft);
		scrollRaw_ = scrollArea_.get();
		scrollArea_->bounds = D2D1::RectF(0.0f, 0.0f, 1.0f, 1.0f);
		if (OverflowScrolls(overflowXValue_)) {
			horizontalAdapter_ = std::make_unique<HorizontalAdapter>(*this);
			scrollArea_->BindHorizontal(horizontalAdapter_.get());
		}
	}

	inline fusion::ui::UIComponent* Container::Component() const {
		return scrollArea_ ? static_cast<fusion::ui::UIComponent*>(scrollArea_.get())
			: static_cast<fusion::ui::UIComponent*>(scrollRaw_);
	}

	inline std::unique_ptr<fusion::ui::UIComponent> Container::ReleaseComponent() {
		scrollRaw_ = scrollArea_.get();
		return std::move(scrollArea_);
	}

	inline float Container::ScrollOffset() const {
		return scrollRaw_ ? scrollRaw_->ScrollOffset() : 0.0f;
	}

	inline float Container::MaxScrollY() const {
		return scrollRaw_ ? scrollRaw_->MaxScrollOffset() : 0.0f;
	}

	inline float Container::ContentHeight() const {
		return scrollRaw_ ? scrollRaw_->contentHeight.Get() : 0.0f;
	}

	// ==================================================================
	// Flow / Grid / Free 三种策略（契约 §3.2 / §3.3 / §2.1）
	// ==================================================================

	inline float FlowLayout::Arrange(Container& owner, const D2D1_RECT_F& contentRect, float scrollX, float scrollY) {
		(void)scrollX;
		using Child = Container::Child;
		const Flow spec = owner.flow_;
		const float padding = spec.padding;
		const D2D1_RECT_F inner = D2D1::RectF(
			contentRect.left + padding, contentRect.top + padding,
			(std::max)(contentRect.left + padding, contentRect.right - padding),
			(std::max)(contentRect.top + padding, contentRect.bottom - padding));
		const float available = (std::max)(1.0f, inner.right - inner.left);
		owner.SplitAnchoredChildren();

		struct Item {
			const Child* child = nullptr;
			float width = 0.0f;
			float height = 0.0f;
			bool heightExact = false;
		};
		std::vector<Item> items;
		items.reserve(owner.children_.size());
		for (const Child& child : owner.children_) {
			if (!owner.ChildVisible(child) || child.anchored) {
				continue;
			}
			Item item;
			item.child = &child;
			if (child.facade) {
				const float fixedWidth = child.facade->FixedWidthOrZero();
				const float fixedHeight = child.facade->FixedHeightOrZero();
				const D2D1_SIZE_F hint = child.facade->ContentSize(available);
				item.width = fixedWidth > 0.0f ? fixedWidth
					: (child.facade->PreferredWidth() > 0.0f
						? child.facade->PreferredWidth()
						: (hint.width > 0.0f ? hint.width : 0.0f));
				if (item.width <= 0.0f) {
					item.width = (std::min)(available, 64.0f);
				}
				item.width = (std::min)(item.width, available);
				item.height = fixedHeight > 0.0f ? fixedHeight : child.facade->PreferredHeight(item.width);
				item.heightExact = fixedHeight > 0.0f;
			}
			else if (child.container) {
				item.width = (std::min)((std::max)(1.0f, child.container->PreferredWidth()), available);
				item.height = child.container->PreferredHeight(item.width);
			}
			else if (child.raw) {
				const D2D1_RECT_F rawBounds = child.raw->Bounds();
				item.width = (std::min)(available, (std::max)(1.0f, rawBounds.right - rawBounds.left));
				item.height = child.rawHeight > 0.0f ? child.rawHeight
					: (std::max)(1.0f, rawBounds.bottom - rawBounds.top);
			}
			items.push_back(item);
		}

		// ---- 折行：按**实际可用宽度**算行（Measure 的理想高度在这里被覆盖）----
		struct Line {
			std::size_t first = 0;
			std::size_t count = 0;
			float width = 0.0f;
			float height = 0.0f;
		};
		std::vector<Line> lines;
		{
			std::size_t index = 0;
			while (index < items.size()) {
				Line line;
				line.first = index;
				float x = 0.0f;
				while (index + line.count < items.size()) {
					const Item& item = items[index + line.count];
					const float advance = (line.count == 0 ? 0.0f : spec.gapX) + item.width;
					if (line.count > 0 && x + advance > available + 0.01f) {
						break;
					}
					x += advance;
					line.height = (std::max)(line.height, item.height);
					++line.count;
				}
				if (line.count == 0) {
					line.count = 1;
					line.width = items[index].width;
					line.height = items[index].height;
				}
				else {
					line.width = x;
				}
				lines.push_back(line);
				index += line.count;
			}
		}

		const Align mainAlign = NormalizeAlign(spec.mainAlign);
		const Align crossAlign = NormalizeAlign(spec.crossAlign);
		float y = inner.top - scrollY;
		float maxRight = inner.left;
		for (const Line& line : lines) {
			float startX = inner.left;
			if (mainAlign == Align::Center) {
				startX += (available - line.width) * 0.5f;
			}
			else if (mainAlign == Align::Right) {
				startX += available - line.width;
			}
			float x = startX;
			for (std::size_t k = 0; k < line.count; ++k) {
				const Item& item = items[line.first + k];
				float top = y;
				float height = item.height;
				if (!item.heightExact) {
					if (crossAlign == Align::Center) {
						top = y + (line.height - height) * 0.5f;
					}
					else if (crossAlign == Align::Right) {
						top = y + line.height - height;
					}
					else if (crossAlign == Align::Stretch) {
						height = line.height;
					}
				}
				owner.ArrangeChild(*item.child, D2D1::RectF(x, top, x + item.width, top + height));
				maxRight = (std::max)(maxRight, x + item.width);
				x += item.width + spec.gapX;
			}
			y += line.height + spec.gapY;
		}
		const float usedHeight = lines.empty() ? 0.0f : (y - spec.gapY - inner.top);
		owner.contentWidth_ = (std::max)(inner.right - inner.left, maxRight - inner.left) + padding * 2.0f;
		owner.SolveAnchoredChildren(contentRect);
		return usedHeight + padding * 2.0f;
	}

	// ---- Grid（契约 §3.3）----
	namespace facade {
		// 一条轴上的轨道解算结果。
		struct GridAxis {
			std::vector<float> sizes;   // 每条轨道的最终尺寸
			std::vector<float> lines;   // 网格线坐标（size + 1 个）
		};
	} // namespace facade

	inline float GridLayout::Arrange(Container& owner, const D2D1_RECT_F& contentRect, float scrollX, float scrollY) {
		(void)scrollX;
		using Child = Container::Child;
		const Grid spec = owner.grid_;
		const float padding = spec.padding;
		const D2D1_RECT_F inner = D2D1::RectF(
			contentRect.left + padding, contentRect.top + padding,
			(std::max)(contentRect.left + padding, contentRect.right - padding),
			(std::max)(contentRect.top + padding, contentRect.bottom - padding));
		const float availableWidth = (std::max)(1.0f, inner.right - inner.left);
		const float availableHeight = (std::max)(0.0f, inner.bottom - inner.top);
		// 轨道为空时补隐式轨道（列 Fr(1)、行 Auto），否则下面会索引空的 spec.columns/rows。
		const std::vector<GridTrack> columnTracks = facade::NormalizeGridTracks(spec.columns, GridTrack::Fr(1.0f));
		const std::vector<GridTrack> rowTracks = facade::NormalizeGridTracks(spec.rows, GridTrack::Auto());
		const int columnCount = static_cast<int>(columnTracks.size());
		const int rowCount = static_cast<int>(rowTracks.size());
		owner.SplitAnchoredChildren();

		struct Cell {
			const Child* child = nullptr;
			int columnStart = 1;
			int columnEnd = 2;
			int rowStart = 1;
			int rowEnd = 2;
			float naturalWidth = 0.0f;
			float naturalHeight = 0.0f;
			bool explicitColumn = false;
			bool explicitRow = false;
		};
		std::vector<Cell> cells;
		cells.reserve(owner.children_.size());
		for (const Child& child : owner.children_) {
			if (!owner.ChildVisible(child) || child.anchored) {
				continue;
			}
			Cell cell;
			cell.child = &child;
			if (child.facade) {
				const float fixedWidth = child.facade->FixedWidthOrZero();
				const float fixedHeight = child.facade->FixedHeightOrZero();
				const D2D1_SIZE_F hint = child.facade->ContentSize(availableWidth);
				cell.naturalWidth = fixedWidth > 0.0f ? fixedWidth
					: (child.facade->PreferredWidth() > 0.0f ? child.facade->PreferredWidth() : hint.width);
				cell.naturalHeight = fixedHeight > 0.0f ? fixedHeight : child.facade->PreferredHeight(cell.naturalWidth);
				const GridSpan column = child.facade->gridColumn;
				const GridSpan row = child.facade->gridRow;
				if (!column.IsAuto()) {
					cell.columnStart = (std::clamp)(column.start, 1, columnCount);
					cell.columnEnd = (std::clamp)(column.end > column.start ? column.end : column.start + 1,
						cell.columnStart + 1, columnCount + 1);
					cell.explicitColumn = true;
				}
				if (!row.IsAuto()) {
					cell.rowStart = (std::clamp)(row.start, 1, rowCount);
					cell.rowEnd = (std::clamp)(row.end > row.start ? row.end : row.start + 1,
						cell.rowStart + 1, rowCount + 1);
					cell.explicitRow = true;
				}
			}
			else if (child.container) {
				cell.naturalWidth = child.container->PreferredWidth();
				cell.naturalHeight = child.container->PreferredHeight(cell.naturalWidth);
				const GridSpan column = child.container->gridColumn;
				const GridSpan row = child.container->gridRow;
				if (!column.IsAuto()) {
					cell.columnStart = (std::clamp)(column.start, 1, columnCount);
					cell.columnEnd = (std::clamp)(column.end > column.start ? column.end : column.start + 1,
						cell.columnStart + 1, columnCount + 1);
					cell.explicitColumn = true;
				}
				if (!row.IsAuto()) {
					cell.rowStart = (std::clamp)(row.start, 1, rowCount);
					cell.rowEnd = (std::clamp)(row.end > row.start ? row.end : row.start + 1,
						cell.rowStart + 1, rowCount + 1);
					cell.explicitRow = true;
				}
			}
			else if (child.raw) {
				const D2D1_RECT_F rawBounds = child.raw->Bounds();
				cell.naturalWidth = (std::max)(1.0f, rawBounds.right - rawBounds.left);
				cell.naturalHeight = (std::max)(1.0f, rawBounds.bottom - rawBounds.top);
			}
			cells.push_back(cell);
		}

		// ---- 自动排布（契约 §3.3.2）：显式项先占位，其余按 Add 顺序填第一个空位 ----
		// 与 Measure 共用 facade::ResolveGridPlacements：v7 的 "vector subscript out of range"
		// 就是这里和测量各写一套、测量那套游标不回绕造成的（详见该函数注释）。
		std::vector<GridSpan> columnSpans;
		std::vector<GridSpan> rowSpans;
		columnSpans.reserve(cells.size());
		rowSpans.reserve(cells.size());
		for (const Cell& cell : cells) {
			columnSpans.push_back(cell.explicitColumn ? GridSpan(cell.columnStart, cell.columnEnd) : GridSpan{});
			rowSpans.push_back(cell.explicitRow ? GridSpan(cell.rowStart, cell.rowEnd) : GridSpan{});
		}
		const std::vector<facade::GridPlacement> placements =
			facade::ResolveGridPlacements(columnSpans, rowSpans, columnCount, rowCount);
		for (std::size_t index = 0; index < cells.size(); ++index) {
			cells[index].columnStart = placements[index].columnStart;
			cells[index].columnEnd = placements[index].columnEnd;
			cells[index].rowStart = placements[index].rowStart;
			cells[index].rowEnd = placements[index].rowEnd;
		}

		// ---- 阶段一：Fixed 与内容轨道 ----
		std::vector<float> columnSizes(static_cast<std::size_t>(columnCount), 0.0f);
		std::vector<float> rowSizes(static_cast<std::size_t>(rowCount), 0.0f);
		for (int index = 0; index < columnCount; ++index) {
			const GridTrack& track = columnTracks[static_cast<std::size_t>(index)];
			if (track.kind == GridTrack::Kind::Fixed) {
				columnSizes[static_cast<std::size_t>(index)] = (std::max)(0.0f, track.value);
			}
		}
		for (int index = 0; index < rowCount; ++index) {
			const GridTrack& track = rowTracks[static_cast<std::size_t>(index)];
			if (track.kind == GridTrack::Kind::Fixed) {
				rowSizes[static_cast<std::size_t>(index)] = (std::max)(0.0f, track.value);
			}
		}
		// 内容轨道：子项按占用的轨道等分计入（跨轨道规则，写死在 docs/LAYOUT_V7.md §5）。
		for (const Cell& cell : cells) {
			const float columnShare = cell.naturalWidth / static_cast<float>(cell.columnEnd - cell.columnStart);
			for (int column = cell.columnStart; column < cell.columnEnd; ++column) {
				const GridTrack& track = columnTracks[static_cast<std::size_t>(column - 1)];
				if (!track.IsContentTrack()) {
					continue;
				}
				float& target = columnSizes[static_cast<std::size_t>(column - 1)];
				target = (std::max)(target, columnShare);
			}
			const float rowShare = cell.naturalHeight / static_cast<float>(cell.rowEnd - cell.rowStart);
			for (int row = cell.rowStart; row < cell.rowEnd; ++row) {
				const GridTrack& track = rowTracks[static_cast<std::size_t>(row - 1)];
				if (!track.IsContentTrack()) {
					continue;
				}
				float& target = rowSizes[static_cast<std::size_t>(row - 1)];
				target = (std::max)(target, rowShare);
			}
		}

		// ---- 阶段二：Fr 分配 ----
		const auto distributeFr = [](const std::vector<GridTrack>& tracks, std::vector<float>& sizes,
			float available, float gap, const char* axis) {
			float used = 0.0f;
			float frTotal = 0.0f;
			for (std::size_t index = 0; index < tracks.size(); ++index) {
				if (tracks[index].kind == GridTrack::Kind::Fr) {
					frTotal += (std::max)(0.0f, tracks[index].value);
				}
				else {
					used += sizes[index];
				}
			}
			const float gapTotal = tracks.size() > 1
				? gap * static_cast<float>(tracks.size() - 1)
				: 0.0f;
			const float remaining = available - used - gapTotal;
			if (remaining < 0.0f && frTotal > 0.0f) {
				static std::atomic<bool> warned{ false };
				if (!warned.exchange(true, std::memory_order_acq_rel)) {
					if (std::ostream* stream = facade::LayoutTraceStream()) {
						utils::console(*stream, "[grid] Fr 轨道剩余空间为负（axis={}, remaining={:.1f}）：按 0 处理\n",
							axis, remaining);
					}
				}
			}
			for (std::size_t index = 0; index < tracks.size(); ++index) {
				if (tracks[index].kind != GridTrack::Kind::Fr) {
					continue;
				}
				const float share = (frTotal > 0.0f && remaining > 0.0f)
					? remaining * (std::max)(0.0f, tracks[index].value) / frTotal
					: 0.0f;
				sizes[index] = (std::max)(0.0f, share);
			}
		};
		distributeFr(columnTracks, columnSizes, availableWidth, spec.gapX, "column");
		distributeFr(rowTracks, rowSizes, availableHeight, spec.gapY, "row");

		// ---- 网格线坐标 + 放置 ----
		const auto buildLines = [](const std::vector<float>& sizes, float origin, float gap) {
			std::vector<float> lines(sizes.size() + 1, origin);
			for (std::size_t index = 0; index < sizes.size(); ++index) {
				lines[index + 1] = lines[index] + sizes[index] + (index + 1 < sizes.size() ? gap : 0.0f);
			}
			return lines;
		};
		const std::vector<float> columnLines = buildLines(columnSizes, inner.left, spec.gapX);
		const std::vector<float> rowLines = buildLines(rowSizes, inner.top - scrollY, spec.gapY);
		for (const Cell& cell : cells) {
			const float left = columnLines[static_cast<std::size_t>(cell.columnStart - 1)];
			const float right = columnLines[static_cast<std::size_t>(cell.columnEnd - 1)];
			const float top = rowLines[static_cast<std::size_t>(cell.rowStart - 1)];
			const float bottom = rowLines[static_cast<std::size_t>(cell.rowEnd - 1)];
			owner.ArrangeChild(*cell.child, D2D1::RectF(left, top, (std::max)(left, right), (std::max)(top, bottom)));
		}
		owner.contentWidth_ = inner.right - inner.left;
		owner.SolveAnchoredChildren(contentRect);
		if (columnLines.empty() || rowLines.empty()) {
			return padding * 2.0f;
		}
		return (rowLines.back() - (inner.top - scrollY)) + padding * 2.0f;
	}

	// ---- Free（契约 §2.1：自由定位容器）----
	inline float FreeLayout::Arrange(Container& owner, const D2D1_RECT_F& contentRect, float scrollX, float scrollY) {
		(void)scrollX;
		(void)scrollY;
		using Child = Container::Child;
		const float padding = owner.column_.padding;
		const float gap = owner.column_.gap;
		const D2D1_RECT_F inner = D2D1::RectF(
			contentRect.left + padding, contentRect.top + padding,
			(std::max)(contentRect.left + padding, contentRect.right - padding),
			(std::max)(contentRect.top + padding, contentRect.bottom - padding));
		const float available = (std::max)(1.0f, inner.right - inner.left);
		owner.SplitAnchoredChildren();

		// 没写 anchors 的子节点：按流式堆叠（可见、可点），并在 Debug 下提示一次。
		float y = inner.top;
		std::size_t flowCount = 0;
		for (const Child& child : owner.children_) {
			if (!owner.ChildVisible(child) || child.anchored) {
				continue;
			}
			if (child.facade != nullptr && !child.facade->HasExplicitBounds()) {
				static std::atomic<bool> warned{ false };
				if (!warned.exchange(true, std::memory_order_acq_rel)) {
					if (std::ostream* stream = facade::LayoutTraceStream()) {
						utils::console(*stream,
							"[layout] 自由定位容器里的子节点既没有 anchors 也没有显式 bounds：按流式堆叠（Debug 提示一次）\n");
					}
				}
			}
			const float width = child.facade
				? (child.facade->FixedWidthOrZero() > 0.0f ? child.facade->FixedWidthOrZero() : available)
				: available;
			const float height = (std::max)(1.0f, owner.ChildMeasureHeight(child, width));
			owner.ArrangeChild(child, D2D1::RectF(inner.left, y, inner.left + width, y + height));
			y += height + (flowCount == 0 ? 0.0f : gap);
			++flowCount;
		}
		owner.contentWidth_ = inner.right - inner.left;
		owner.SolveAnchoredChildren(contentRect);
		return (std::max)(0.0f, y - inner.top) + padding * 2.0f;
	}

	// 容器锚点集合的懒分配（声明在 core/anchors.hpp，避免布局头依赖完整类型）。
	inline anchors::Set& anchors::EnsureContainerSet(anchors::Set*& slot, const void* owner) {
		if (slot == nullptr) {
			slot = new anchors::Set();
			slot->AttachOwner(const_cast<void*>(owner), true);
		}
		return *slot;
	}

	inline void anchors::ReleaseContainerSet(anchors::Set*& slot) {
		delete slot;
		slot = nullptr;
	}

	// ==================================================================
	// 锚点依赖图 + 拓扑排序 + 环检测（契约 §3.4）
	// ==================================================================
	//
	// 边来自**注册阶段已展开的绑定**（fill → 4 条、centerIn → 2 条），求解期只读不展开。
	// Kahn 拓扑排序 O(V+E)：一次线性扫描出队，禁止"while 扫边到无变化"。
	// 环 = 出队结束后仍有剩余节点；环路径沿剩余边还原，供 Debug 报错。
	namespace facade {

		struct AnchorSolveGraph {
			std::vector<WidgetFacade*> vertices;
			std::vector<std::vector<int>> out;      // out[i] = 依赖 i 的节点（i → dependent）
			std::vector<int> indegree;
			std::vector<int> order;                 // 拓扑序（被依赖者先）
			bool hasCycle = false;
			std::vector<WidgetFacade*> cycleNodes;
			std::string cyclePath;                  // `A → B → C → A`
		};

		inline std::string AnchorNodeName(std::size_t index) {
			return std::string(1, static_cast<char>('A' + (index % 26)));
		}

		inline AnchorSolveGraph BuildAnchorSolveGraph(const std::vector<WidgetFacade*>& dependents) {
			AnchorSolveGraph graph;
			std::unordered_map<const void*, int> index;
			const auto touch = [&](WidgetFacade* node) {
				const auto it = index.find(node);
				if (it != index.end()) {
					return it->second;
				}
				const int id = static_cast<int>(graph.vertices.size());
				index.emplace(node, id);
				graph.vertices.push_back(node);
				graph.out.emplace_back();
				graph.indegree.push_back(0);
				return id;
			};
			for (WidgetFacade* dependent : dependents) {
				if (dependent == nullptr) {
					continue;
				}
				const int to = touch(dependent);
				const anchors::Set& set = dependent->anchors;
				const anchors::AnchorBinding* bindings[7] = { &set.Left(), &set.Right(), &set.Top(),
					&set.Bottom(), &set.HCenter(), &set.VCenter(), &set.Baseline() };
				for (const anchors::AnchorBinding* binding : bindings) {
					if (!binding->bound) {
						continue;
					}
					// 父哨兵在本轮解析成 owner 的父节点（延迟解析，契约 §2.6 末条）。
					WidgetFacade* source = binding->parentTarget ? dependent->ParentFacade() : binding->facade;
					if (source == nullptr) {
						// 目标是容器或父帧：容器不是依赖者，不参与拓扑。
						continue;
					}
					const int from = touch(source);
					graph.out[static_cast<std::size_t>(from)].push_back(to);
					++graph.indegree[static_cast<std::size_t>(to)];
				}
			}
			std::vector<int> queue;
			queue.reserve(graph.vertices.size());
			for (std::size_t i = 0; i < graph.vertices.size(); ++i) {
				if (graph.indegree[i] == 0) {
					queue.push_back(static_cast<int>(i));
				}
			}
			for (std::size_t head = 0; head < queue.size(); ++head) {
				const int node = queue[head];
				graph.order.push_back(node);
				for (const int next : graph.out[static_cast<std::size_t>(node)]) {
					if (--graph.indegree[static_cast<std::size_t>(next)] == 0) {
						queue.push_back(next);
					}
				}
			}
			if (graph.order.size() < graph.vertices.size()) {
				graph.hasCycle = true;
				for (std::size_t i = 0; i < graph.vertices.size(); ++i) {
					if (graph.indegree[i] > 0) {
						graph.cycleNodes.push_back(graph.vertices[i]);
					}
				}
				// 环路径：沿"仍在环内"的出边走，直到回到起点。
				WidgetFacade* start = graph.cycleNodes.front();
				std::vector<WidgetFacade*> path{ start };
				WidgetFacade* current = start;
				for (std::size_t guard = 0; guard < graph.cycleNodes.size() + 1; ++guard) {
					WidgetFacade* nextNode = nullptr;
					for (const int candidate : graph.out[static_cast<std::size_t>(index[current])]) {
						if (graph.indegree[static_cast<std::size_t>(candidate)] > 0) {
							nextNode = graph.vertices[static_cast<std::size_t>(candidate)];
							break;
						}
					}
					if (nextNode == nullptr || nextNode == start) {
						break;
					}
					path.push_back(nextNode);
					current = nextNode;
				}
				graph.cyclePath.clear();
				for (std::size_t i = 0; i < path.size(); ++i) {
					if (i > 0) {
						graph.cyclePath += " -> ";
					}
					graph.cyclePath += AnchorNodeName(static_cast<std::size_t>(index[path[i]]));
				}
				graph.cyclePath += " -> " + AnchorNodeName(static_cast<std::size_t>(index[start]));
			}
			return graph;
		}

	} // namespace facade

	inline std::vector<const Container::Child*> Container::SplitAnchoredChildren() {
		std::vector<const Child*> anchored;
		for (Child& child : children_) {
			child.anchored = child.facade != nullptr && child.facade->HasAnyAnchor();
			if (child.anchored) {
				anchored.push_back(&child);
			}
		}
		return anchored;
	}

	inline void Container::SolveAnchoredChildren(const D2D1_RECT_F& frame) {
		std::vector<WidgetFacade*> dependents;
		std::unordered_map<WidgetFacade*, const Child*> byFacade;
		for (const Child& child : children_) {
			if (child.facade != nullptr && ChildVisible(child) && child.facade->HasAnyAnchor()) {
				dependents.push_back(child.facade);
				byFacade.emplace(child.facade, &child);
			}
		}
		if (dependents.empty()) {
			return;
		}

		facade::AnchorSolveGraph graph = facade::BuildAnchorSolveGraph(dependents);

		// Release 语义（契约 §3.4.4）：环内节点强制 unset，降级为流式；本轮先堆叠摆放。
		if (graph.hasCycle) {
			static std::atomic<bool> warned{ false };
			if (!warned.exchange(true, std::memory_order_acq_rel)) {
				if (std::ostream* stream = facade::LayoutTraceStream()) {
					utils::console(*stream, "[anchors] 检测到环（{}）：环内节点降级为流式布局\n", graph.cyclePath);
				}
			}
			for (WidgetFacade* node : graph.cycleNodes) {
				node->anchors.ClearAll();
			}
		}

		const auto frameOf = [&](WidgetFacade* dependent,
			const anchors::AnchorBinding& binding) -> std::optional<D2D1_RECT_F> {
			if (binding.parentTarget) {
				// 父哨兵延迟解析：owner->parent。根节点没有父 → 用本容器帧（契约 §2.6 末条）。
				if (dependent != nullptr && dependent->ParentFacade() != nullptr
					&& dependent->ParentFacade()->Component() != nullptr) {
					return dependent->ParentFacade()->Component()->Bounds();
				}
				return frame;
			}
			if (binding.facade != nullptr) {
				if (auto* component = binding.facade->Component()) {
					return component->Bounds();
				}
				return std::nullopt;
			}
			if (binding.container != nullptr) {
				return binding.container->Bounds();
			}
			return std::nullopt;
		};

		const auto lineOf = [&](WidgetFacade* dependent,
			const anchors::AnchorBinding& binding) -> std::optional<float> {
			const auto rect = frameOf(dependent, binding);
			if (!rect) {
				return std::nullopt;
			}
			switch (binding.targetLine) {
			case anchors::AnchorLineId::Left:
				return rect->left + binding.offset;
			case anchors::AnchorLineId::Right:
				return rect->right + binding.offset;
			case anchors::AnchorLineId::Top:
				return rect->top + binding.offset;
			case anchors::AnchorLineId::Bottom:
				return rect->bottom + binding.offset;
			case anchors::AnchorLineId::HorizontalCenter:
				return (rect->left + rect->right) * 0.5f + binding.offset;
			case anchors::AnchorLineId::VerticalCenter:
				return (rect->top + rect->bottom) * 0.5f + binding.offset;
			case anchors::AnchorLineId::Baseline: {
				if (binding.facade != nullptr && binding.facade->BaselineOffset() >= 0.0f) {
					return rect->top + binding.facade->BaselineOffset() + binding.offset;
				}
				// 契约 §2.7：非文本目标 → 退化为 bottom + Debug warning。
				static std::atomic<bool> warned{ false };
				if (!warned.exchange(true, std::memory_order_acq_rel)) {
					if (std::ostream* stream = facade::LayoutTraceStream()) {
						utils::console(*stream, "[anchors] baseline 目标是容器/非文本控件：退化为 bottom\n");
					}
				}
				return rect->bottom + binding.offset;
			}
			}
			return std::nullopt;
		};

		std::size_t zOrder = 0;
		for (const int id : graph.order) {
			WidgetFacade* node = graph.vertices[static_cast<std::size_t>(id)];
			if (node == nullptr || !node->HasAnyAnchor()) {
				continue;   // 源节点 / 本轮已降级
			}
			auto* component = node->Component();
			if (component == nullptr) {
				// 目标已销毁：安全跳过并 unset 该边（契约 §3.4.5）。
				node->anchors.ClearAll();
				continue;
			}
			const anchors::Set& set = node->anchors;
			const D2D1_RECT_F current = component->Bounds();
			const float currentWidth = (std::max)(1.0f, current.right - current.left);
			const float currentHeight = (std::max)(1.0f, current.bottom - current.top);
			const D2D1_SIZE_F hint = node->ContentSize(currentWidth);
			const float naturalWidth = node->PreferredWidth() > 0.0f ? node->PreferredWidth()
				: (hint.width > 0.0f ? hint.width : currentWidth);
			const float naturalHeight = node->PreferredHeight(naturalWidth) > 0.0f
				? node->PreferredHeight(naturalWidth)
				: currentHeight;

			float left = current.left;
			float top = current.top;
			float width = node->ClampWidth(naturalWidth);
			float height = node->ClampHeight(naturalHeight);

			// ---- 水平（契约 §3.9 优先级：显式宽度 > 对拉 > 单侧锚定）----
			const float fixedWidth = node->FixedWidthOrZero();
			bool placedX = false;
			if (fixedWidth > 0.0f) {
				width = fixedWidth;
				if (set.Left().bound && set.Right().bound) {
					static std::atomic<bool> warned{ false };
					if (!warned.exchange(true, std::memory_order_acq_rel)) {
						if (std::ostream* stream = facade::LayoutTraceStream()) {
							utils::console(*stream, "[anchors] 显式 width 与 left+right 对拉并存：width 优先\n");
						}
					}
				}
				// 定宽只锁尺寸，单侧锚定 / centerIn 仍然决定位置（契约 §3.9 优先级）。
				if (const auto value = lineOf(node, set.Left())) {
					left = *value;
					placedX = true;
				}
				else if (const auto value = lineOf(node, set.Right())) {
					left = *value - width;
					placedX = true;
				}
				else if (set.HCenter().bound) {
					if (const auto value = lineOf(node, set.HCenter())) {
						left = *value - width * 0.5f;
						placedX = true;
					}
				}
			}
			else if (set.Left().bound && set.Right().bound) {
				const auto l = lineOf(node, set.Left());
				const auto r = lineOf(node, set.Right());
				if (l && r) {
					left = *l;
					width = node->ClampWidth((std::max)(0.0f, *r - *l));
					placedX = true;
				}
			}
			else if (set.HCenter().bound) {
				if (const auto value = lineOf(node, set.HCenter())) {
					left = *value - width * 0.5f;
					placedX = true;
				}
			}
			else if (set.Left().bound) {
				if (const auto value = lineOf(node, set.Left())) {
					left = *value;
					placedX = true;
				}
			}
			else if (set.Right().bound) {
				if (const auto value = lineOf(node, set.Right())) {
					left = *value - width;
					placedX = true;
				}
			}

			// ---- 垂直（含 baseline 特化）----
			const float fixedHeight = node->FixedHeightOrZero();
			bool placedY = false;
			if (fixedHeight > 0.0f) {
				height = fixedHeight;
				if (const auto value = lineOf(node, set.Top())) {
					top = *value;
					placedY = true;
				}
				else if (const auto value = lineOf(node, set.Bottom())) {
					top = *value - height;
					placedY = true;
				}
				else if (set.VCenter().bound) {
					if (const auto value = lineOf(node, set.VCenter())) {
						top = *value - height * 0.5f;
						placedY = true;
					}
				}
				else if (set.Baseline().bound) {
					if (const auto value = lineOf(node, set.Baseline())) {
						const float offset = node->BaselineOffset();
						top = *value - (offset >= 0.0f ? offset : height);
						placedY = true;
					}
				}
			}
			else if (set.Top().bound && set.Bottom().bound) {
				const auto t = lineOf(node, set.Top());
				const auto b = lineOf(node, set.Bottom());
				if (t && b) {
					top = *t;
					height = node->ClampHeight((std::max)(0.0f, *b - *t));
					placedY = true;
				}
			}
			else if (set.VCenter().bound) {
				if (const auto value = lineOf(node, set.VCenter())) {
					top = *value - height * 0.5f;
					placedY = true;
				}
			}
			else if (set.Baseline().bound) {
				if (const auto value = lineOf(node, set.Baseline())) {
					const float offset = node->BaselineOffset();
					top = *value - (offset >= 0.0f ? offset : height);
					placedY = true;
				}
			}
			else if (set.Top().bound) {
				if (const auto value = lineOf(node, set.Top())) {
					top = *value;
					placedY = true;
				}
			}
			else if (set.Bottom().bound) {
				if (const auto value = lineOf(node, set.Bottom())) {
					top = *value - height;
					placedY = true;
				}
			}

			// 未定值不写 NaN / 非法值（契约 §3.4.5）：**逐轴**兜底成当前几何，
			// 合法的那一轴保留（否则一个 NaN 偏移会吞掉另一条正确的锚边）。
			if (!std::isfinite(left) || !std::isfinite(top) || !std::isfinite(width) || !std::isfinite(height)) {
				if (!std::isfinite(left)) {
					left = current.left;
				}
				if (!std::isfinite(top)) {
					top = current.top;
				}
				if (!std::isfinite(width)) {
					width = currentWidth;
				}
				if (!std::isfinite(height)) {
					height = currentHeight;
				}
				static std::atomic<bool> warned{ false };
				if (!warned.exchange(true, std::memory_order_acq_rel)) {
					if (std::ostream* stream = facade::LayoutTraceStream()) {
						utils::console(*stream, "[anchors] 求解结果非法（NaN/Inf）：兜底为当前 bounds\n");
					}
				}
			}
			(void)placedX;
			(void)placedY;

			const auto it = byFacade.find(node);
			if (it != byFacade.end()) {
				PlaceChild(*it->second, D2D1::RectF(left, top, left + width, top + height));
			}
			// 契约 §3.8-4：锚定节点渲染层级高于所有流式节点（同组按 Add 顺序）。
			component->zIndex = 3 + static_cast<int>(zOrder++);
		}

		// 环内降级节点：本轮按堆叠摆放（下一帧它们已经是普通流式子项）。
		float degradeY = frame.top;
		for (WidgetFacade* node : graph.cycleNodes) {
			auto* component = node->Component();
			if (component == nullptr) {
				continue;
			}
			const float width = (std::max)(1.0f, node->PreferredWidth() > 0.0f
				? node->PreferredWidth() : frame.right - frame.left);
			const float height = (std::max)(1.0f, node->PreferredHeight(width));
			PlaceChild(*byFacade[node], D2D1::RectF(frame.left, degradeY, frame.left + width, degradeY + height));
			degradeY += height + 4.0f;
		}
	}

	inline std::vector<std::string> Container::ValidateAnchors() const {
		std::vector<std::string> violations;
		for (const Child& child : children_) {
			if (child.container != nullptr) {
				for (std::string nested : child.container->ValidateAnchors()) {
					violations.push_back(std::move(nested));
				}
			}
		}
		std::vector<WidgetFacade*> dependents;
		for (const Child& child : children_) {
			if (child.facade != nullptr && child.facade->HasAnyAnchor()) {
				dependents.push_back(child.facade);
			}
		}
		if (dependents.empty()) {
			return violations;
		}
		const facade::AnchorSolveGraph graph = facade::BuildAnchorSolveGraph(dependents);
		if (graph.hasCycle) {
#ifndef NDEBUG
			throw std::runtime_error("anchors 检测到环：" + graph.cyclePath);
#else
			violations.push_back("anchors cycle: " + graph.cyclePath);
#endif
		}
		for (WidgetFacade* node : dependents) {
			if (node->anchors.FillBound()
				&& (node->FixedWidthOrZero() > 0.0f || node->FixedHeightOrZero() > 0.0f)) {
#ifndef NDEBUG
				throw std::runtime_error("anchors: fill 与显式 width/height 并存（过约束）");
#else
				violations.push_back("anchors: fill + explicit size");
#endif
			}
			if (node->anchors.CenterInBound() && !node->anchors.FillBound()
				&& (node->anchors.Left().bound || node->anchors.Right().bound
					|| node->anchors.Top().bound || node->anchors.Bottom().bound)) {
#ifndef NDEBUG
				throw std::runtime_error("anchors: centerIn 与水平/垂直锚线并存（过约束）");
#else
				violations.push_back("anchors: centerIn + edge anchors");
#endif
			}
		}
		return violations;
	}

	inline bool Container::SyncScrollState() {
		bool changed = false;
		if (scrollRaw_ != nullptr) {
			// 滚动条拖动/滚轮只改可滚动内容自己的偏移；布局要下一帧才跟上。
			const float current = scrollRaw_->ScrollOffset();
			if (std::fabs(current - scrollOffsetYValue_) > 0.01f) {
				scrollOffsetYValue_ = current;
				changed = true;
			}
		}
		for (const Child& child : children_) {
			if (child.container && child.container->SyncScrollState()) {
				changed = true;
			}
		}
		return changed;
	}

	inline void Container::AddFacade(WidgetFacade* facade) {
		if (!facade) {
			return;
		}
		Child child;
		child.facade = facade;
		children_.push_back(child);
	}

	inline Container& Container::AddRaw(fusion::ui::UIComponent* component, float height) {
		if (component == nullptr) {
			return *this;
		}
		Child child;
		child.raw = component;
		child.rawHeight = height > 0.0f ? height : 0.0f;
		children_.push_back(child);
		RequestRedraw();
		return *this;
	}

	inline void Container::AddChildContainer(Container* child) {
		if (!child) {
			return;
		}
		Child entry;
		entry.container = child;
		children_.push_back(entry);
	}

	inline Container& Container::AddOwnedContainer(ContainerKind kind, Column column, Row row, ScrollView scroll) {
		auto owned = std::make_unique<Container>(nullptr, kind, column);
		Container* raw = owned.get();
		raw->parent_ = this;
		raw->SetRowOptions(row);
		raw->SetScrollOptions(scroll);
		switch (kind) {
		case ContainerKind::Row:
			raw->SetOverflowOptions(row.overflowX, row.overflowY);
			break;
		case ContainerKind::ScrollView:
			raw->SetOverflowOptions(scroll.overflowX, scroll.overflowY);
			break;
		case ContainerKind::Column:
		default:
			raw->SetOverflowOptions(column.overflowX, column.overflowY);
			break;
		}
		raw->redrawRequest_ = redrawRequest_;
		ownedChildren_.push_back(std::move(owned));
		AddChildContainer(raw);
		RequestRedraw();
		return *raw;
	}

	inline void Container::BringToFront(WidgetFacade& child) {
		for (auto it = children_.begin(); it != children_.end(); ++it) {
			if (it->facade == &child) {
				Child moved = *it;
				children_.erase(it);
				children_.push_back(moved);
				RequestRedraw();
				return;
			}
		}
	}

	inline void Container::SendToBack(WidgetFacade& child) {
		for (auto it = children_.begin(); it != children_.end(); ++it) {
			if (it->facade == &child) {
				Child moved = *it;
				children_.erase(it);
				children_.insert(children_.begin(), moved);
				RequestRedraw();
				return;
			}
		}
	}

	inline WidgetFacade* Container::HitTest(D2D1_POINT_2F point) {
		// 8d/R15：按**组件当前 z**（不是 vector 下标）从高到低命中。OverlayArrange
		// 每次布局都会把 z 重新写成 3,4,5…；popupLane 子项固定 2000，所以无论
		// BringToFront 怎么挪，弹层仍是最上层。命中用 VisualBounds + 逆变换后的
		// 本地坐标判 bounds，动画中的 translate/scale 与渲染同帧。
		WidgetFacade* best = nullptr;
		int bestZ = (std::numeric_limits<int>::min)();
		for (const Child& child : children_) {
			WidgetFacade* candidate = nullptr;
			int z = (std::numeric_limits<int>::min)();
			if (child.facade) {
				auto* component = child.facade->Component();
				if (component != nullptr && component->Visible()
					&& fusion::ui::UIComponent::PointInRect(component->VisualBounds(), point)
					&& component->HitTest(nullptr, point)) {
					candidate = child.facade;
					z = component->ZIndex();
				}
			}
			else if (child.container) {
				if (WidgetFacade* nested = child.container->HitTest(point)) {
					candidate = nested;
					if (const auto* component = nested->Component()) {
						z = component->ZIndex();
					}
				}
			}
			// 同 z 时后加入者在上（与绘制顺序一致）。
			if (candidate != nullptr && z >= bestZ) {
				best = candidate;
				bestZ = z;
			}
		}
		return best;
	}

	// 子容器唯一创建路径（TODO#15）：四种布局规格走同一模板，规格里的 `grow` 落到
	// 该容器自己的 `stretch`（同一份存储，不是第二套权重）。`Add(ui::Row{...})` 这条
	// 非模板重载已删除，误写时是编译错误而不是"两套写法都行"。
	template <ContainerSpec T>
	inline Container& Container::Add(T spec) {
		constexpr ContainerKind kind =
			std::is_same_v<T, Column> ? ContainerKind::Column
			: std::is_same_v<T, Row> ? ContainerKind::Row
			: std::is_same_v<T, ScrollView> ? ContainerKind::ScrollView
			: std::is_same_v<T, Flow> ? ContainerKind::Flow
			: std::is_same_v<T, Grid> ? ContainerKind::Grid
			: ContainerKind::Overlay;
		Column column = column_;
		Row row = row_;
		ScrollView scroll = scroll_;
		float grow = 0.0f;
		if constexpr (std::is_same_v<T, Column>) {
			column = spec;
			grow = spec.grow;
		}
		else if constexpr (std::is_same_v<T, Row>) {
			row = spec;
			grow = spec.grow;
		}
		else if constexpr (std::is_same_v<T, ScrollView>) {
			scroll = spec;
			grow = spec.grow;
		}
		else if constexpr (std::is_same_v<T, Flow> || std::is_same_v<T, Grid>) {
			grow = spec.grow;
		}
		Container& child = owner_ == nullptr
			? AddOwnedContainer(kind, column, row, scroll)
			: owner_->CreateContainer(*this, kind, column, row, scroll);
		if constexpr (!std::is_same_v<T, Overlay>) {
			// 契约 §2.5：min/max/ideal 三件套与 grow 一起构成协商模型。
			if (spec.minWidth > 0.0f) {
				child.minWidth = spec.minWidth;
			}
			if (spec.maxWidth > 0.0f) {
				child.maxWidth = spec.maxWidth;
			}
			if (spec.minHeight > 0.0f) {
				child.minHeight = spec.minHeight;
			}
			if (spec.maxHeight > 0.0f) {
				child.maxHeight = spec.maxHeight;
			}
			if (spec.idealWidth.IsSet()) {
				child.idealWidth = spec.idealWidth;
			}
			if (spec.idealHeight.IsSet()) {
				child.idealHeight = spec.idealHeight;
			}
		}
		if constexpr (std::is_same_v<T, Flow>) {
			child.SetFlowOptions(spec);
			child.SetOverflowOptions(spec.overflowX, spec.overflowY);
		}
		else if constexpr (std::is_same_v<T, Grid>) {
			child.SetGridOptions(spec);
			child.SetOverflowOptions(spec.overflowX, spec.overflowY);
		}
		if (grow > 0.0f) {
			child.stretch = grow;
		}
		return child;
	}

	// R53：只允许紧跟 App::Root(spec)、children 为空时调用。用户 spec 原样落到
	// content；root 归零成 [band, content] 两行，band 不继承用户 padding/gap。
	inline Container::WrapResult Container::WrapWith(Column bandSpec) {
		aver::verify(owner_ != nullptr, "Container::WrapWith 失败：容器没有绑定 App（只能用于 App::Root 的 root）");
		aver::verify(children_.empty(),
			"Container::WrapWith 只能紧跟 App::Root(spec) 调用：root 已经有子控件，拒绝静默重挂；请先 pipe 再 Add");
		const Column contentSpec = column_;
		column_ = Column{ .gap = 0.0f, .padding = 0.0f };
		Container& band = Add(std::move(bandSpec));
		Container& content = Add(contentSpec);
		RequestRedraw();
		return WrapResult{ band, content };
	}

	inline Container& App::CreateContainer(Container& parent, ContainerKind kind, Column column, Row row, ScrollView scroll) {
		aver::verify(!sceneCommitted_.load(std::memory_order_acquire),
			"容器只能在 App::Run() 之前添加：结构变更投递到帧边界要到第 4 步");
		auto owned = std::make_unique<Container>(this, kind, column);
		Container* raw = owned.get();
		raw->parent_ = &parent;
		raw->SetRowOptions(row);
		raw->SetScrollOptions(scroll);
		// 终稿 §二·法则 3：overflow 是能力属性，options 只是初值。
		switch (kind) {
		case ContainerKind::Row:
			raw->SetOverflowOptions(row.overflowX, row.overflowY);
			break;
		case ContainerKind::ScrollView:
			raw->SetOverflowOptions(scroll.overflowX, scroll.overflowY);
			break;
		case ContainerKind::Column:
		default:
			raw->SetOverflowOptions(column.overflowX, column.overflowY);
			break;
		}
		if (kind == ContainerKind::ScrollView || raw->IsScrollContainer()) {
			raw->CreateScrollComponent(widgetContext_);
			facade::SceneEntry entry;
			entry.id = "ui.app.scroll." + std::to_string(sceneCounter_++);
			entry.container = raw;
			entry.height = 200.0f;
			scene_.push_back(std::move(entry));
		}
		containers_.push_back(std::move(owned));
		parent.AddChildContainer(raw);
		return *raw;
	}

	inline Container* App::CreateInnerContainer(ComponentFacade& owner) {
		Column options;
		options.gap = owner.InnerGap();
		options.padding = owner.InnerPadding();
		options.overflowX = Overflow::Visible;
		options.overflowY = Overflow::Visible;
		auto owned = std::make_unique<Container>(this, ContainerKind::Free, options);
		Container* raw = owned.get();
		raw->SetOwnerFacade(&owner);
		containers_.push_back(std::move(owned));
		return raw;
	}

	// Component 层的 Add：把子项挂到**内嵌容器**上（第一次 Add 时分配）。
	// 与 Container::Add 走同一个 App::AddWidget，所以父子关系、场景登记、结构变更
	// 队列、命中索引都是同一条路径（契约 §2.1：Add 是唯一入口）。
	template <typename T>
	T& ComponentFacade::Add(typename T::Options options) {
		static_assert(std::is_base_of_v<WidgetFacade, T>,
			"ComponentFacade::Add<T> 的 T 必须是 ui::WidgetFacade 的派生类（ui::TextBlock/Button/...）");
		App* owner = OwnerApp();
		aver::verify(owner != nullptr,
			"ComponentFacade::Add 失败：控件没有绑定 App（只能通过 App::Root() 的场景树创建）");
		if (inner_ == nullptr) {
			inner_ = owner->CreateInnerContainer(*this);
		}
		return owner->AddWidget<T>(std::move(options), *inner_);
	}

	inline void ComponentFacade::ArrangeInner(const D2D1_RECT_F& bounds) {
		if (inner_ != nullptr) {
			inner_->ArrangeInto(bounds);
		}
	}

	inline float ComponentFacade::ContentHeight(float availableWidth) const {
		// 内嵌容器的自然高度（锚定子节点贡献 0，所以 Panel 不会被浮层子节点撑高）。
		return inner_ != nullptr ? inner_->PreferredHeight(availableWidth) : 0.0f;
	}

	// anchors::AnchorNodeRef 的容器形态（core/anchors.hpp 只声明，避免循环依赖）。
	inline anchors::AnchorNodeRef::AnchorNodeRef(ui::Container& node) : container_(&node) {}

	template <typename T>
	T& App::AddWidget(typename T::Options options, Container& parent) {
		static_assert(std::is_base_of_v<WidgetFacade, T>,
			"Container::Add<T> 的 T 必须是 ui::WidgetFacade 的派生类（ui::TextBlock/Button/...）");
		VerifyStructureAllowed();
		aver::verify(parent.Owner() == this,
			"Container::Add 失败：容器不属于当前 App（跨 App 挂控件会让两个场景互相踩）");

		// R4：facade 与组件在**调用线程**分配；应用帧之前属性写入都是安全的。
		// R62：Options 里的一等尺寸（`.width = 200 / .height = ui::Size::Auto`）在
		// 构造前取出，构造后写到 facade 属性上——所有控件共用这一条通路。
		Size widthSpec{};
		Size heightSpec{};
		if constexpr (requires { options.width; options.height; }) {
			widthSpec = options.width;
			heightSpec = options.height;
		}
		auto facade = std::make_unique<T>(widgetContext_, std::move(options));
		T& handle = *facade;
		// 显式按基类写：Canvas/Skeleton 自己有同名 Property<float> width/height
		// （画布像素尺寸/骨架块尺寸），不能挡住一等尺寸这条通路。
		WidgetFacade& sized = handle;
		if (widthSpec.IsSet()) {
			sized.width = widthSpec;
		}
		if (heightSpec.IsSet()) {
			sized.height = heightSpec;
		}
		std::unique_ptr<WidgetFacade> owned(facade.release());
		AdoptWidget(static_cast<WidgetFacade&>(handle), std::move(owned), parent);
		return handle;
	}

	// 阶段 2：新组件的 Add —— 构造 FacadeComponent<T> 外壳，交给同一条收尾。
	template <class T>
	fusion::ui::FacadeComponent<T>& App::AddComponent(typename T::Options options, Container& parent) {
		VerifyStructureAllowed();
		aver::verify(parent.Owner() == this,
			"Container::Add 失败：容器不属于当前 App（跨 App 挂控件会让两个场景互相踩）");
		auto shell = std::make_unique<fusion::ui::FacadeComponent<T>>(
			std::move(options), widgetContext_);
		fusion::ui::FacadeComponent<T>& handle = *shell;
		std::unique_ptr<WidgetFacade> owned(shell.release());
		AdoptWidget(static_cast<WidgetFacade&>(handle), std::move(owned), parent);
		return handle;
	}

	// 旧 facade 与新组件共用的收尾：父子关系 / 场景项 / 结构队列（或直接接管）。
	inline WidgetFacade& App::AdoptWidget(WidgetFacade& handle,
		std::unique_ptr<WidgetFacade> owned, Container& parent) {
		// 父子关系唯一入口：`Add` 同时写父指针（`ui::anchors::parent` 的解析目标）。
		handle.SetParentNodes(parent.OwnerFacade(), &parent);
		fusion::ui::UIComponent* component = handle.Component();

		facade::SceneEntry entry;
		entry.id = "ui.app.widget." + std::to_string(sceneCounter_.fetch_add(1, std::memory_order_relaxed));
		entry.facade = &handle;
		// 场景项高度优先用显式固定高（R62），否则走 preferred/内容/默认。
		const float fixedHeight = handle.FixedHeightOrZero();
		entry.height = fixedHeight > 0.0f ? fixedHeight : handle.PreferredHeight();
		entry.focusable = component != nullptr && component->IsFocusable();

		if (sceneCommitted_.load(std::memory_order_acquire)) {
			// 任意线程：只登记意图。children_/scene_/facades_ 一律由渲染线程帧首改。
			auto op = std::make_unique<StructureOp>();
			op->kind = StructureOp::Kind::AddWidget;
			op->parent = &parent;
			op->facade = &handle;
			op->ownedFacade = std::move(owned);
			op->entry = std::move(entry);
			PushStructureOp(std::move(op));
			return handle;
		}

		// Run() 之前：直接进初始场景（没有并发宿主，保持旧语义）。
		// 8a：facade 是组件的拖拽委托（按钮/卡片不需要额外代码就能拖）。
		if (component != nullptr) {
			component->SetDragTarget(static_cast<DragTarget*>(&handle));
			// 动态 Add 可能复用刚被删控件释放的堆地址：清掉旧墓碑，否则新控件的动画
			// 会被上一个 owner 的墓碑误判 Detached（删→再加同一地址是常见模式）。
			ui::AnimationRuntime::Instance().ReviveOwner(component);
		}
		parent.AddFacade(&handle);
		facades_.push_back(std::move(owned));
		scene_.push_back(std::move(entry));
		return handle;
	}

	template <typename T>
	T& Container::Add(typename T::Options options) {
		aver::verify(owner_ != nullptr,
			"Container 没有绑定 App：只能通过 ui::App::Root() 获取根容器");
		return owner_->AddWidget<T>(std::move(options), *this);
	}

	template <typename T>
		requires (std::derived_from<T, fusion::ui::UIComponent>
			&& requires { typename T::Options; typename T::Slots; typename T::Events; })
	fusion::ui::FacadeComponent<T>& Container::Add(typename T::Options options) {
		aver::verify(owner_ != nullptr,
			"Container 没有绑定 App：只能通过 ui::App::Root() 获取根容器");
		return owner_->AddComponent<T>(std::move(options), *this);
	}

	// ------------------------------------------------------------------
	// 动态删除（R4：结构变更投递到帧边界合并；docs/LIFECYCLE.md）
	// ------------------------------------------------------------------

	inline bool Container::Remove(WidgetFacade& child) {
		aver::verify(owner_ != nullptr,
			"Container 没有绑定 App：只能通过 ui::App::Root() 获取根容器");
		return owner_->RemoveWidgetFrom(*this, child);
	}

	inline bool Container::Remove(fusion::ui::UIComponent& component) {
		aver::verify(owner_ != nullptr,
			"Container 没有绑定 App：只能通过 ui::App::Root() 获取根容器");
		return owner_->RemoveComponentFrom(*this, component);
	}

	inline void Container::Clear() {
		aver::verify(owner_ != nullptr,
			"Container 没有绑定 App：只能通过 ui::App::Root() 获取根容器");
		owner_->ClearContainer(*this);
	}

	inline void App::DetachComponentForRemoval(fusion::ui::UIComponent* component) {
		if (component == nullptr) {
			return;
		}
		// 动画 owner 立刻进墓碑（任意线程安全）：本轮 Pump 就会冻结 track/callbacks=0。
		if (fusion::ui::detail::g_animationDetachHook) {
			fusion::ui::detail::g_animationDetachHook(component);
		}
		// 可见性与可命中性立刻生效：HitTest 先看 visible_，不等帧边界。
		component->visible = false;
		component->SetPointerCaptured(false);
	}

	inline void App::RetireWidget(WidgetFacade& widget, fusion::ui::UIComponent* component) {
		// Run() 之前的同步删除：组件还归 facade，直接销毁即可（没有宿主可释放）。
		DetachComponentForRemoval(component);
		EraseFacade(widget);
	}

	inline void App::RetireContainer(Container& container) {
		// Run() 之前的同步删除：从父容器摘掉 + 释放容器对象。
		Container* parent = container.parent_;
		if (parent != nullptr) {
			std::erase_if(parent->children_, [&container](const Container::Child& child) {
				return child.container == &container;
			});
		}
		DetachComponentForRemoval(container.Component());
		EraseContainer(container);
	}

	// ------------------------------------------------------------------
	// R4：无锁 MPSC 栈（任意线程 push，渲染线程帧首一次 exchange 取走）
	// ------------------------------------------------------------------
	inline void App::PushStructureOp(std::unique_ptr<StructureOp> op) {
		aver::verify(op != nullptr, "结构变更投递失败：队列节点为空");
		StructureOp* node = op.release();
		StructureOp* head = pendingOps_.load(std::memory_order_relaxed);
		for (;;) {
			node->next.store(head, std::memory_order_relaxed);
			// release：节点内容（facade/entry/parent）先于链指针对渲染线程可见。
			if (pendingOps_.compare_exchange_weak(head, node,
				std::memory_order_release, std::memory_order_relaxed)) {
				break;
			}
		}
		// 叫醒渲染线程，保证下一帧帧首一定跑 ApplyStructureChanges（即使没有动画）。
		RequestLayout();
	}

	inline void App::DiscardPendingStructureOps() {
		StructureOp* chain = pendingOps_.exchange(nullptr, std::memory_order_acq_rel);
		while (chain != nullptr) {
			StructureOp* next = chain->next.load(std::memory_order_relaxed);
			std::unique_ptr<StructureOp> node{ chain };   // RAII 释放（facade 随节点销毁）
			chain = next;
		}
	}

	inline void App::VerifyStructureAllowed() const {
		aver::verify(ownsScene_,
			"结构变更（Add/Remove/Clear）需要 App 拥有场景（外部 hooks.buildHost 弃用路径不可用）；"
			"线程不受限：任意线程均可投递，帧边界在渲染线程合并执行");
	}

	inline bool App::IsContainerAlive(const Container* container) const {
		if (container == nullptr) {
			return false;
		}
		if (root_.get() == container) {
			return true;
		}
		for (const auto& owned : containers_) {
			if (owned.get() == container) {
				return true;
			}
		}
		return false;
	}

	inline bool App::RemoveWidgetFrom(Container& parent, WidgetFacade& widget) {
		VerifyStructureAllowed();
		if (sceneCommitted_.load(std::memory_order_acquire)) {
			fusion::ui::UIComponent* component = widget.Component();
			if (component == nullptr) {
				return false;   // 已经销毁（帧边界之后）：不是本帧受理的重复删除
			}
			// 调用即生效：立刻不可见/不可命中/停动画；children_ 仍由渲染线程帧首改。
			DetachComponentForRemoval(component);
			auto op = std::make_unique<StructureOp>();
			op->kind = StructureOp::Kind::RemoveWidget;
			op->parent = &parent;
			op->facade = &widget;
			PushStructureOp(std::move(op));
			return true;
		}
		// Run() 之前：同步删除（单线程）。
		auto it = std::find_if(parent.children_.begin(), parent.children_.end(),
			[&widget](const Container::Child& child) { return child.facade == &widget; });
		if (it == parent.children_.end()) {
			return false;
		}
		fusion::ui::UIComponent* component = widget.Component();
		parent.children_.erase(it);
		RetireWidget(widget, component);
		parent.RequestRedraw();
		return true;
	}

	inline bool App::RemoveWidgetEverywhere(WidgetFacade& widget) {
		VerifyStructureAllowed();
		if (sceneCommitted_.load(std::memory_order_acquire)) {
			fusion::ui::UIComponent* component = widget.Component();
			if (component == nullptr) {
				return false;
			}
			DetachComponentForRemoval(component);
			auto op = std::make_unique<StructureOp>();
			op->kind = StructureOp::Kind::RemoveWidget;
			op->parent = nullptr;   // 帧首按全树查找（容器可能已换父）
			op->facade = &widget;
			PushStructureOp(std::move(op));
			return true;
		}
		Container* parent = FindContainerOwning(widget);
		return parent != nullptr && RemoveWidgetFrom(*parent, widget);
	}

	inline bool App::RemoveComponentFrom(Container& parent, fusion::ui::UIComponent& component) {
		VerifyStructureAllowed();
		if (sceneCommitted_.load(std::memory_order_acquire)) {
			DetachComponentForRemoval(&component);
			auto op = std::make_unique<StructureOp>();
			op->kind = StructureOp::Kind::RemoveComponent;
			op->parent = &parent;
			op->component = &component;
			PushStructureOp(std::move(op));
			return true;
		}
		for (auto it = parent.children_.begin(); it != parent.children_.end(); ++it) {
			if (it->facade == nullptr || it->facade->Component() != &component) {
				continue;
			}
			WidgetFacade& facade = *it->facade;
			parent.children_.erase(it);
			RetireWidget(facade, &component);
			parent.RequestRedraw();
			return true;
		}
		return false;
	}

	inline bool App::RemoveComponentEverywhere(fusion::ui::UIComponent& component) {
		VerifyStructureAllowed();
		if (sceneCommitted_.load(std::memory_order_acquire)) {
			DetachComponentForRemoval(&component);
			auto op = std::make_unique<StructureOp>();
			op->kind = StructureOp::Kind::RemoveComponent;
			op->parent = nullptr;   // 帧首全树查找（控件/容器组件都支持）
			op->component = &component;
			PushStructureOp(std::move(op));
			return true;
		}
		for (const auto& facade : facades_) {
			if (facade && facade->Component() == &component) {
				return RemoveWidgetEverywhere(*facade);
			}
		}
		for (const auto& container : containers_) {
			if (container && container->Component() == &component) {
				RetireContainer(*container);
				return true;
			}
		}
		return false;
	}

	inline void App::ClearContainer(Container& container) {
		VerifyStructureAllowed();
		if (sceneCommitted_.load(std::memory_order_acquire)) {
			// 任意线程：只投递一次 Clear；帧首在渲染线程递归清理。
			auto op = std::make_unique<StructureOp>();
			op->kind = StructureOp::Kind::Clear;
			op->container = &container;
			PushStructureOp(std::move(op));
			return;
		}
		// Run() 之前：同步递归清理。
		const std::vector<Container::Child> snapshot = container.children_;
		for (const Container::Child& child : snapshot) {
			if (child.facade != nullptr) {
				RemoveWidgetFrom(container, *child.facade);
			}
			else if (child.container != nullptr) {
				ClearContainer(*child.container);
				RetireContainer(*child.container);
			}
		}
		container.RequestRedraw();
	}

	inline void App::EraseFacade(WidgetFacade& widget) {
		auto it = std::find_if(facades_.begin(), facades_.end(),
			[&widget](const std::unique_ptr<WidgetFacade>& facade) {
				return facade.get() == &widget;
			});
		if (it != facades_.end()) {
			facades_.erase(it);
		}
	}

	inline void App::EraseContainer(Container& container) {
		auto it = std::find_if(containers_.begin(), containers_.end(),
			[&container](const std::unique_ptr<Container>& candidate) {
				return candidate.get() == &container;
			});
		if (it != containers_.end()) {
			containers_.erase(it);
		}
	}

	inline Container* App::FindContainerOwning(const WidgetFacade& widget) {
		if (!root_) {
			return nullptr;
		}
		auto find = [&](auto&& self, Container* scope) -> Container* {
			for (const Container::Child& child : scope->children_) {
				if (child.facade == &widget) {
					return scope;
				}
				if (child.container != nullptr) {
					if (Container* found = self(self, child.container)) {
						return found;
					}
				}
			}
			return nullptr;
		};
		return find(find, root_.get());
	}

	inline bool App::Remove(WidgetFacade& widget) {
		return RemoveWidgetEverywhere(widget);
	}

	inline bool App::Remove(fusion::ui::UIComponent& component) {
		return RemoveComponentEverywhere(component);
	}

	inline void App::Clear() {
		VerifyStructureAllowed();
		if (root_) {
			ClearContainer(*root_);
		}
	}

	inline void App::AdoptPendingEntry(fusion::ui::UiHost& host, facade::SceneEntry entry) {
		std::unique_ptr<fusion::ui::UIComponent> component;
		if (entry.facade != nullptr) {
			component = entry.facade->ReleaseComponent();
		}
		else if (entry.container != nullptr) {
			component = entry.container->ReleaseComponent();
		}
		if (!component) {
			return;
		}
		auto* raw = component.get();
		component->bounds = D2D1::RectF(0.0f, 0.0f, 1.0f, entry.height);
		// 与初始场景同一套 z 契约：容器表面 1、控件 2、弹层 2000。
		component->zIndex = entry.container ? 1 : 2;
		const bool popup = entry.facade && entry.facade->popupLane;
		const bool floating = (entry.facade && entry.facade->floatingLane)
			|| dynamic_cast<fusion::ui::MenuBarHost*>(component.get()) != nullptr;
		if (popup) {
			component->zIndex = 2000;
		}
		const auto lane = popup ? fusion::ui::SceneGraph::Lane::Popup
			: (floating ? fusion::ui::SceneGraph::Lane::Floating : fusion::ui::SceneGraph::Lane::Default);
		if (!host.AddSceneComponent(entry.id, std::move(component), lane, entry.focusable)) {
			return;
		}
		if (auto* menuBar = dynamic_cast<fusion::ui::MenuBarHost*>(raw)) {
			host.SetMenuBar(menuBar);
		}
		if (entry.layer > 0 && layerHost_) {
			raw->SetHostLayer(entry.layer);
			const D2D1_RECT_F local = (entry.facade && entry.facade->HasExplicitBounds())
				? entry.facade->ExplicitBounds()
				: D2D1::RectF(0.0f, 0.0f, 1.0f, entry.height);
			layerHost_->AttachComponent(entry.layer, raw, local);
		}
		if (entry.facade != nullptr) {
			static_cast<facade::ShadowHost&>(host).RegisterFacade(entry.facade);
		}
	}

	inline void App::ApplyRemovalNow(fusion::ui::UiHost& host, const PendingRemoval& item) {
		auto& shadow = static_cast<facade::ShadowHost&>(host);
		// 幂等：Remove 调用线程已经 Detach 过；帧首再补一次（清捕获/可见）。
		DetachComponentForRemoval(item.component);
		// R9 顺序：visible=false（Remove 时已置）→ detach layer visual → 释放资源。
		if (item.component != nullptr && layerHost_ != nullptr
			&& layerHost_->ComponentLayer(item.component) != 0) {
			layerHost_->MoveComponent(item.component, 0);
		}
		if (item.facade != nullptr) {
			// 组件还活着时断开 facade 的 raw 指针 / 补一次 cancelled 拖拽事件。
			item.facade->OnHostDestroyed();
			shadow.UnregisterFacade(item.facade);
		}
		if (item.component != nullptr) {
			// 宿主里释放组件：清 hover/focus/capture、摘调度、命中索引同帧重建。
			host.RemoveSceneComponent(item.component);
		}
		if (item.facade != nullptr) {
			EraseFacade(*item.facade);
		}
		if (item.container != nullptr) {
			EraseContainer(*item.container);
		}
	}

	inline void App::RemoveContainerNow(fusion::ui::UiHost& host, Container& container) {
		if (Container* parent = container.parent_; parent != nullptr) {
			std::erase_if(parent->children_, [&container](const Container::Child& child) {
				return child.container == &container;
			});
		}
		PendingRemoval item;
		item.container = &container;
		item.component = container.Component();
		ApplyRemovalNow(host, item);
	}

	inline void App::ClearContainerNow(fusion::ui::UiHost& host, Container& container) {
		// 先整段摘走 children_（move 后 clear）：递归退休时不会再看到同一批子项。
		std::vector<Container::Child> snapshot = std::move(container.children_);
		container.children_.clear();
		for (const Container::Child& child : snapshot) {
			if (child.facade != nullptr) {
				PendingRemoval item;
				item.facade = child.facade;
				item.component = child.facade->Component();
				ApplyRemovalNow(host, item);
			}
			else if (child.container != nullptr) {
				ClearContainerNow(host, *child.container);
				PendingRemoval item;
				item.container = child.container;
				item.component = child.container->Component();
				ApplyRemovalNow(host, item);
			}
		}
	}

	inline void App::ApplyStructureOp(fusion::ui::UiHost& host, StructureOp& op) {
		switch (op.kind) {
		case StructureOp::Kind::AddWidget: {
			// 目标容器可能已被同一批里的 Clear/Remove 退休：丢弃这次 Add（facade 随节点析构）。
			if (op.parent == nullptr || op.ownedFacade == nullptr || !IsContainerAlive(op.parent)) {
				return;
			}
			WidgetFacade* facade = op.ownedFacade.get();
			if (auto* component = facade->Component()) {
				component->SetDragTarget(static_cast<DragTarget*>(facade));
				// 地址复用：清掉上一个 owner 的墓碑，否则新控件的动画会被误判 Detached。
				ui::AnimationRuntime::Instance().ReviveOwner(component);
			}
			op.parent->AddFacade(facade);
			facades_.push_back(std::move(op.ownedFacade));
			// 组件仍由 facade 持有；这里 ReleaseComponent 交给宿主并登记命中/焦点/层。
			AdoptPendingEntry(host, std::move(op.entry));
			return;
		}
		case StructureOp::Kind::RemoveWidget: {
			if (op.facade == nullptr) {
				return;
			}
			const auto findChild = [&op](Container* scope) {
				return std::find_if(scope->children_.begin(), scope->children_.end(),
					[&op](const Container::Child& child) { return child.facade == op.facade; });
			};
			Container* parent = op.parent;
			if (parent != nullptr && IsContainerAlive(parent)) {
				auto it = findChild(parent);
				if (it != parent->children_.end()) {
					parent->children_.erase(it);
					PendingRemoval item;
					item.facade = op.facade;
					item.component = op.facade->Component();
					ApplyRemovalNow(host, item);
					return;
				}
			}
			// 指定的父容器里没有（容器已被清空/调用方传错容器）：按全树查找兜底，
			// 避免"调用线程已 Detach、帧首却找不到而永久隐藏"。
			parent = FindContainerOwning(*op.facade);
			if (parent == nullptr) {
				return;   // 已经不在树上：同帧重复 Remove 去重
			}
			auto it = findChild(parent);
			if (it == parent->children_.end()) {
				return;
			}
			parent->children_.erase(it);
			PendingRemoval item;
			item.facade = op.facade;
			item.component = op.facade->Component();
			ApplyRemovalNow(host, item);
			return;
		}
		case StructureOp::Kind::RemoveComponent: {
			if (op.component == nullptr) {
				return;
			}
			if (op.parent != nullptr && IsContainerAlive(op.parent)) {
				auto it = std::find_if(op.parent->children_.begin(), op.parent->children_.end(),
					[&op](const Container::Child& child) {
						return child.facade != nullptr && child.facade->Component() == op.component;
					});
				if (it != op.parent->children_.end()) {
					WidgetFacade* facade = it->facade;
					op.parent->children_.erase(it);
					PendingRemoval item;
					item.facade = facade;
					item.component = op.component;
					ApplyRemovalNow(host, item);
					return;
				}
				// 指定父容器里没有：落到下面的全树查找兜底。
			}
			// 全树查找：控件（facade）或带组件的容器（ScrollView）。
			for (const auto& facade : facades_) {
				if (facade && facade->Component() == op.component) {
					WidgetFacade* target = facade.get();
					if (Container* owner = FindContainerOwning(*target)) {
						auto it = std::find_if(owner->children_.begin(), owner->children_.end(),
							[target](const Container::Child& child) { return child.facade == target; });
						if (it != owner->children_.end()) {
							owner->children_.erase(it);
							PendingRemoval item;
							item.facade = target;
							item.component = op.component;
							ApplyRemovalNow(host, item);
						}
					}
					return;
				}
			}
			for (const auto& container : containers_) {
				if (container && container->Component() == op.component) {
					RemoveContainerNow(host, *container);
					return;
				}
			}
			return;
		}
		case StructureOp::Kind::RemoveContainer: {
			if (op.container != nullptr && IsContainerAlive(op.container)) {
				RemoveContainerNow(host, *op.container);
			}
			return;
		}
		case StructureOp::Kind::Clear: {
			if (op.container != nullptr && IsContainerAlive(op.container)) {
				ClearContainerNow(host, *op.container);
			}
			return;
		}
		}
	}

	inline void App::ApplyStructureChanges(fusion::ui::UiHost& host) {
		StructureOp* chain = pendingOps_.exchange(nullptr, std::memory_order_acq_rel);
		if (chain == nullptr) {
			return;
		}
		// 栈是 LIFO：先反转成调用顺序（FIFO）再执行。同一帧里 Add→Remove→Clear 必须按
		// 用户调用顺序生效（例如 Clear 之后 Add 的新控件不能被同帧 Clear 吃掉）。
		std::vector<std::unique_ptr<StructureOp>> ops;
		while (chain != nullptr) {
			StructureOp* next = chain->next.load(std::memory_order_relaxed);
			ops.emplace_back(chain);
			chain = next;
		}
		std::reverse(ops.begin(), ops.end());
		for (const std::unique_ptr<StructureOp>& op : ops) {
			ApplyStructureOp(host, *op);
		}
	}

} // namespace fusion::ui

#endif  // FUSION_UI_API_APP_HPP
