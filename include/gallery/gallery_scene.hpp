#pragma once

// 控件画廊：左右两栏都用本库的控件搭出来（证明定制性），
// 17 个页面把全部控件都摆一遍（Home 页是总览，其余页按分类展开）。
//
//   gallery/main.cpp          入口 + 自检驱动
//   gallery/gallery_scene.hpp 场景（本文件）
//   platform/ui_window.hpp    可复用的窗口层
//   ui/native_ui.hpp          组件库聚合头
//
// M2-a：场景不再自己当宿主。窗口由 ui::App 创建、UiHost 由 App 拥有，
// 本类只是"往宿主里摆场景"的普通对象：GalleryScene(UiHost&)。
// 宿主虚函数（WarmupPending 等）不再被重写，预热改由
// platform::UiWindowHooks 的 warmup* 钩子驱动（接线见 src/gallery.cpp）。

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "gallery/catalog.hpp"
#include "ui/detail/theme_color_map.hpp"
#include "ui/native_ui.hpp"
#include "utils/aver.hpp"

namespace gallery {

	namespace gd = fusion::ui::detail;
	using Microsoft::WRL::ComPtr;
	using fusion::ui::UIComponent;
	using fusion::ui::SceneGraph;
	using fusion::ui::UiHost;

	class GalleryScene {
	public:
		// 宿主由 App 拥有；工厂从宿主同一份 GraphicsContext 来（D2D 对象必须
		// 与设备上下文同源，否则 EndDraw 会返回 D2DERR_WRONG_FACTORY）。
		// requestRedraw：facade 的属性写之后叫醒渲染线程（任意线程可调）；为空时
		// 只在场景自身请求帧的路径上生效。
		GalleryScene(fusion::ui::UiHost& host, ComPtr<ID2D1Factory1> d2dFactory, ComPtr<IDWriteFactory> dwriteFactory,
			std::function<void()> requestRedraw = {})
			: host_(host),
			  dwriteFactory_(std::move(dwriteFactory)),
			  d2dFactory_(std::move(d2dFactory)),
			  requestRedraw_(std::move(requestRedraw)) {
			CreateFormats();
			BuildWidgetContext();
			BuildGallery();
		}

		// 先把页内控件还回场景再析构：ProgressBar/Spinner 这类组件持有指向
		// 宿主对象（动画系统）的指针。facade 先 OnHostDestroyed 切断裸指针，
		// 再让宿主删组件。调用点保证 host 还活着（onShutdown）。
		~GalleryScene() {
			for (auto& widget : pageWidgets_) {
				widget->OnHostDestroyed();
			}
			ClearPage();
		}

		GalleryScene(const GalleryScene&) = delete;
		GalleryScene& operator=(const GalleryScene&) = delete;

		// 宿主读数（自检用）：RightCardScrollOffset / FocusOrder / LastFramePhases …
		UiHost& Host() {
			return host_;
		}

		// facade 的帧首提交：WidgetCell → 底层 Property。必须在布局/绘制之前调用，
		// 由 src/gallery.cpp 的帧首钩子驱动（与 App 的 ShadowHost::CommitFrame 同义）。
		void CommitFrame() {
			for (auto& widget : pageWidgets_) {
				widget->CommitFrame();
			}
		}

		int PageCount() const {
			return static_cast<int>(catalog::PageCount());
		}

		int CurrentPage() const {
			return currentPage_;
		}

		const wchar_t* CurrentPageName() const {
			if (currentPage_ < 0 || currentPage_ >= PageCount()) {
				return L"";
			}
			return catalog::Pages()[static_cast<size_t>(currentPage_)].label;
		}

		size_t PageComponentCount() const {
			return pageIds_.size();
		}

		// 按"页号 + 页内短 id"找控件。
		// 只服务于 FUSION_ANIM_PROBE 逐帧取证：探针要在渲染线程上直接
		// 调 OnPointerDown/OnHover 触发动画，拿到控件指针才有办法读补间值。
		// 没设该环境变量时没有任何调用点。
		UIComponent* FindPageComponent(int page, const wchar_t* localId) const {
			const auto key = std::to_string(page) + "." + ToAscii(localId);
			auto found = pageComponentById_.find(key);
			return found == pageComponentById_.end() ? nullptr : found->second;
		}

