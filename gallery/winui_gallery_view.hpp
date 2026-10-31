#pragma once

// WinUI Gallery 风格的左侧导航（自绘）。右侧内容区由真实控件填充，见 gallery_scene.hpp。
//
// 坐标体系：设计坐标 1148x695（与参考截图同比例），渲染时等比缩放到窗口，
// 命中测试再反向映射回来。

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "gallery/winui_icons.hpp"

namespace gallery {

	struct NavItem {
		const wchar_t* label;
		Icon icon;
		bool chevron;
	};

	inline constexpr NavItem kNavItems[] = {
		{ L"Home", Icon::Home, false },
		{ L"Design guidance", Icon::Palette, true },
		{ L"Accessibility", Icon::Accessibility, true },
		{ L"All samples", Icon::Samples, false },
		{ L"Basic input", Icon::BasicInput, true },
		{ L"Collections", Icon::Collections, true },
		{ L"Date & time", Icon::DateTime, true },
		{ L"Dialogs & flyouts", Icon::Dialogs, true },
		{ L"Layout", Icon::Layout, true },
		{ L"Media", Icon::Media, true },
		{ L"Menus & toolbars", Icon::Menus, true },
		{ L"Motion", Icon::Motion, true },
		{ L"Navigation", Icon::Navigation, true },
		{ L"Scrolling", Icon::Scrolling, true },
		{ L"Status & info", Icon::Status, true },
		{ L"Styles", Icon::Styles, true },
		{ L"System", Icon::System, true },
	};

	class WinUiSidebar final : public fusion::ui::UIComponent {
	public:
		explicit WinUiSidebar(ComPtr<IDWriteFactory> factory)
			: factory_(std::move(factory)) {
		}

		int NavCount() const {
			return static_cast<int>(std::size(kNavItems));
		}

		int Selected() const {
			return selected_;
		}

		const wchar_t* SelectedLabel() const {
			if (selected_ < 0 || selected_ >= NavCount()) {
				return L"";
			}
			return kNavItems[selected_].label;
		}

		void SetNavigateHandler(std::function<void(int)> handler) {
			navigate_ = std::move(handler);
		}

		void SetSelected(int index) {
			if (index < 0 || index >= NavCount()) {
				return;
			}
			selected_ = index;
		}

		bool IsDynamic() const override {
			return true;
		}

		// 整窗自绘：不参与静态缓存分段。
		bool SupportsCachedRendering() const override {
			return false;
		}

		void Render(ID2D1DeviceContext* context) override {
			if (!context) {
				return;
			}
			const auto size = context->GetSize();
			if (size.width < 1.0f || size.height < 1.0f) {
				return;
			}
			bounds = D2D1::RectF(0.0f, 0.0f, size.width, size.height);
			scale_ = (std::min)(size.width / kDesignW, size.height / kDesignH);
			offsetX_ = (size.width - kDesignW * scale_) * 0.5f;
			offsetY_ = (size.height - kDesignH * scale_) * 0.5f;

			if (!brush_) {
				context->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &brush_);
			}
			// 先铺满整窗，免得等比缩放留下黑边。
			context->SetTransform(D2D1::Matrix3x2F::Identity());
			if (auto* backdrop = paint::Brush(context, brush_, paint::Rgb(243, 243, 243))) {
				context->FillRectangle(D2D1::RectF(0.0f, 0.0f, size.width, size.height), backdrop);
			}

			context->SetTransform(D2D1::Matrix3x2F::Scale(scale_, scale_) * D2D1::Matrix3x2F::Translation(offsetX_, offsetY_));
			if (auto* sidebar = paint::Brush(context, brush_, paint::Rgb(243, 243, 243))) {
				context->FillRectangle(D2D1::RectF(0.0f, 0.0f, kSidebarW, kDesignH), sidebar);
			}
			if (auto* content = paint::Brush(context, brush_, D2D1::ColorF(D2D1::ColorF::White))) {
				context->FillRectangle(D2D1::RectF(kSidebarW, 0.0f, kDesignW, kDesignH), content);
			}
			DrawSidebar(context);
			context->SetTransform(D2D1::Matrix3x2F::Identity());
		}

		CursorKind CursorAt(D2D1_POINT_2F point) const override {
			return NavIndexAt(ToDesign(point)) >= 0 ? CursorKind::Hand : CursorKind::Arrow;
		}

		void OnPointerDown(D2D1_POINT_2F point) override {
			const int nav = NavIndexAt(ToDesign(point));
			if (nav >= 0) {
				selected_ = nav;
				if (navigate_) {
					navigate_(nav);
				}
			}
		}

		void OnPointerMove(D2D1_POINT_2F point) override {
			hover_ = NavIndexAt(ToDesign(point));
		}

	private:
		static constexpr float kDesignW = 1148.0f;
		static constexpr float kDesignH = 695.0f;
		static constexpr float kSidebarW = 232.0f;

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

		D2D1_POINT_2F ToDesign(D2D1_POINT_2F device) const {
			const float s = scale_ > 0.0f ? scale_ : 1.0f;
			return D2D1::Point2F((device.x - offsetX_) / s, (device.y - offsetY_) / s);
		}

		static float NavTop(int index) {
			return 92.0f + 28.0f * static_cast<float>(index);
		}

		int NavIndexAt(D2D1_POINT_2F design) const {
			if (design.x < 0.0f || design.x > kSidebarW) {
				return -1;
			}
			for (int i = 0; i < NavCount(); ++i) {
				const float top = NavTop(i);
				if (design.y >= top && design.y <= top + 28.0f) {
					return i;
				}
			}
			return -1;
		}

