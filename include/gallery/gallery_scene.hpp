#pragma once

// 控件画廊：左右两栏都用本库的控件搭出来（证明定制性），
// 17 个页面把全部控件都摆一遍（Home 页是总览，其余页按分类展开）。
//
//   gallery/main.cpp          入口 + 自检驱动
//   gallery/gallery_scene.hpp 场景（本文件）
//   platform/ui_window.hpp    可复用的窗口层
//   ui/native_ui.hpp          组件库聚合头

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "ui/native_ui.hpp"

namespace gallery {

	namespace gd = fusion::ui::detail;
	using Microsoft::WRL::ComPtr;
	using fusion::ui::UIComponent;
	using fusion::ui::SceneGraph;
	using fusion::ui::UiHost;
	using fusion::ui::GraphicsContext;
	using fusion::ui::HostCallbacks;

	class GalleryHost final : public fusion::ui::UiHost {
	public:
		GalleryHost(fusion::ui::GraphicsContext graphics, fusion::ui::HostCallbacks callbacks)
			: UiHost(graphics, std::move(callbacks)),
			  dwriteFactory_(graphics.dwriteFactory),
			  d2dFactory_(graphics.d2dFactory) {
			CreateFormats();
			// InitializeScene() = BuildScene() + RebuildSceneGraph()，后者会按 components_ 重建场景图，
			// 把 BuildScene 期间设置的 lane 冲掉，所以场景放到它之后搭。
			InitializeScene();
			BuildGallery();
		}

		// 先把页内控件还回场景再析构：ProgressBar/Spinner 这类组件持有指向基类对象的指针。
		~GalleryHost() override {
			ClearPage();
		}

		int PageCount() const {
			return static_cast<int>(std::size(kPageNames));
		}

		int CurrentPage() const {
			return currentPage_;
		}