		int NavItemCount() const {
			return PageCount();
		}

		// 点击导航时的切页要延迟到消息循环里执行：直接在事件派发栈里增删场景组件，
		// 会让派发器手里的指针失效，页面变成空白。
		void SetPageRequestHandler(std::function<void(int)> handler) {
			pageRequest_ = std::move(handler);
		}

		// R19：工具栏主题按钮的命令回调（0=Light 1=Dark 2=System 3=brand）。
		void SetThemeCommand(std::function<void(int)> handler) {
			themeCommand_ = std::move(handler);
		}

		// R27 回归探针：右卡（内容卡）的卡片矩形/内容视口/滚动范围。
		struct RightCardClipProbe {
			D2D1_RECT_F card{};
			D2D1_RECT_F viewport{};
			float maxScroll = 0.0f;
		};
		[[nodiscard]] RightCardClipProbe RightCardClip() const {
			RightCardClipProbe probe;
			if (rightCard_ != nullptr) {
				probe.card = rightCard_->Bounds();
				probe.viewport = rightCard_->ContentClipBounds();
				probe.maxScroll = rightCard_->MaxScrollOffset();
			}
			return probe;
		}
		// ratio ∈ [0,1]：滚到内容的 25% / 50% / 100%。
		void ScrollRightTo(float ratio) {
			if (rightCard_ == nullptr) {
				return;
			}
			rightCard_->scrollOffset = (std::clamp)(ratio, 0.0f, 1.0f) * rightCard_->MaxScrollOffset();
			if (requestRedraw_) {
				requestRedraw_();
			}
		}

		void ShowPage(int index) {
			if (index < 0 || index >= PageCount()) {
				return;
			}
			const size_t page = static_cast<size_t>(index);
			// 页面内容只构建一次；之后切页 = 显隐切换。
			// 以前是 ClearPage() + 重新 AddPage()，等于每次切页都把整页控件删了重建，
			// 缓存全部作废、所有控件各录一遍命令列表（读数 34/37），切回来还得重录。
			if (!pageBuilt_[page]) {
				BuildPageContents(index);
				pageBuilt_[page] = true;
			}
			if (currentPage_ == index) {
				pageIds_ = pageIdsByPage_[page];
				return;
			}
			if (currentPage_ >= 0) {
				for (const auto& id : pageIdsByPage_[static_cast<size_t>(currentPage_)]) {
					host_.SetSceneComponentVisible(id, false);
				}
			}
			currentPage_ = index;
			for (const auto& id : pageIdsByPage_[page]) {
				host_.SetSceneComponentVisible(id, true);
			}
			pageIds_ = pageIdsByPage_[page];
			// 切页要重置滚动进度：每页内容高度不同，沿用上一页的偏移会让新页
			// 整块滚出视区（用户视角就是"切过去什么都没有"）。
			host_.ResetRightCardScroll();
		}

		// 预热：第一帧呈现之前，把每一页都真画一遍，让各页控件都留下命令列表缓存。
		// 之后切页才是真的"只切显隐"——否则首次访问某页时那些控件还没画过，
		// 只能各录一次（读数 8/15 就是这么来的）。
		// 这些预热帧只录制、不呈现，用户看不到闪烁。
		// 由 platform::UiWindowHooks::warmupPending/Pass/Finish 调用（公有）。
		bool WarmupPending() const {
			return !warmupFinished_;
		}

		bool PrepareWarmupPass() {
			if (warmupPage_ >= PageCount()) {
				return false;
			}
			ShowPage(warmupPage_);
			++warmupPage_;
			return true;
		}

		void FinishWarmup() {
			ShowPage(0);
			warmupPage_ = PageCount();
			warmupFinished_ = true;
		}

