#pragma once

// 控件画廊：WinUI Gallery 风格的自绘侧栏 + 真实控件内容区。
//
// 左栏（WinUiSidebar）负责导航外观与点击，右侧是一张真实的 ScrollArea 卡片，
// 页内容全部由本库的控件（TextBlock/Button/TextInput/ListBox/...）组成。

#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gallery/winui_gallery_view.hpp"
#include "ui/native_ui.hpp"

namespace gallery {

	namespace gd = fusion::ui::detail;
	using Microsoft::WRL::ComPtr;
	using fusion::ui::UIComponent;
	using fusion::ui::SceneGraph;
	using fusion::ui::DemoUiHost;
	using fusion::ui::GraphicsContext;
	using fusion::ui::HostCallbacks;

	class GalleryHost final : public fusion::ui::DemoUiHost {
	public:
		GalleryHost(fusion::ui::GraphicsContext graphics, fusion::ui::HostCallbacks callbacks)
			: DemoUiHost(graphics, std::move(callbacks)),
			  dwriteFactory_(graphics.dwriteFactory) {
			CreateFormats();
			// InitializeScene() = BuildScene() + RebuildSceneGraph()，后者会按 components_ 重建场景图，
			// 把 BuildScene 期间设置的 lane 冲掉，所以场景放到它之后搭。
			InitializeScene();
			BuildGallery();
		}

		// 先把页内控件还回场景再析构：ProgressBar 这类组件持有指向基类动画对象的指针。
		~GalleryHost() override {
			ClearPage();
		}