		const wchar_t* CurrentPageName() const {
			return PageName(currentPage_);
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
					SetSceneComponentVisible(id, false);
				}
			}
			currentPage_ = index;
			for (const auto& id : pageIdsByPage_[page]) {
				SetSceneComponentVisible(id, true);
			}
			pageIds_ = pageIdsByPage_[page];
			// 切页要重置滚动进度：每页内容高度不同，沿用上一页的偏移会让新页
			// 整块滚出视区（用户视角就是"切过去什么都没有"）。
			ResetRightCardScroll();
		}

		// 预热：第一帧呈现之前，把每一页都真画一遍，让各页控件都留下命令列表缓存。
		// 之后切页才是真的"只切显隐"——否则首次访问某页时那些控件还没画过，
		// 只能各录一次（读数 8/15 就是这么来的）。
		// 这些预热帧只录制、不呈现，用户看不到闪烁。
		bool WarmupPending() const override {
			return !warmupFinished_;
		}

		bool PrepareWarmupPass() override {
			if (warmupPage_ >= PageCount()) {
				return false;
			}
			ShowPage(warmupPage_);
			++warmupPage_;
			return true;
		}

		void FinishWarmup() override {
			ShowPage(0);
			warmupPage_ = PageCount();
			warmupFinished_ = true;
		}

	protected:
		void BuildScene() override {
		}

	private:
		// 一个页面的控件：标题 / 摘要 / 分类内容 / 代码提示。
		void BuildPageContents(int index) {
			buildingPage_ = index;
			pageIds_.clear();
			AddPage(L"title", std::make_unique<gd::TextBlock>(PageName(index), dwriteFactory_, titleFormat_, textColor_), 40.0f, false);
			AddPage(L"summary", std::make_unique<gd::TextBlock>(kPageSummaries[static_cast<size_t>(index)], dwriteFactory_, captionFormat_, mutedTextColor_), 30.0f, false);
			BuildControlPage(index);
			AddPage(L"code", std::make_unique<gd::TextBlock>(CodeForPage(index), dwriteFactory_, captionFormat_, mutedTextColor_), 54.0f, false);
			buildingPage_ = -1;
		}

		// 与 WinUI Gallery 的 17 个分类一一对应。
		static constexpr const wchar_t* kPageNames[] = {
			L"Home",
			L"Design guidance",
			L"Accessibility",
			L"All samples",
			L"Basic input",
			L"Collections",
			L"Date & time",
			L"Dialogs & flyouts",
			L"Layout",
			L"Media",
			L"Menus & toolbars",
			L"Motion",
			L"Navigation",
			L"Scrolling",
			L"Status & info",
			L"Styles",
			L"System",
		};

		static constexpr const wchar_t* kPageSummaries[] = {
			L"全部控件总览：文本、按钮、输入、集合、反馈、排版、媒体。",
			L"文本与排版：TextBlock / Badge / Separator / Avatar。",
			L"键盘可达：Checkbox / RadioButton / Switch / ToggleButton。",
			L"全部分类：一页看完控件家族的分布。",
			L"基础输入：Button / ImageButton / Checkbox / Switch / Slider / TextInput。",
			L"集合控件：ListBox / ComboBox / ChipStrip / Tabs / Table。",
			L"值选择：Slider / Knob / ComboBox / Switch。",
			L"对话框与浮出层：Button / ToggleButton / ExpandableNote。",
			L"布局：Separator / ExpandableNote / TextBlock / ImageFrame。",
			L"媒体：ImageFrame / ImageButton / Avatar / Spinner。",
			L"菜单工具栏：ListBox / Button / Separator / ChipStrip。",
			L"动效：Spinner / ProgressBar / Switch / Knob。",
			L"导航：Tabs / ListBox / Button。",
			L"滚动：ExpandableNote / TextInput 多行 / ListBox。",
			L"状态与信息：Badge / ProgressBar / Spinner / Avatar。",
			L"样式：TextBlock / Button / ToggleButton / Switch。",
			L"系统：Slider / Knob / Switch / Checkbox。",
		};

		static const wchar_t* PageName(int index) {
			if (index < 0 || index >= static_cast<int>(std::size(kPageNames))) {
				return L"";
			}
			return kPageNames[index];
		}

		void BuildGallery() {
			auto leftCard = std::make_unique<gd::ScrollArea>(surfaceColor_, outlineColor_, accentColor_, accentSoftColor_);
			leftCard->bounds = D2D1::RectF(0.0f, 0.0f, gd::kCardWidth, 540.0f);
			leftCard->zIndex = 0;
			gd::ScrollArea* leftRaw = leftCard.get();
			AddSceneComponent("gallery.nav.card", std::move(leftCard), SceneGraph::Lane::Floating, false);

			auto rightCard = std::make_unique<gd::ScrollArea>(surfaceColor_, outlineColor_, accentColor_, accentSoftColor_);
			rightCard->bounds = D2D1::RectF(0.0f, 0.0f, gd::kCardWidth, 540.0f);
			rightCard->zIndex = 0;
			gd::ScrollArea* rightRaw = rightCard.get();
			AddSceneComponent("gallery.page.card", std::move(rightCard), SceneGraph::Lane::Floating, false);

			SetCardSurfaces(leftRaw, rightRaw);
			// 侧栏定宽 300，内容卡铺满右侧（不要留黑边）。
			SetCardLayout(300.0f);
			SetRootLayout(std::make_unique<fusion::ui::VerticalStackLayout>(20.0f, 8.0f));
			SetCacheDiagnostics(true);

			// ---- 左栏：全部用真实控件拼出来 ----
			AddNav(L"brand", std::make_unique<gd::TextBlock>(L"控件画廊", dwriteFactory_, titleFormat_, textColor_), 36.0f, false);
			AddNav(L"hint", std::make_unique<gd::TextBlock>(L"选一个分类，右侧看全部控件实例。", dwriteFactory_, captionFormat_, mutedTextColor_), 28.0f, false);
			// 高度要和 demo 的单行输入框对齐（label 18 + 文字行 + 横向滚动条带子）：
			// 56 的时候内容区只剩 24px，滚动条一带上来文字就被裁掉下半截。
			AddNav(L"search", std::make_unique<gd::TextInput>(L"搜索", L"搜索控件…", L"", dwriteFactory_, fieldFormat_, surfaceColor_, outlineColor_, textColor_, mutedTextColor_, accentColor_, false,
				[this](std::wstring_view) { Note(L"search changed"); }), 64.0f, true);

			std::vector<std::wstring> items;
			items.reserve(std::size(kPageNames));
			for (const auto* name : kPageNames) {
				items.emplace_back(name);
			}
			auto nav = std::make_unique<gd::ListBox>(std::move(items), dwriteFactory_, bodyFormat_,
				surfaceColor_, accentColor_, outlineColor_, textColor_,
				[this](std::wstring_view name) {
					for (int i = 0; i < PageCount(); ++i) {
						if (name == kPageNames[static_cast<size_t>(i)]) {
							if (pageRequest_) {
								pageRequest_(i);
							}
							else {
								ShowPage(i);
							}
							return;
						}
					}
				});
			nav->bounds = D2D1::RectF(0.0f, 0.0f, gd::kCardWidth - 48.0f, 470.0f);
			nav->zIndex = 3;
			AddNav(L"list", std::move(nav), 470.0f, true);
			AddNav(L"settings", std::make_unique<gd::Button>(L"Settings", dwriteFactory_, bodyFormat_, accentColor_, surfaceAltColor_, outlineColor_, textColor_,
				[this]() { Note(L"settings clicked"); }, false), 42.0f, true);

			pageIdsByPage_.resize(static_cast<size_t>(PageCount()));
			pageBuilt_.assign(static_cast<size_t>(PageCount()), false);
			ShowPage(0);
		}
		void ClearPage() {
			// 所有已构建页面的控件都要还回场景再析构（退出时一次性清空）。
			for (auto& ids : pageIdsByPage_) {
				for (const auto& id : ids) {
					RemoveSceneComponentById(id);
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
			AddSceneComponent(key, std::move(component), SceneGraph::Lane::LeftCard, focusable);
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
			AddSceneComponent(key, std::move(component), SceneGraph::Lane::RightCard, focusable);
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

		static const wchar_t* CodeForPage(int index) {
			switch (index) {
			case 0: return L"全部控件：TextBlock / Badge / Separator / Button / ToggleButton / ImageButton / Checkbox / RadioButton / Switch / Slider / Knob / ProgressBar / Spinner / TextInput / ComboBox / ListBox / ChipStrip / Tabs / Table / Avatar / ImageFrame / ExpandableNote";
			case 1: return L"TextBlock(text, factory, format, color); Badge(text, factory, format, accent, textColor); Separator(factory, format, outline, muted, label)";
			case 2: return L"Checkbox(...) / RadioButton(..., sharedValue, ownValue, onChanged) / Switch(...) / ToggleButton(...)";
			case 3: return L"ListBox 一行 = 一个分类；点分类切换到对应页面。";
			case 4: return L"Button(text, factory, format, accent, alt, outline, textColor, onClick, primary)";
			case 5: return L"ListBox(items, ...) / Tabs(items, ...) / Table(headers, rows, ...)";
			case 6: return L"Slider(label, ...) / Knob(label, ...) / ComboBox(items, ...)";
			case 7: return L"ToggleButton(text, ..., onChanged) / ExpandableNote(title, body, ...)";
			case 8: return L"Separator(factory, format, outline, muted, L\"分组\") / ExpandableNote(...)";
			case 9: return L"ImageFrame(outline, accent, surface) / Avatar(initials, ...)";
			case 10: return L"ListBox(items, ...) / Separator(...) / ChipStrip(...)";
			case 11: return L"Spinner(d2dFactory, accent, track, stroke) / ProgressBar(label, ...)";
			case 12: return L"Tabs(items, ..., onChanged)";
			case 13: return L"TextInput(..., multiline=true)";
			case 14: return L"Badge(text, ...) / Spinner(...) / Avatar(...)";
			case 15: return L"ToggleButton(...) / Switch(...)";
			case 16: return L"Slider(...) / Knob(...) / Switch(...)";
			default: return L"";
			}
		}

		void BuildControlPage(int index) {
			switch (index) {
			case 0: {
				// 总览：每个控件都摆一个实例。
				AddPage(L"t", std::make_unique<gd::TextBlock>(L"TextBlock：分段样式、对齐、自动换行。", dwriteFactory_, bodyFormat_, textColor_), 34.0f, false);
				AddPage(L"badge", std::make_unique<gd::Badge>(L"New", dwriteFactory_, captionFormat_, accentColor_, textColor_), 26.0f, false);
				AddPage(L"sep1", std::make_unique<gd::Separator>(dwriteFactory_, captionFormat_, outlineColor_, mutedTextColor_, L"基础控件"), 26.0f, false);
				AddPage(L"btn1", std::make_unique<gd::Button>(L"Primary", dwriteFactory_, bodyFormat_, accentColor_, surfaceAltColor_, outlineColor_, surfaceColor_, [this]() { Note(L"primary clicked"); }, true), 44.0f, true);
				AddPage(L"btn2", std::make_unique<gd::Button>(L"Secondary", dwriteFactory_, bodyFormat_, accentColor_, surfaceAltColor_, outlineColor_, textColor_, [this]() { Note(L"secondary clicked"); }, false), 44.0f, true);
				AddPage(L"toggle", std::make_unique<gd::ToggleButton>(L"ToggleButton", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, false, [this](bool v) { Note(v ? L"toggle on" : L"toggle off"); }), 40.0f, true);
				AddPage(L"ib", std::make_unique<gd::ImageButton>(L"ImageButton", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, [this]() { Note(L"image button clicked"); }), 44.0f, true);
				AddPage(L"cb", std::make_unique<gd::Checkbox>(L"Checkbox", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, true, [this](bool v) { Note(v ? L"checkbox on" : L"checkbox off"); }), 34.0f, true);
				auto shared = std::make_shared<fusion::ui::Property<int>>(0);
				AddPage(L"r0", std::make_unique<gd::RadioButton>(L"RadioButton A", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, shared, 0, [this](int) { Note(L"radio A"); }), 34.0f, true);
				AddPage(L"r1", std::make_unique<gd::RadioButton>(L"RadioButton B", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, shared, 1, [this](int) { Note(L"radio B"); }), 34.0f, true);
				AddPage(L"switch", std::make_unique<gd::Switch>(L"Switch", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, true, [this](bool v) { Note(v ? L"switch on" : L"switch off"); }), 34.0f, true);
				AddPage(L"slider", std::make_unique<gd::Slider>(L"Slider", dwriteFactory_, captionFormat_, surfaceAltColor_, accentColor_, textColor_, outlineColor_, 0.4f, [this](float) { Note(L"slider"); }), 52.0f, true);
				AddPage(L"knob", std::make_unique<gd::Knob>(L"Knob", dwriteFactory_, captionFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, 0.5f, [this](float) { Note(L"knob"); }), 92.0f, true);
				{
					auto staticBar = std::make_unique<gd::ProgressBar>(L"ProgressBar（静态 42%）", dwriteFactory_, captionFormat_, surfaceAltColor_, accentColor_, textColor_, nullptr);
					staticBar->SetValue(0.42f);
					AddPage(L"progress_static", std::move(staticBar), 50.0f, false);
				}
				AddPage(L"progress", std::make_unique<gd::ProgressBar>(L"ProgressBar（动态动画）", dwriteFactory_, captionFormat_, surfaceAltColor_, accentColor_, textColor_, ProgressAnimation()), 50.0f, false);
				AddPage(L"spinner", std::make_unique<gd::Spinner>(d2dFactory_, accentColor_, outlineColor_), 36.0f, false);
				AddPage(L"sep2", std::make_unique<gd::Separator>(dwriteFactory_, captionFormat_, outlineColor_, mutedTextColor_, L"输入与集合"), 26.0f, false);
				AddPage(L"input", std::make_unique<gd::TextInput>(L"TextInput", L"单行输入…", L"Hello Fusion", dwriteFactory_, fieldFormat_, surfaceColor_, outlineColor_, textColor_, mutedTextColor_, accentColor_, false, [this](std::wstring_view) { Note(L"text input"); }), 60.0f, true);
				AddPage(L"memo", std::make_unique<gd::TextInput>(L"多行 TextInput", L"支持换行…", L"第一行\n第二行", dwriteFactory_, fieldFormat_, surfaceColor_, outlineColor_, textColor_, mutedTextColor_, accentColor_, true, [this](std::wstring_view) { Note(L"memo"); }), 132.0f, true);
				AddPage(L"combo", std::make_unique<gd::ComboBox>(std::vector<std::wstring>{L"ComboBox 一", L"ComboBox 二", L"ComboBox 三"}, dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, [this](std::wstring_view) { Note(L"combo"); }), 42.0f, true);
				AddPage(L"list", std::make_unique<gd::ListBox>(std::vector<std::wstring>{L"ListBox / Alpha", L"ListBox / Beta", L"ListBox / Gamma"}, dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, [this](std::wstring_view) { Note(L"listbox"); }), 112.0f, true);
				AddPage(L"chips", std::make_unique<gd::ChipStrip>(L"ChipStrip", dwriteFactory_, bodyFormat_, captionFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, std::vector<std::wstring>{L"C++20", L"Direct2D", L"Win32", L"TSF"}), 68.0f, false);
				AddPage(L"tabs", std::make_unique<gd::Tabs>(std::vector<std::wstring>{L"Tabs A", L"Tabs B", L"Tabs C"}, dwriteFactory_, bodyFormat_, accentColor_, outlineColor_, textColor_, mutedTextColor_, 0, [this](int) { Note(L"tab changed"); }), 42.0f, true);
				AddPage(L"table", std::make_unique<gd::Table>(std::vector<std::wstring>{L"控件", L"类型", L"状态"}, std::vector<std::vector<std::wstring>>{{L"Button", L"按下", L"就绪"}, {L"Switch", L"开关", L"开"}, {L"Tabs", L"切换", L"选中"}}, dwriteFactory_, captionFormat_, surfaceColor_, outlineColor_, textColor_, mutedTextColor_), 128.0f, false);
				AddPage(L"avatar", std::make_unique<gd::Avatar>(L"FU", dwriteFactory_, bodyFormat_, accentColor_, surfaceColor_, textColor_), 40.0f, false);
				AddPage(L"image", std::make_unique<gd::ImageFrame>(outlineColor_, accentColor_, surfaceAltColor_), 100.0f, false);
				AddPage(L"note", std::make_unique<gd::ExpandableNote>(L"ExpandableNote", L"可折叠说明：点标题展开/收起正文，适合放补充信息。", dwriteFactory_, bodyFormat_, captionFormat_, surfaceAltColor_, outlineColor_, textColor_, mutedTextColor_), 88.0f, true);
				break;
			}
			case 1: {
				AddPage(L"t1", std::make_unique<gd::TextBlock>(L"TextBlock：正文样式，自动换行。", dwriteFactory_, bodyFormat_, textColor_), 34.0f, false);
				AddPage(L"t2", std::make_unique<gd::TextBlock>(L"粗体 / 斜体 / 下划线由 styledRanges 逐段控制。", dwriteFactory_, bodyFormat_, textColor_), 32.0f, false);
				AddPage(L"badge", std::make_unique<gd::Badge>(L"Badge", dwriteFactory_, captionFormat_, accentColor_, textColor_), 26.0f, false);
				AddPage(L"sep", std::make_unique<gd::Separator>(dwriteFactory_, captionFormat_, outlineColor_, mutedTextColor_, L"Separator"), 26.0f, false);
				AddPage(L"avatar", std::make_unique<gd::Avatar>(L"UI", dwriteFactory_, bodyFormat_, accentColor_, surfaceColor_, textColor_), 40.0f, false);
				break;
			}
			case 2: {
				AddPage(L"cb", std::make_unique<gd::Checkbox>(L"Checkbox：开关型状态", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, true, [this](bool) { Note(L"checkbox"); }), 34.0f, true);
				auto shared = std::make_shared<fusion::ui::Property<int>>(0);
				AddPage(L"r0", std::make_unique<gd::RadioButton>(L"RadioButton A", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, shared, 0, [this](int) { Note(L"radio A"); }), 34.0f, true);
				AddPage(L"r1", std::make_unique<gd::RadioButton>(L"RadioButton B", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, shared, 1, [this](int) { Note(L"radio B"); }), 34.0f, true);
				AddPage(L"sw", std::make_unique<gd::Switch>(L"Switch：空格键也能切", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, true, [this](bool) { Note(L"switch"); }), 34.0f, true);
				AddPage(L"tg", std::make_unique<gd::ToggleButton>(L"ToggleButton", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, false, [this](bool) { Note(L"toggle"); }), 40.0f, true);
				AddPage(L"sp", std::make_unique<gd::Spinner>(d2dFactory_, accentColor_, outlineColor_), 36.0f, false);
				break;
			}
			case 3: {
				AddPage(L"list", std::make_unique<gd::ListBox>(std::vector<std::wstring>{L"基础输入", L"集合", L"日期时间", L"对话框", L"布局", L"媒体", L"动效", L"导航", L"滚动", L"状态", L"样式", L"系统"}, dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, [this](std::wstring_view) { Note(L"sample list"); }), 340.0f, true);
				AddPage(L"chips", std::make_unique<gd::ChipStrip>(L"分类", dwriteFactory_, bodyFormat_, captionFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, std::vector<std::wstring>{L"输入", L"集合", L"反馈", L"布局", L"媒体"}), 68.0f, false);
				AddPage(L"tabs", std::make_unique<gd::Tabs>(std::vector<std::wstring>{L"全部", L"最近", L"收藏"}, dwriteFactory_, bodyFormat_, accentColor_, outlineColor_, textColor_, mutedTextColor_, 0, [this](int) { Note(L"tab"); }), 42.0f, true);
				break;
			}
			case 4: {
				AddPage(L"b1", std::make_unique<gd::Button>(L"Primary", dwriteFactory_, bodyFormat_, accentColor_, surfaceAltColor_, outlineColor_, surfaceColor_, [this]() { Note(L"primary"); }, true), 44.0f, true);
				AddPage(L"b2", std::make_unique<gd::Button>(L"Secondary", dwriteFactory_, bodyFormat_, accentColor_, surfaceAltColor_, outlineColor_, textColor_, [this]() { Note(L"secondary"); }, false), 44.0f, true);
				AddPage(L"ib", std::make_unique<gd::ImageButton>(L"ImageButton", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, [this]() { Note(L"image button"); }), 44.0f, true);
				AddPage(L"cb", std::make_unique<gd::Checkbox>(L"Checkbox", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, true, [this](bool) { Note(L"checkbox"); }), 34.0f, true);
				AddPage(L"sw", std::make_unique<gd::Switch>(L"Switch", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, false, [this](bool) { Note(L"switch"); }), 34.0f, true);
				AddPage(L"sl", std::make_unique<gd::Slider>(L"Slider", dwriteFactory_, captionFormat_, surfaceAltColor_, accentColor_, textColor_, outlineColor_, 0.35f, [this](float) { Note(L"slider"); }), 52.0f, true);
				AddPage(L"ti", std::make_unique<gd::TextInput>(L"TextInput", L"在这里输入…", L"Hello Fusion", dwriteFactory_, fieldFormat_, surfaceColor_, outlineColor_, textColor_, mutedTextColor_, accentColor_, false, [this](std::wstring_view) { Note(L"input"); }), 60.0f, true);
				break;
			}
			case 5: {
				AddPage(L"list", std::make_unique<gd::ListBox>(std::vector<std::wstring>{L"Alpha", L"Beta", L"Gamma", L"Delta"}, dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, [this](std::wstring_view) { Note(L"listbox"); }), 140.0f, true);
				AddPage(L"combo", std::make_unique<gd::ComboBox>(std::vector<std::wstring>{L"选项一", L"选项二", L"选项三"}, dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, [this](std::wstring_view) { Note(L"combo"); }), 42.0f, true);
				AddPage(L"chips", std::make_unique<gd::ChipStrip>(L"ChipStrip", dwriteFactory_, bodyFormat_, captionFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, std::vector<std::wstring>{L"C++20", L"Direct2D", L"Win32", L"TSF"}), 68.0f, false);
				AddPage(L"tabs", std::make_unique<gd::Tabs>(std::vector<std::wstring>{L"列表", L"下拉", L"表格"}, dwriteFactory_, bodyFormat_, accentColor_, outlineColor_, textColor_, mutedTextColor_, 0, [this](int) { Note(L"tab"); }), 42.0f, true);
				AddPage(L"table", std::make_unique<gd::Table>(std::vector<std::wstring>{L"名称", L"数量"}, std::vector<std::vector<std::wstring>>{{L"ListBox", L"1"}, {L"Tabs", L"3"}, {L"Table", L"3"}}, dwriteFactory_, captionFormat_, surfaceColor_, outlineColor_, textColor_, mutedTextColor_), 120.0f, false);
				break;
			}
			case 6: {
				AddPage(L"sl", std::make_unique<gd::Slider>(L"日期范围", dwriteFactory_, captionFormat_, surfaceAltColor_, accentColor_, textColor_, outlineColor_, 0.5f, [this](float) { Note(L"slider"); }), 52.0f, true);
				AddPage(L"knob", std::make_unique<gd::Knob>(L"时间刻度", dwriteFactory_, captionFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, 0.5f, [this](float) { Note(L"knob"); }), 92.0f, true);
				AddPage(L"combo", std::make_unique<gd::ComboBox>(std::vector<std::wstring>{L"今天", L"本周", L"本月"}, dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, [this](std::wstring_view) { Note(L"combo"); }), 42.0f, true);
				AddPage(L"sw", std::make_unique<gd::Switch>(L"启用提醒", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, true, [this](bool) { Note(L"switch"); }), 34.0f, true);
				break;
			}
			case 7: {
				AddPage(L"b1", std::make_unique<gd::Button>(L"打开对话框", dwriteFactory_, bodyFormat_, accentColor_, surfaceAltColor_, outlineColor_, surfaceColor_, [this]() { Note(L"dialog"); }, true), 44.0f, true);
				AddPage(L"tg", std::make_unique<gd::ToggleButton>(L"固定浮出层", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, false, [this](bool) { Note(L"toggle"); }), 40.0f, true);
				AddPage(L"note", std::make_unique<gd::ExpandableNote>(L"浮出层说明", L"浮出层用于承载临时操作；关闭后焦点回到触发按钮。", dwriteFactory_, bodyFormat_, captionFormat_, surfaceAltColor_, outlineColor_, textColor_, mutedTextColor_), 88.0f, true);
				AddPage(L"badge", std::make_unique<gd::Badge>(L"Modal", dwriteFactory_, captionFormat_, accentColor_, textColor_), 26.0f, false);
				break;
			}
			case 8: {
				AddPage(L"sep", std::make_unique<gd::Separator>(dwriteFactory_, captionFormat_, outlineColor_, mutedTextColor_, L"分组"), 26.0f, false);
				AddPage(L"note", std::make_unique<gd::ExpandableNote>(L"布局说明", L"VerticalStackLayout 按控件高度堆叠，间距 20。", dwriteFactory_, bodyFormat_, captionFormat_, surfaceAltColor_, outlineColor_, textColor_, mutedTextColor_), 88.0f, true);
				AddPage(L"t", std::make_unique<gd::TextBlock>(L"内容区宽度自适应，卡片内部有 24 的内边距；卡片本身是 ScrollArea。", dwriteFactory_, bodyFormat_, textColor_), 34.0f, false);
				AddPage(L"image", std::make_unique<gd::ImageFrame>(outlineColor_, accentColor_, surfaceAltColor_), 100.0f, false);
				break;
			}
			case 9: {
				AddPage(L"image", std::make_unique<gd::ImageFrame>(outlineColor_, accentColor_, surfaceAltColor_), 110.0f, false);
				AddPage(L"ib", std::make_unique<gd::ImageButton>(L"播放", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, [this]() { Note(L"play"); }), 44.0f, true);
				AddPage(L"avatar", std::make_unique<gd::Avatar>(L"ME", dwriteFactory_, bodyFormat_, accentColor_, surfaceColor_, textColor_), 40.0f, false);
				AddPage(L"sp", std::make_unique<gd::Spinner>(d2dFactory_, accentColor_, outlineColor_), 36.0f, false);
				break;
			}
			case 10: {
				AddPage(L"list", std::make_unique<gd::ListBox>(std::vector<std::wstring>{L"文件", L"编辑", L"视图", L"帮助"}, dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, [this](std::wstring_view) { Note(L"menu"); }), 140.0f, true);
				AddPage(L"sep", std::make_unique<gd::Separator>(dwriteFactory_, captionFormat_, outlineColor_, mutedTextColor_, L""), 22.0f, false);
				AddPage(L"b1", std::make_unique<gd::Button>(L"命令", dwriteFactory_, bodyFormat_, accentColor_, surfaceAltColor_, outlineColor_, textColor_, [this]() { Note(L"command"); }, false), 44.0f, true);
				AddPage(L"chips", std::make_unique<gd::ChipStrip>(L"工具栏", dwriteFactory_, bodyFormat_, captionFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, std::vector<std::wstring>{L"新建", L"打开", L"保存"}), 68.0f, false);
				break;
			}
			case 11: {
				AddPage(L"sp", std::make_unique<gd::Spinner>(d2dFactory_, accentColor_, outlineColor_), 36.0f, false);
				AddPage(L"pb", std::make_unique<gd::ProgressBar>(L"动画进度（动态）", dwriteFactory_, captionFormat_, surfaceAltColor_, accentColor_, textColor_, ProgressAnimation()), 50.0f, false);
				{
					auto staticBar2 = std::make_unique<gd::ProgressBar>(L"静态进度 65%", dwriteFactory_, captionFormat_, surfaceAltColor_, accentColor_, textColor_, nullptr);
					staticBar2->SetValue(0.65f);
					AddPage(L"pb_static", std::move(staticBar2), 50.0f, false);
				}
				AddPage(L"sw", std::make_unique<gd::Switch>(L"启用动效", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, true, [this](bool) { Note(L"switch"); }), 34.0f, true);
				AddPage(L"knob", std::make_unique<gd::Knob>(L"动效强度", dwriteFactory_, captionFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, 0.5f, [this](float) { Note(L"knob"); }), 92.0f, true);
				break;
			}
			case 12: {
				AddPage(L"tabs", std::make_unique<gd::Tabs>(std::vector<std::wstring>{L"首页", L"设置", L"关于"}, dwriteFactory_, bodyFormat_, accentColor_, outlineColor_, textColor_, mutedTextColor_, 0, [this](int) { Note(L"tab"); }), 42.0f, true);
				AddPage(L"list", std::make_unique<gd::ListBox>(std::vector<std::wstring>{L"Home", L"Settings", L"About"}, dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, [this](std::wstring_view) { Note(L"nav"); }), 108.0f, true);
				AddPage(L"b1", std::make_unique<gd::Button>(L"返回上一页", dwriteFactory_, bodyFormat_, accentColor_, surfaceAltColor_, outlineColor_, textColor_, [this]() { Note(L"back"); }, false), 44.0f, true);
				break;
			}
			case 13: {
				AddPage(L"note", std::make_unique<gd::ExpandableNote>(L"滚动说明", L"ScrollArea 负责裁剪与滚动条；内容高度由布局给出。", dwriteFactory_, bodyFormat_, captionFormat_, surfaceAltColor_, outlineColor_, textColor_, mutedTextColor_), 88.0f, true);
				AddPage(L"memo", std::make_unique<gd::TextInput>(L"多行输入", L"支持换行与内部滚动…", L"第一行\n第二行\n第三行", dwriteFactory_, fieldFormat_, surfaceColor_, outlineColor_, textColor_, mutedTextColor_, accentColor_, true, [this](std::wstring_view) { Note(L"memo"); }), 132.0f, true);
				AddPage(L"list", std::make_unique<gd::ListBox>(std::vector<std::wstring>{L"第一项", L"第二项", L"第三项", L"第四项", L"第五项"}, dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, [this](std::wstring_view) { Note(L"listbox"); }), 160.0f, true);
				break;
			}
			case 14: {
				AddPage(L"badge", std::make_unique<gd::Badge>(L"Ready", dwriteFactory_, captionFormat_, accentColor_, textColor_), 26.0f, false);
				AddPage(L"pb", std::make_unique<gd::ProgressBar>(L"处理中（动态）", dwriteFactory_, captionFormat_, surfaceAltColor_, accentColor_, textColor_, ProgressAnimation()), 50.0f, false);
				AddPage(L"sp", std::make_unique<gd::Spinner>(d2dFactory_, accentColor_, outlineColor_), 36.0f, false);
				AddPage(L"avatar", std::make_unique<gd::Avatar>(L"OK", dwriteFactory_, bodyFormat_, accentColor_, surfaceColor_, textColor_), 40.0f, false);
				break;
			}
			case 15: {
				AddPage(L"t", std::make_unique<gd::TextBlock>(L"标题样式：Segoe UI Semibold 24。", dwriteFactory_, bodyFormat_, textColor_), 34.0f, false);
				AddPage(L"b1", std::make_unique<gd::Button>(L"Primary", dwriteFactory_, bodyFormat_, accentColor_, surfaceAltColor_, outlineColor_, surfaceColor_, [this]() { Note(L"primary"); }, true), 44.0f, true);
				AddPage(L"tg", std::make_unique<gd::ToggleButton>(L"ToggleButton", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, false, [this](bool) { Note(L"toggle"); }), 40.0f, true);
				AddPage(L"sw", std::make_unique<gd::Switch>(L"Switch", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, true, [this](bool) { Note(L"switch"); }), 34.0f, true);
				break;
			}
			default: {
				AddPage(L"sl", std::make_unique<gd::Slider>(L"Slider", dwriteFactory_, captionFormat_, surfaceAltColor_, accentColor_, textColor_, outlineColor_, 0.35f, [this](float) { Note(L"slider"); }), 52.0f, true);
				AddPage(L"knob", std::make_unique<gd::Knob>(L"Knob", dwriteFactory_, captionFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, 0.5f, [this](float) { Note(L"knob"); }), 92.0f, true);
				AddPage(L"sw", std::make_unique<gd::Switch>(L"Switch", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, false, [this](bool) { Note(L"switch"); }), 34.0f, true);
				AddPage(L"cb", std::make_unique<gd::Checkbox>(L"Checkbox", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, true, [this](bool) { Note(L"checkbox"); }), 34.0f, true);
				AddPage(L"table", std::make_unique<gd::Table>(std::vector<std::wstring>{L"系统项", L"值"}, std::vector<std::vector<std::wstring>>{{L"DPI", L"192"}, {L"主题", L"Light"}}, dwriteFactory_, captionFormat_, surfaceColor_, outlineColor_, textColor_, mutedTextColor_), 100.0f, false);
				break;
			}
			}
		}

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

		const D2D1_COLOR_F surfaceColor_ = gd::MakeColor(1.0f, 1.0f, 1.0f, 1.0f);
		const D2D1_COLOR_F surfaceAltColor_ = gd::MakeColor(0.964f, 0.965f, 0.973f, 1.0f);
		const D2D1_COLOR_F outlineColor_ = gd::MakeColor(0.89f, 0.89f, 0.91f, 1.0f);
		const D2D1_COLOR_F accentColor_ = gd::MakeColor(0.106f, 0.165f, 0.325f, 1.0f);
		const D2D1_COLOR_F accentSoftColor_ = gd::MakeColor(0.106f, 0.165f, 0.325f, 0.14f);
		const D2D1_COLOR_F textColor_ = gd::MakeColor(0.09f, 0.09f, 0.11f, 1.0f);
		const D2D1_COLOR_F mutedTextColor_ = gd::MakeColor(0.45f, 0.45f, 0.50f, 1.0f);
	};

}