	private:
		// 页面构建需要的外部依赖：catalog 只拿引用 / 回调，不持有宿主。
		catalog::CatalogDeps MakeCatalogDeps() {
			catalog::CatalogDeps deps{
				[this](std::wstring_view text) { Note(text); },
				host_.ProgressAnimation(),
				[this](int index) {
					if (pageRequest_) {
						pageRequest_(index);
					}
					else {
						ShowPage(index);
					}
				},
			};
			// M2-b：页面里的 facade 控件用它建（字体/工厂/主题/唤醒）。
			deps.widgetContext = widgetContext_;
			return deps;
		}

		// 一个页面的控件：标题 / 摘要 / 分类内容 / 代码提示。
		// 页面数据与控件工厂都在 gallery/catalog.hpp；这里只按序落场景，几何假设不变。
		void BuildPageContents(int index) {
			buildingPage_ = index;
			pageIds_.clear();
			const catalog::PageSpec& spec = catalog::Pages()[static_cast<size_t>(index)];
			AddPage(L"title", std::make_unique<gd::TextBlock>(spec.label, dwriteFactory_, titleFormat_, textColor_), 40.0f, false);
			AddPage(L"summary", std::make_unique<gd::TextBlock>(spec.description, dwriteFactory_, captionFormat_, mutedTextColor_), 30.0f, false);
			catalog::CatalogDeps deps = MakeCatalogDeps();
			auto first = spec.make(deps);
			aver::verify(first && deps.firstRowId, "catalog: 页面工厂必须建出首行并登记首行 id");
			AddPage(deps.firstRowId, std::move(first), spec.height, spec.focusable);
			for (auto& row : deps.rows) {
				AddPage(row.id, std::move(row.component), row.height, row.focusable);
			}
			deps.rows.clear();
			// facade 控件本体由场景持有：组件已经通过 ReleaseComponent 交给宿主，
			// facade 只留裸指针转发属性 + 帧首 CommitFrame。
			for (auto& widget : deps.facades) {
				pageWidgets_.push_back(std::move(widget));
			}
			deps.facades.clear();
			AddPage(L"code", std::make_unique<gd::TextBlock>(catalog::Code(static_cast<size_t>(index)), dwriteFactory_, captionFormat_, mutedTextColor_), 54.0f, false);
			buildingPage_ = -1;
		}