		IDWriteTextFormat* Format(float size, DWRITE_FONT_WEIGHT weight) {
			const FontKey key{ size, static_cast<int>(weight) };
			for (auto& entry : formats_) {
				if (!(entry.first < key) && !(key < entry.first)) {
					return entry.second.Get();
				}
			}
			ComPtr<IDWriteTextFormat> format;
			const wchar_t* family = L"Segoe UI Variable Text";
			if (FAILED(factory_->CreateTextFormat(family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
				DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &format)) || !format) {
				if (FAILED(factory_->CreateTextFormat(L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
					DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &format)) || !format) {
					return nullptr;
				}
			}
			format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
			format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
			format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
			formats_.push_back({ key, format });
			return formats_.back().second.Get();
		}

		void Text(ID2D1DeviceContext* ctx, const wchar_t* text, const D2D1_RECT_F& rect, float size,
			DWRITE_FONT_WEIGHT weight, const D2D1_COLOR_F& color) {
			auto* format = Format(size, weight);
			auto* brush = paint::Brush(ctx, textBrush_, color);
			if (!format || !brush) {
				return;
			}
			ctx->DrawTextW(text, static_cast<UINT32>(wcslen(text)), format, rect, brush);
		}

		void FillRound(ID2D1DeviceContext* ctx, const D2D1_RECT_F& rect, float radius, const D2D1_COLOR_F& color) {
			if (auto* brush = paint::Brush(ctx, shapeBrush_, color)) {
				ctx->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brush);
			}
		}

		void StrokeRound(ID2D1DeviceContext* ctx, const D2D1_RECT_F& rect, float radius, const D2D1_COLOR_F& color, float width) {
			if (auto* brush = paint::Brush(ctx, shapeBrush_, color)) {
				ctx->DrawRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brush, width);
			}
		}

		void DrawSidebar(ID2D1DeviceContext* ctx) {
			IconPainter painter(ctx, iconBrush_);
			painter.Draw(Icon::Hamburger, D2D1::RectF(24.0f, 20.0f, 44.0f, 38.0f), paint::Rgb(26, 26, 26), 1.3f);

			FillRound(ctx, D2D1::RectF(20.0f, 52.0f, 212.0f, 84.0f), 4.0f, D2D1::ColorF(D2D1::ColorF::White));
			StrokeRound(ctx, D2D1::RectF(20.0f, 52.0f, 212.0f, 84.0f), 4.0f, paint::Rgb(209, 209, 209), 1.0f);
			painter.Draw(Icon::Search, D2D1::RectF(32.0f, 62.0f, 46.0f, 76.0f), paint::Rgb(138, 138, 138), 1.2f);
			Text(ctx, L"Search", D2D1::RectF(52.0f, 56.0f, 200.0f, 80.0f), 12.0f, DWRITE_FONT_WEIGHT_NORMAL, paint::Rgb(138, 138, 138));

			for (int i = 0; i < NavCount(); ++i) {
				const float top = NavTop(i);
				if (i == selected_) {
					FillRound(ctx, D2D1::RectF(8.0f, top, 224.0f, top + 28.0f), 4.0f, paint::Rgb(232, 232, 232));
				}
				else if (i == hover_) {
					FillRound(ctx, D2D1::RectF(8.0f, top, 224.0f, top + 28.0f), 4.0f, paint::Rgb(238, 238, 238));
				}
				const auto color = i == selected_ ? paint::Rgb(26, 26, 26) : paint::Rgb(66, 66, 66);
				painter.Draw(kNavItems[i].icon, D2D1::RectF(28.0f, top + 7.0f, 44.0f, top + 23.0f), color, 1.2f);
				Text(ctx, kNavItems[i].label, D2D1::RectF(54.0f, top + 2.0f, 188.0f, top + 26.0f), 12.0f,
					i == selected_ ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, color);
				if (kNavItems[i].chevron) {
					painter.Draw(Icon::ChevronDown, D2D1::RectF(196.0f, top + 10.0f, 210.0f, top + 22.0f), paint::Rgb(97, 97, 97), 1.1f);
				}
			}

			const float settingsTop = kDesignH - 44.0f;
			painter.Draw(Icon::Settings, D2D1::RectF(28.0f, settingsTop + 6.0f, 44.0f, settingsTop + 22.0f), paint::Rgb(66, 66, 66), 1.2f);
			Text(ctx, L"Settings", D2D1::RectF(54.0f, settingsTop + 2.0f, 200.0f, settingsTop + 26.0f), 12.0f,
				DWRITE_FONT_WEIGHT_NORMAL, paint::Rgb(66, 66, 66));
		}

		ComPtr<IDWriteFactory> factory_;
		std::vector<std::pair<FontKey, ComPtr<IDWriteTextFormat>>> formats_;
		std::function<void(int)> navigate_;
		int selected_ = 0;
		int hover_ = -1;
		float scale_ = 1.0f;
		float offsetX_ = 0.0f;
		float offsetY_ = 0.0f;
		ComPtr<ID2D1SolidColorBrush> brush_;
		ComPtr<ID2D1SolidColorBrush> shapeBrush_;
		ComPtr<ID2D1SolidColorBrush> textBrush_;
		ComPtr<ID2D1SolidColorBrush> iconBrush_;
	};

}