		int PageCount() const {
			return static_cast<int>(std::size(kPages));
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

		int NavItemCount() const {
			return static_cast<int>(std::size(kNavItems));
		}

		WinUiSidebar* Sidebar() const {
			return sidebar_;
		}

		void ShowPage(int index) {
			{ static std::ofstream trace("D:/contribute/fusion_window/artifacts/log/gallery_trace.txt", std::ios::app); trace << "ShowPage " << index << "\n"; trace.flush(); }
			if (index < 0 || index >= PageCount()) {
				return;
			}
			ClearPage();
			currentPage_ = index;
			if (sidebar_) {
				sidebar_->SetSelected(index);
			}

			const PageSpec& spec = kPages[static_cast<size_t>(index)];
			AddPage(L"title", std::make_unique<gd::TextBlock>(PageName(index), dwriteFactory_, titleFormat_, textColor_), 40.0f, false);
			AddPage(L"summary", std::make_unique<gd::TextBlock>(spec.summary, dwriteFactory_, captionFormat_, mutedTextColor_), 30.0f, false);
			BuildControlPage(index);
			AddPage(L"code", std::make_unique<gd::TextBlock>(CodeForPage(index), dwriteFactory_, captionFormat_, mutedTextColor_), 54.0f, false);
		}

	protected:
		void BuildScene() override {
		}

	private:
		struct PageSpec {
			const wchar_t* summary;
		};

		struct FontKey {
			float size;
			int weight;

			bool operator<(const FontKey& other) const {
				if (size != other.size) {
					return size < other.size;
				}
				return weight < other.weight;
			}
		};

		// 与 WinUiSidebar 的导航项一一对应。
		static constexpr PageSpec kPages[] = {
			{ L"精选控件一览：按钮、滑杆、输入框、旋钮。" },
			{ L"文本、图片等设计基础元素的用法。" },
			{ L"键盘可达性与状态反馈控件。" },
			{ L"全部样本：列表、下拉、标签串。" },
			{ L"基础输入控件：按钮、复选、滑杆、输入框。" },
			{ L"集合控件：列表与标签串。" },
			{ L"日期时间与值选择控件。" },
			{ L"对话框与浮出层用到的按钮和可折叠说明。" },
			{ L"布局相关的可折叠说明与文本块。" },
			{ L"媒体控件：图片框与图标按钮。" },
			{ L"菜单工具栏风格的列表与按钮。" },
			{ L"动效：进度条与旋钮。" },
			{ L"导航：列表与标签串。" },
			{ L"滚动：可折叠说明与长列表。" },
			{ L"状态与信息：进度条与文本块。" },
			{ L"样式：文本、按钮、图标按钮。" },
			{ L"系统：滑杆、旋钮、复选。" },
		};

		static const wchar_t* PageName(int index) {
			if (index < 0 || index >= static_cast<int>(std::size(kNavItems))) {
				return L"";
			}
			return kNavItems[index].label;
		}

		void BuildGallery() {
			// 左卡片只做占位（单栏模式下会被隐藏），右卡片是真正的内容卡。
			const D2D1_COLOR_F clear = gd::MakeColor(0.0f, 0.0f, 0.0f, 0.0f);
			auto placeholder = std::make_unique<gd::ScrollArea>(clear, clear, clear, clear);
			placeholder->bounds = D2D1::RectF(0.0f, 0.0f, 1.0f, 1.0f);
			placeholder->zIndex = -3;
			placeholder->visible = false;
			auto* placeholderRaw = placeholder.get();
			AddSceneComponent("gallery.left.placeholder", std::move(placeholder), SceneGraph::Lane::Floating, false);

			auto content = std::make_unique<gd::ScrollArea>(surfaceColor_, outlineColor_, accentColor_, accentSoftColor_);
			content->bounds = D2D1::RectF(0.0f, 0.0f, gd::kCardWidth, 540.0f);
			content->zIndex = 0;
			auto* contentRaw = content.get();
			AddSceneComponent("gallery.content.card", std::move(content), SceneGraph::Lane::Floating, false);

			SetCardSurfaces(placeholderRaw, contentRaw);
			SetContentLayout(true, 256.0f);
			SetRootLayout(std::make_unique<fusion::ui::VerticalStackLayout>(24.0f, 8.0f));

			auto sidebar = std::make_unique<WinUiSidebar>(dwriteFactory_);
			sidebar_ = sidebar.get();
			sidebar->zIndex = -1;
			sidebar->SetNavigateHandler([this](int index) { ShowPage(index); });
			sidebar->SetSelected(0);
			AddSceneComponent("gallery.sidebar", std::move(sidebar), SceneGraph::Lane::Floating, false);

			SetCacheDiagnostics(false);
			ShowPage(0);
		}

		void ClearPage() {
			for (const auto& id : pageIds_) {
				RemoveSceneComponentById(id);
			}
			pageIds_.clear();
		}

		void AddPage(const wchar_t* id, std::unique_ptr<UIComponent> component, float height, bool focusable) {
			component->bounds = D2D1::RectF(0.0f, 0.0f, gd::kCardWidth - 48.0f, height);
			component->zIndex = 1;
			std::string key = "gallery.page." + std::to_string(pageSeq_++) + "." + ToAscii(id);
			AddSceneComponent(key, std::move(component), SceneGraph::Lane::RightCard, focusable);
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
			make(26.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, titleFormat_);
			make(13.0f, DWRITE_FONT_WEIGHT_NORMAL, bodyFormat_);
			make(12.0f, DWRITE_FONT_WEIGHT_NORMAL, captionFormat_);
		}

		static const wchar_t* CodeForPage(int index) {
			switch (index) {
			case 0: return L"Button(text, factory, format, accent, alt, outline, textColor, onClick, primary)";
			case 1: return L"TextBlock(text, factory, format, color)";
			case 2: return L"Checkbox(text, factory, format, surface, accent, textColor, outline, value, onChanged)";
			case 3: return L"ListBox(items, factory, format, surface, accent, outline, textColor, onChanged)";
			case 4: return L"Slider(label, factory, format, surface, accent, textColor, outline, value, onChanged)";
			case 5: return L"ChipStrip(label, factory, format, captionFormat, surface, accent, outline, textColor, items)";
			case 6: return L"ComboBox(items, factory, format, surface, accent, outline, textColor, onChanged)";
			case 7: return L"ExpandableNote(title, body, ...)";
			case 8: return L"ExpandableNote(title, body, factory, bodyFormat, captionFormat, ...)";
			case 9: return L"ImageFrame(outline, accent, surface)";
			case 10: return L"ListBox(items, factory, format, ...)";
			case 11: return L"ProgressBar(label, factory, format, surface, accent, textColor, animation)";
			case 12: return L"ChipStrip(label, factory, ...)";
			case 13: return L"ScrollArea(fill, outline, thumb, track)";
			case 14: return L"ProgressBar(label, factory, format, ..., animation)";
			case 15: return L"TextBlock(text, factory, format, color)";
			case 16: return L"Knob(label, factory, format, surface, accent, outline, textColor, value, onChanged)";
			default: return L"";
			}
		}

		void BuildControlPage(int index) {
			switch (index) {
			case 0: {
				AddPage(L"btn", std::make_unique<gd::Button>(L"Primary", dwriteFactory_, bodyFormat_, accentColor_, surfaceAltColor_, outlineColor_, surfaceColor_, []() {}, true), 46.0f, true);
				AddPage(L"sl", std::make_unique<gd::Slider>(L"滑杆", dwriteFactory_, captionFormat_, surfaceAltColor_, accentColor_, textColor_, outlineColor_, 0.35f, [](float) {}), 56.0f, true);
				AddPage(L"ti", std::make_unique<gd::TextInput>(L"单行输入", L"在这里输入…", L"Hello Fusion", dwriteFactory_, bodyFormat_, surfaceColor_, outlineColor_, textColor_, mutedTextColor_, accentSoftColor_, false, [](std::wstring_view) {}), 64.0f, true);
				AddPage(L"knob", std::make_unique<gd::Knob>(L"旋钮", dwriteFactory_, captionFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, 0.5f, [](float) {}), 96.0f, true);
				break;
			}
			case 1: {
				AddPage(L"tb", std::make_unique<gd::TextBlock>(L"这是一段 TextBlock：默认左对齐、可换行。", dwriteFactory_, bodyFormat_, textColor_), 48.0f, false);
				AddPage(L"tb2", std::make_unique<gd::TextBlock>(L"粗体 / 斜体 / 下划线由 styledRanges 逐段控制。", dwriteFactory_, bodyFormat_, textColor_), 40.0f, false);
				AddPage(L"if", std::make_unique<gd::ImageFrame>(outlineColor_, accentColor_, surfaceAltColor_), 120.0f, false);
				break;
			}
			case 2: {
				AddPage(L"cb", std::make_unique<gd::Checkbox>(L"启用某某选项", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, true, [](bool) {}), 36.0f, true);
				auto selected = std::make_shared<fusion::ui::Property<int>>(0);
				AddPage(L"r0", std::make_unique<gd::RadioButton>(L"选项 A", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, selected, 0, [](int) {}), 36.0f, true);
				AddPage(L"r1", std::make_unique<gd::RadioButton>(L"选项 B", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, selected, 1, [](int) {}), 36.0f, true);
				AddPage(L"pb", std::make_unique<gd::ProgressBar>(L"动画进度", dwriteFactory_, captionFormat_, surfaceAltColor_, accentColor_, textColor_, ProgressAnimation()), 56.0f, false);
				break;
			}
			case 3: {
				AddPage(L"lb", std::make_unique<gd::ListBox>(std::vector<std::wstring>{L"Alpha", L"Beta", L"Gamma", L"Delta"}, dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, [](std::wstring_view) {}), 132.0f, true);
				AddPage(L"combo", std::make_unique<gd::ComboBox>(std::vector<std::wstring>{L"选项一", L"选项二", L"选项三"}, dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, [](std::wstring_view) {}), 44.0f, true);
				AddPage(L"cs", std::make_unique<gd::ChipStrip>(L"标签", dwriteFactory_, bodyFormat_, captionFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, std::vector<std::wstring>{L"C++20", L"Direct2D", L"Win32", L"TSF"}), 72.0f, false);
				break;
			}
			case 4: {
				AddPage(L"btn1", std::make_unique<gd::Button>(L"Primary", dwriteFactory_, bodyFormat_, accentColor_, surfaceAltColor_, outlineColor_, surfaceColor_, []() {}, true), 46.0f, true);
				AddPage(L"btn2", std::make_unique<gd::Button>(L"Secondary", dwriteFactory_, bodyFormat_, accentColor_, surfaceAltColor_, outlineColor_, textColor_, []() {}, false), 46.0f, true);
				AddPage(L"cb", std::make_unique<gd::Checkbox>(L"启用某某选项", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, true, [](bool) {}), 36.0f, true);
				AddPage(L"ti", std::make_unique<gd::TextInput>(L"单行输入", L"在这里输入…", L"Hello Fusion", dwriteFactory_, bodyFormat_, surfaceColor_, outlineColor_, textColor_, mutedTextColor_, accentSoftColor_, false, [](std::wstring_view) {}), 64.0f, true);
				break;
			}
			case 5: {
				AddPage(L"lb", std::make_unique<gd::ListBox>(std::vector<std::wstring>{L"Alpha", L"Beta", L"Gamma", L"Delta"}, dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, [](std::wstring_view) {}), 132.0f, true);
				AddPage(L"cs", std::make_unique<gd::ChipStrip>(L"标签", dwriteFactory_, bodyFormat_, captionFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, std::vector<std::wstring>{L"C++20", L"Direct2D", L"Win32", L"TSF"}), 72.0f, false);
				break;
			}
			case 6: {
				AddPage(L"combo", std::make_unique<gd::ComboBox>(std::vector<std::wstring>{L"选项一", L"选项二", L"选项三"}, dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, [](std::wstring_view) {}), 44.0f, true);
				AddPage(L"knob", std::make_unique<gd::Knob>(L"旋钮", dwriteFactory_, captionFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, 0.5f, [](float) {}), 96.0f, true);
				break;
			}
			case 7: {
				AddPage(L"btn", std::make_unique<gd::Button>(L"打开对话框", dwriteFactory_, bodyFormat_, accentColor_, surfaceAltColor_, outlineColor_, surfaceColor_, []() {}, true), 46.0f, true);
				AddPage(L"note", std::make_unique<gd::ExpandableNote>(L"点我展开", L"可折叠说明的正文：适合放代码示例或补充信息。", dwriteFactory_, bodyFormat_, captionFormat_, surfaceAltColor_, outlineColor_, textColor_, mutedTextColor_), 92.0f, true);
				break;
			}
			case 8: {
				AddPage(L"note", std::make_unique<gd::ExpandableNote>(L"布局说明", L"VerticalStackLayout 按控件高度堆叠，间距 24。", dwriteFactory_, bodyFormat_, captionFormat_, surfaceAltColor_, outlineColor_, textColor_, mutedTextColor_), 92.0f, true);
				AddPage(L"tb", std::make_unique<gd::TextBlock>(L"内容区宽度自适应，卡片内部有 24 的内边距。", dwriteFactory_, bodyFormat_, textColor_), 48.0f, false);
				break;
			}
			case 9: {
				AddPage(L"if", std::make_unique<gd::ImageFrame>(outlineColor_, accentColor_, surfaceAltColor_), 120.0f, false);
				AddPage(L"ib", std::make_unique<gd::ImageButton>(L"Image button", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, []() {}), 46.0f, true);
				break;
			}
			case 10: {
				AddPage(L"lb", std::make_unique<gd::ListBox>(std::vector<std::wstring>{L"文件", L"编辑", L"视图", L"帮助"}, dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, [](std::wstring_view) {}), 132.0f, true);
				AddPage(L"btn", std::make_unique<gd::Button>(L"命令", dwriteFactory_, bodyFormat_, accentColor_, surfaceAltColor_, outlineColor_, textColor_, []() {}, false), 46.0f, true);
				break;
			}
			case 11: {
				AddPage(L"pb", std::make_unique<gd::ProgressBar>(L"动画进度", dwriteFactory_, captionFormat_, surfaceAltColor_, accentColor_, textColor_, ProgressAnimation()), 56.0f, false);
				AddPage(L"knob", std::make_unique<gd::Knob>(L"旋钮", dwriteFactory_, captionFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, 0.5f, [](float) {}), 96.0f, true);
				break;
			}
			case 12: {
				AddPage(L"lb", std::make_unique<gd::ListBox>(std::vector<std::wstring>{L"Home", L"Settings", L"About"}, dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, [](std::wstring_view) {}), 108.0f, true);
				AddPage(L"cs", std::make_unique<gd::ChipStrip>(L"标签", dwriteFactory_, bodyFormat_, captionFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, std::vector<std::wstring>{L"页面 A", L"页面 B", L"页面 C"}), 72.0f, false);
				break;
			}
			case 13: {
				AddPage(L"note", std::make_unique<gd::ExpandableNote>(L"滚动说明", L"ScrollArea 负责裁剪与滚动条；内容高度由布局给出。", dwriteFactory_, bodyFormat_, captionFormat_, surfaceAltColor_, outlineColor_, textColor_, mutedTextColor_), 92.0f, true);
				AddPage(L"lb", std::make_unique<gd::ListBox>(std::vector<std::wstring>{L"第一项", L"第二项", L"第三项", L"第四项", L"第五项"}, dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, [](std::wstring_view) {}), 164.0f, true);
				break;
			}
			case 14: {
				AddPage(L"pb", std::make_unique<gd::ProgressBar>(L"动画进度", dwriteFactory_, captionFormat_, surfaceAltColor_, accentColor_, textColor_, ProgressAnimation()), 56.0f, false);
				AddPage(L"tb", std::make_unique<gd::TextBlock>(L"状态文本：一切就绪。", dwriteFactory_, bodyFormat_, textColor_), 40.0f, false);
				break;
			}
			case 15: {
				AddPage(L"tb", std::make_unique<gd::TextBlock>(L"标题样式：Segoe UI Semibold 26。", dwriteFactory_, bodyFormat_, textColor_), 48.0f, false);
				AddPage(L"btn", std::make_unique<gd::Button>(L"Primary", dwriteFactory_, bodyFormat_, accentColor_, surfaceAltColor_, outlineColor_, surfaceColor_, []() {}, true), 46.0f, true);
				AddPage(L"ib", std::make_unique<gd::ImageButton>(L"Image button", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, []() {}), 46.0f, true);
				break;
			}
			case 16: {
				AddPage(L"sl", std::make_unique<gd::Slider>(L"滑杆", dwriteFactory_, captionFormat_, surfaceAltColor_, accentColor_, textColor_, outlineColor_, 0.35f, [](float) {}), 56.0f, true);
				AddPage(L"knob", std::make_unique<gd::Knob>(L"旋钮", dwriteFactory_, captionFormat_, surfaceColor_, accentColor_, outlineColor_, textColor_, 0.5f, [](float) {}), 96.0f, true);
				AddPage(L"cb", std::make_unique<gd::Checkbox>(L"启用某某选项", dwriteFactory_, bodyFormat_, surfaceColor_, accentColor_, textColor_, outlineColor_, true, [](bool) {}), 36.0f, true);
				break;
			}
			default:
				break;
			}
		}

		WinUiSidebar* sidebar_ = nullptr;
		std::vector<std::string> pageIds_;
		ComPtr<IDWriteFactory> dwriteFactory_;
		ComPtr<IDWriteTextFormat> titleFormat_;
		ComPtr<IDWriteTextFormat> bodyFormat_;
		ComPtr<IDWriteTextFormat> captionFormat_;
		int currentPage_ = 0;
		int pageSeq_ = 0;

		const D2D1_COLOR_F surfaceColor_ = gd::MakeColor(1.0f, 1.0f, 1.0f, 1.0f);
		const D2D1_COLOR_F surfaceAltColor_ = gd::MakeColor(0.964f, 0.965f, 0.973f, 1.0f);
		const D2D1_COLOR_F outlineColor_ = gd::MakeColor(0.89f, 0.89f, 0.91f, 1.0f);
		const D2D1_COLOR_F accentColor_ = gd::MakeColor(0.106f, 0.165f, 0.325f, 1.0f);
		const D2D1_COLOR_F accentSoftColor_ = gd::MakeColor(0.106f, 0.165f, 0.325f, 0.14f);
		const D2D1_COLOR_F textColor_ = gd::MakeColor(0.09f, 0.09f, 0.11f, 1.0f);
		const D2D1_COLOR_F mutedTextColor_ = gd::MakeColor(0.45f, 0.45f, 0.50f, 1.0f);
	};

}