		void BuildGallery() {
			auto leftCard = std::make_unique<gd::ScrollArea>(surfaceColor_, outlineColor_, accentColor_, accentSoftColor_);
			leftCard->bounds = D2D1::RectF(0.0f, 0.0f, gd::kCardWidth, 540.0f);
			leftCard->zIndex = 0;
			gd::ScrollArea* leftRaw = leftCard.get();
			host_.AddSceneComponent("gallery.nav.card", std::move(leftCard), SceneGraph::Lane::Floating, false);
			leftCard_ = leftRaw;

			auto rightCard = std::make_unique<gd::ScrollArea>(surfaceColor_, outlineColor_, accentColor_, accentSoftColor_);
			rightCard->bounds = D2D1::RectF(0.0f, 0.0f, gd::kCardWidth, 540.0f);
			rightCard->zIndex = 0;
			gd::ScrollArea* rightRaw = rightCard.get();
			host_.AddSceneComponent("gallery.page.card", std::move(rightCard), SceneGraph::Lane::Floating, false);
			rightCard_ = rightRaw;

			host_.SetCardSurfaces(leftRaw, rightRaw);
			// App 的内置 ShadowHost 默认是单栏内容模式（隐藏左卡）。画廊要的是
			// "左栏定宽 300 + 右栏铺满"的双栏，先把单栏模式关掉，否则左栏整块消失。
			host_.SetContentLayout(false, 0.0f);
			// 侧栏定宽 300，内容卡铺满右侧（不要留黑边）。
			host_.SetCardLayout(300.0f);
			host_.SetRootLayout(std::make_unique<fusion::ui::VerticalStackLayout>(20.0f, 8.0f));
			host_.SetCacheDiagnostics(true);

			// ---- 左栏：全部用真实控件拼出来 ----
			AddNav(L"brand", std::make_unique<gd::TextBlock>(L"控件画廊", dwriteFactory_, titleFormat_, textColor_), 36.0f, false);
			AddNav(L"hint", std::make_unique<gd::TextBlock>(L"选一个分类，右侧看全部控件实例。", dwriteFactory_, captionFormat_, mutedTextColor_), 28.0f, false);
			// 高度要和 demo 的单行输入框对齐（label 18 + 文字行 + 横向滚动条带子）：
			// 56 的时候内容区只剩 24px，滚动条一带上来文字就被裁掉下半截。
			AddNav(L"search", std::make_unique<gd::TextInput>(L"搜索", L"搜索控件…", L"", dwriteFactory_, fieldFormat_, surfaceColor_, outlineColor_, textColor_, mutedTextColor_, accentColor_, false,
				[this](std::wstring_view) { Note(L"search changed"); }), 64.0f, true);

			catalog::CatalogDeps navDeps = MakeCatalogDeps();
			const auto switchPage = navDeps.switchPage;
			std::vector<std::wstring> items;
			items.reserve(catalog::PageCount());
			for (size_t i = 0; i < catalog::PageCount(); ++i) {
				items.emplace_back(catalog::Pages()[i].label);
			}
			auto nav = std::make_unique<gd::ListBox>(std::move(items), dwriteFactory_, bodyFormat_,
				surfaceColor_, accentColor_, outlineColor_, textColor_,
				[switchPage](std::wstring_view name) {
					for (size_t i = 0; i < catalog::PageCount(); ++i) {
						if (name == catalog::Pages()[i].label) {
							switchPage(static_cast<int>(i));
							return;
						}
					}
				});
			nav->bounds = D2D1::RectF(0.0f, 0.0f, gd::kCardWidth - 48.0f, 470.0f);
			nav->zIndex = 3;
			AddNav(L"list", std::move(nav), 470.0f, true);
			AddNav(L"settings", std::make_unique<gd::Button>(L"Settings", dwriteFactory_, bodyFormat_, accentColor_, surfaceAltColor_, outlineColor_, textColor_,
				[this]() { Note(L"settings clicked"); }, false), 42.0f, true);
			// R19：主题切换（工具栏/导航区）。只改 app.theme/themeMode，帧边界生效。
			const auto themeButton = [this](const wchar_t* id, const wchar_t* label, int which) {
				auto button = std::make_unique<gd::Button>(label, dwriteFactory_, bodyFormat_, accentColor_,
					surfaceAltColor_, outlineColor_, textColor_, [this, which]() { if (themeCommand_) { themeCommand_(which); } }, false);
				AddNav(id, std::move(button), 30.0f, true);
			};
			themeButton(L"theme-light", L"主题：Light", 0);
			themeButton(L"theme-dark", L"主题：Dark", 1);
			themeButton(L"theme-system", L"主题：System", 2);
			themeButton(L"theme-brand", L"主题：Brand", 3);

			pageIdsByPage_.resize(static_cast<size_t>(PageCount()));
			pageBuilt_.assign(static_cast<size_t>(PageCount()), false);
			ShowPage(0);
		}
		void ClearPage() {
			// 所有已构建页面的控件都要还回场景再析构（退出时一次性清空）。
			for (auto& ids : pageIdsByPage_) {
				for (const auto& id : ids) {
					host_.RemoveSceneComponentById(id);
				}
				ids.clear();
			}
			pageIds_.clear();
			pageComponentById_.clear();
			pageBuilt_.assign(pageBuilt_.size(), false);
			currentPage_ = -1;
		}

		void AddNav(const wchar_t* id, std::unique_ptr<UIComponent> component, float height, bool focusable) {
			component->bounds = D2D1::RectF(0.0f, 0.0f, gd::kCardWidth - 48.0f, height);
			component->zIndex = 1;
			std::string key = "gallery.nav." + ToAscii(id);
			host_.AddSceneComponent(key, std::move(component), SceneGraph::Lane::LeftCard, focusable);
		}

		void AddPage(const wchar_t* id, std::unique_ptr<UIComponent> component, float height, bool focusable) {
			component->bounds = D2D1::RectF(0.0f, 0.0f, gd::kCardWidth - 48.0f, height);
			component->zIndex = 1;
			// 先隐藏，由 ShowPage 决定谁可见：构建中途不会闪出半页控件。
			// 用 SetOwnerHidden 而不是 visible 属性——布局每帧都会把卡片里的控件
			// 强行设为可见，属性层面藏不住。
			component->SetOwnerHidden(true);
			UIComponent* raw = component.get();
			std::string key = "gallery.page." + std::to_string(pageSeq_++) + "." + ToAscii(id);
			host_.AddSceneComponent(key, std::move(component), SceneGraph::Lane::RightCard, focusable);
			if (buildingPage_ >= 0) {
				const size_t page = static_cast<size_t>(buildingPage_);
				pageIdsByPage_[page].push_back(key);
				// 探针查找表：页内短 id 唯一（同一页不会出现重复 id）。
				pageComponentById_[std::to_string(buildingPage_) + "." + ToAscii(id)] = raw;
			}
			pageIds_.push_back(std::move(key));
		}

		// 场景 id 只用于查找，中文一律映射成 'x' 保证 id 稳定。
		static std::string ToAscii(const wchar_t* text) {
			std::string out;
			for (const wchar_t* p = text; p && *p; ++p) {
				out.push_back(*p < 128 ? static_cast<char>(*p) : 'x');
			}
			return out;
		}

		void CreateFormats() {
			auto make = [this](float size, DWRITE_FONT_WEIGHT weight, ComPtr<IDWriteTextFormat>& out) {
				if (FAILED(dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
					DWRITE_FONT_STRETCH_NORMAL, size, L"zh-cn", &out)) || !out) {
					return;
				}
				out->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
				out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
				out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
			};
			make(24.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, titleFormat_);
			make(13.0f, DWRITE_FONT_WEIGHT_NORMAL, bodyFormat_);
			make(11.5f, DWRITE_FONT_WEIGHT_NORMAL, captionFormat_);
			// 输入框单独一份：段落必须顶部对齐。make() 里统一设的是 CENTER，
			// 这里覆盖掉，等价于 demo 的 fieldFormat_->SetParagraphAlignment(NEAR)。
			make(13.0f, DWRITE_FONT_WEIGHT_NORMAL, fieldFormat_);
			if (fieldFormat_) {
				fieldFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
			}
		}

		void Note(std::wstring_view text) {
			lastInteraction_.assign(text);
		}

		// M2-b：facade 的构造上下文。主题取画廊自己的调色板（与旧实现逐项对齐）：
		// 主按钮的 primaryColor 在基线里就是 accent（不是主题默认的近黑），
		// caption 是 11.5pt（主题默认 12），字体是 Microsoft YaHei UI。
		void BuildWidgetContext() {
			// R19：facade 控件颜色统一从 tokens 取（light 默认）；字体/字号保留画廊基线。
			ui::Theme theme = ui::Theme::Light();
			theme.bodyFontSize = 13.0f;
			theme.captionFontSize = 11.5f;
			theme.fontFamily = L"Microsoft YaHei UI";
			// 画廊遗留组件（gd::*）仍用自有调色板：登记"颜色 → token 角色"，
			// 这样运行期切 Light/Dark/brand 时它们也跟着换色。
			using ::ui::detail::ThemeColorRole;
			::ui::detail::RegisterThemeColorSource(surfaceColor_, ThemeColorRole::Background);
			::ui::detail::RegisterThemeColorSource(surfaceAltColor_, ThemeColorRole::Muted);
			::ui::detail::RegisterThemeColorSource(outlineColor_, ThemeColorRole::Border);
			::ui::detail::RegisterThemeColorSource(accentColor_, ThemeColorRole::Primary);
			::ui::detail::RegisterThemeColorSource(accentSoftColor_, ThemeColorRole::Primary);
			::ui::detail::RegisterThemeColorSource(textColor_, ThemeColorRole::Foreground);
			::ui::detail::RegisterThemeColorSource(mutedTextColor_, ThemeColorRole::MutedForeground);
			// R16：gallery 也走 FontRegistry；默认链与主题字体一致。
			fusion::ui::FontSpec defaultFont;
			defaultFont.families = { theme.fontFamily, L"Microsoft YaHei", L"Segoe UI Emoji" };
			defaultFont.size = theme.bodyFontSize;
			fonts_.Initialize(dwriteFactory_, std::move(defaultFont));
			widgetContext_.fonts = &fonts_;
			widgetContext_.dwriteFactory = dwriteFactory_;
			widgetContext_.d2dFactory = d2dFactory_;
			widgetContext_.theme = std::move(theme);
			widgetContext_.tokens = widgetContext_.theme.tokens;
			widgetContext_.requestRedraw = requestRedraw_;
		}

		UiHost& host_;
		std::function<void()> requestRedraw_;
		// M2-b：页面里 facade 控件（组件所有权在宿主，facade 由本场景持有）。
		std::vector<std::unique_ptr<ui::WidgetFacade>> pageWidgets_;
		ui::detail::WidgetContext widgetContext_;
		fusion::ui::FontRegistry fonts_;
		std::vector<std::string> pageIds_;
		// 每页的控件 id（构建一次，之后只切显隐）。pageIds_ 只放当前页的，供自检统计。
		std::vector<std::vector<std::string>> pageIdsByPage_;
		// "页号.短id" -> 控件，供 FUSION_ANIM_PROBE 查找。
		std::unordered_map<std::string, UIComponent*> pageComponentById_;
		std::vector<bool> pageBuilt_;
		int buildingPage_ = -1;
		ComPtr<IDWriteFactory> dwriteFactory_;
		ComPtr<ID2D1Factory1> d2dFactory_;
		ComPtr<IDWriteTextFormat> titleFormat_;
		ComPtr<IDWriteTextFormat> bodyFormat_;
		// 输入框专用格式：段落顶部对齐（NEAR），与 demo 的 fieldFormat_ 一致
		// （ui/core/host.hpp:1214）。caret 与选区按行顶定位，若沿用 bodyFormat_ 的
		// PARAGRAPH_ALIGNMENT_CENTER，glyph 会被下推而 caret 留在行顶，看上去就是
		// "光标和选区没对齐文字"。
		ComPtr<IDWriteTextFormat> fieldFormat_;
		ComPtr<IDWriteTextFormat> captionFormat_;
		int currentPage_ = -1;
		// 预热进度：把所有页面提前画一遍，切页才不会第一次就重录。
		int warmupPage_ = 0;
		bool warmupFinished_ = false;
		int pageSeq_ = 0;
		std::wstring lastInteraction_;
		std::function<void(int)> pageRequest_;
		std::function<void(int)> themeCommand_;
		gd::ScrollArea* leftCard_ = nullptr;
		gd::ScrollArea* rightCard_ = nullptr;

		const D2D1_COLOR_F surfaceColor_ = gd::MakeColor(1.0f, 1.0f, 1.0f, 1.0f);
		const D2D1_COLOR_F surfaceAltColor_ = gd::MakeColor(0.964f, 0.965f, 0.973f, 1.0f);
		const D2D1_COLOR_F outlineColor_ = gd::MakeColor(0.89f, 0.89f, 0.91f, 1.0f);
		const D2D1_COLOR_F accentColor_ = gd::MakeColor(0.106f, 0.165f, 0.325f, 1.0f);
		const D2D1_COLOR_F accentSoftColor_ = gd::MakeColor(0.106f, 0.165f, 0.325f, 0.14f);
		const D2D1_COLOR_F textColor_ = gd::MakeColor(0.09f, 0.09f, 0.11f, 1.0f);
		const D2D1_COLOR_F mutedTextColor_ = gd::MakeColor(0.45f, 0.45f, 0.50f, 1.0f);
	};

}