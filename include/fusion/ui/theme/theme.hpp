#ifndef FUSION_UI_THEME_THEME_HPP
#define FUSION_UI_THEME_THEME_HPP

// 主题值类型 + token + 注册表（R18 / R19）。
//
// R18：颜色/圆角/间距/字号/阴影只有一套来源 `ui::ThemeTokens`，light/dark 两套
// 默认值严格对齐 shadcn/ui 官方默认 token（docs/SHADCN_DESIGN.md §2，本文件是
// 唯一实现）。组件源码**禁止**再硬编码 `#RRGGBB`；阶段 2 起控件颜色全部从
// `WidgetContext.theme.tokens` 取。
//
// R19：`Theme` 是**不可变值类型**（语义上）：
//   · `Theme::Light()` / `Dark()` / `HighContrast()` 返回内置主题；
//   · `With(ThemeOverrides)` 返回**新**主题，绝不修改原对象/全局；
//   · `std::wstring name` 供 UI/诊断显示（`app.theme.name`）。
//
// 线程契约（R4/R19）：
//   | 操作                    | 允许线程 | 同步机制                    | 最坏阻塞          |
//   | Theme::Light/Dark/HC    | 任意     | 纯函数/读 SystemColors      | 一次 GetSysColor |
//   | Theme::With             | 任意     | 值拷贝（不碰共享状态）      | 一次深拷贝        |
//   | ThemeRegistry::Register | 任意     | 快照 CAS 重试（无锁）       | 一次 CAS + 一次拷贝 |
//   | ThemeRegistry::Find     | 任意     | 原子快照 load               | 一次原子读        |
//   | ThemeRegistry::SetCurrent | 任意   | seqlock 双槽发布            | 一次 CAS          |
//   | ThemeRegistry::Current  | 任意     | seqlock 读（≤3 次重试）     | 3 次读重试        |
//
// 阶段 1 兼容桥：`Theme` 仍保留旧版 10 个颜色字段与 3 个字号/字体族字段，
// `WidgetContext.theme` 在阶段 2 之前继续读它们；`Light()/Dark()/With()` 会把
// token 同步成这组旧字段（`SyncLegacyColors`）。阶段 2 接完控件后删除桥接字段。
// 注意：`operator==` 只比较 name + tokens，旧桥接字段不参与相等判断。

#include "fusion/ui/gfx/color.hpp"
#include "fusion/ui/core/widget_cell.hpp"

#include <d2d1.h>

#pragma comment(lib, "user32.lib")   // GetSysColor（HighContrast 用）

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ui {

	// ------------------------------------------------------------------
	// 兼容层：旧 `WidgetContext.theme` 的 4 色视图（阶段 2 删除）。
	//   surface = background / accent = primary / outline = border / text = foreground
	// ------------------------------------------------------------------
	struct ThemeColors {
		D2D1_COLOR_F surface{};
		D2D1_COLOR_F accent{};
		D2D1_COLOR_F outline{};
		D2D1_COLOR_F text{};
	};

	// ------------------------------------------------------------------
	// R18 token 全表（light 默认值；Dark()/HighContrast() 覆盖颜色，几何/字号不变）
	// ------------------------------------------------------------------
	struct ThemeTokens {
		// ---- 颜色（light，逐字节对齐 R18 表）----
		D2D1_COLOR_F background = rgb(0xFFFFFF);
		D2D1_COLOR_F foreground = rgb(0x09090B);
		D2D1_COLOR_F card = rgb(0xFFFFFF);
		D2D1_COLOR_F popover = rgb(0xFFFFFF);
		D2D1_COLOR_F primary = rgb(0x18181B);
		D2D1_COLOR_F primaryForeground = rgb(0xFAFAFA);
		D2D1_COLOR_F secondary = rgb(0xF4F4F5);
		D2D1_COLOR_F muted = rgb(0xF4F4F5);
		D2D1_COLOR_F mutedForeground = rgb(0x71717A);
		D2D1_COLOR_F accent = rgb(0xF4F4F5);
		D2D1_COLOR_F destructive = rgb(0xEF4444);
		D2D1_COLOR_F destructiveForeground = rgb(0xFAFAFA);
		D2D1_COLOR_F border = rgb(0xE4E4E7);
		D2D1_COLOR_F input = rgb(0xE4E4E7);
		D2D1_COLOR_F ring = rgb(0xA1A1AA);
		// R18 表外派生：shadcn `::selection` 用 bg-primary，因此 selection = primary。
		D2D1_COLOR_F selection = rgb(0x18181B);

		// ---- 圆角阶梯（4px 网格；控件默认 md，卡片 xl）----
		float radiusSm = 4.0f;
		float radiusMd = 6.0f;
		float radiusLg = 8.0f;
		float radiusXl = 12.0f;

		// ---- 控件几何（Button h36/px16、Input h36/px12、Card p24）----
		float controlHeight = 36.0f;
		float controlPaddingX = 12.0f;
		float cardPadding = 24.0f;

		// ---- 间距（4px 网格）----
		float space1 = 4.0f;
		float space2 = 8.0f;
		float space3 = 12.0f;
		float space4 = 16.0f;
		float space6 = 24.0f;

		// ---- 字号阶梯（Inter，正文 400 / 按钮 500 / 标题 600）----
		float fontXs = 12.0f;
		float fontSm = 14.0f;
		float fontBase = 16.0f;
		float fontLg = 18.0f;
		float fontXl = 20.0f;
		float font2xl = 24.0f;
		float font3xl = 30.0f;

		// ---- 阴影 alpha（sm 0 1px 2px .05 / md 0 4px 6px -1px .10）----
		float shadowSmOpacity = 0.05f;
		float shadowMdOpacity = 0.10f;
	};

	namespace detail {

		[[nodiscard]] inline bool SameColor(D2D1_COLOR_F lhs, D2D1_COLOR_F rhs) {
			return lhs.r == rhs.r && lhs.g == rhs.g && lhs.b == rhs.b && lhs.a == rhs.a;
		}

	} // namespace detail

	[[nodiscard]] inline bool operator==(const ThemeTokens& lhs, const ThemeTokens& rhs) {
		using detail::SameColor;
		return SameColor(lhs.background, rhs.background)
			&& SameColor(lhs.foreground, rhs.foreground)
			&& SameColor(lhs.card, rhs.card)
			&& SameColor(lhs.popover, rhs.popover)
			&& SameColor(lhs.primary, rhs.primary)
			&& SameColor(lhs.primaryForeground, rhs.primaryForeground)
			&& SameColor(lhs.secondary, rhs.secondary)
			&& SameColor(lhs.muted, rhs.muted)
			&& SameColor(lhs.mutedForeground, rhs.mutedForeground)
			&& SameColor(lhs.accent, rhs.accent)
			&& SameColor(lhs.destructive, rhs.destructive)
			&& SameColor(lhs.destructiveForeground, rhs.destructiveForeground)
			&& SameColor(lhs.border, rhs.border)
			&& SameColor(lhs.input, rhs.input)
			&& SameColor(lhs.ring, rhs.ring)
			&& SameColor(lhs.selection, rhs.selection)
			&& lhs.radiusSm == rhs.radiusSm && lhs.radiusMd == rhs.radiusMd
			&& lhs.radiusLg == rhs.radiusLg && lhs.radiusXl == rhs.radiusXl
			&& lhs.controlHeight == rhs.controlHeight
			&& lhs.controlPaddingX == rhs.controlPaddingX
			&& lhs.cardPadding == rhs.cardPadding
			&& lhs.space1 == rhs.space1 && lhs.space2 == rhs.space2
			&& lhs.space3 == rhs.space3 && lhs.space4 == rhs.space4
			&& lhs.space6 == rhs.space6
			&& lhs.fontXs == rhs.fontXs && lhs.fontSm == rhs.fontSm
			&& lhs.fontBase == rhs.fontBase && lhs.fontLg == rhs.fontLg
			&& lhs.fontXl == rhs.fontXl && lhs.font2xl == rhs.font2xl
			&& lhs.font3xl == rhs.font3xl
			&& lhs.shadowSmOpacity == rhs.shadowSmOpacity
			&& lhs.shadowMdOpacity == rhs.shadowMdOpacity;
	}

	// ------------------------------------------------------------------
	// 定制入口：`ThemeOverrides` 每个字段都可缺省。
	//   颜色字段用 ThemeColor 而不是 std::optional<D2D1_COLOR_F>：让 hex 字面量
	//   可以直接写（`.primary = 0x7C3AED`），同时接受 ui::rgb()/ui::rgba() 的
	//   D2D1_COLOR_F。
	// ------------------------------------------------------------------
	struct ThemeColor {
		std::optional<D2D1_COLOR_F> value;

		ThemeColor() = default;
		// NOLINTNEXTLINE(google-explicit-constructor)：设计化写法 .primary = 0x7C3AED
		ThemeColor(std::uint32_t hex)
			: value(rgb(hex)) {
		}
		// NOLINTNEXTLINE(google-explicit-constructor)
		ThemeColor(D2D1_COLOR_F color)
			: value(color) {
		}
		// NOLINTNEXTLINE(google-explicit-constructor)
		ThemeColor(D2D1::ColorF color)
			: value(static_cast<D2D1_COLOR_F>(color)) {
		}

		[[nodiscard]] bool has_value() const {
			return value.has_value();
		}
	};

	struct ThemeOverrides {
		// 颜色（全表；声明顺序固定，供 designated initializer 使用）
		ThemeColor primary;
		ThemeColor primaryForeground;
		ThemeColor background;
		ThemeColor foreground;
		ThemeColor card;
		ThemeColor popover;
		ThemeColor secondary;
		ThemeColor muted;
		ThemeColor mutedForeground;
		ThemeColor accent;
		ThemeColor destructive;
		ThemeColor destructiveForeground;
		ThemeColor border;
		ThemeColor input;
		ThemeColor ring;
		ThemeColor selection;

		// 几何/间距/字号/阴影（按需）
		std::optional<float> radiusSm;
		std::optional<float> radiusMd;
		std::optional<float> radiusLg;
		std::optional<float> radiusXl;
		std::optional<float> controlHeight;
		std::optional<float> controlPaddingX;
		std::optional<float> cardPadding;
		std::optional<float> space1;
		std::optional<float> space2;
		std::optional<float> space3;
		std::optional<float> space4;
		std::optional<float> space6;
		std::optional<float> fontXs;
		std::optional<float> fontSm;
		std::optional<float> fontBase;
		std::optional<float> fontLg;
		std::optional<float> fontXl;
		std::optional<float> font2xl;
		std::optional<float> font3xl;
		std::optional<float> shadowSmOpacity;
		std::optional<float> shadowMdOpacity;
	};

	// ------------------------------------------------------------------
	// Theme：不可变值类型（With 返回新值）。字段公开，便于 App/测试读取；
	// 约定：构造后不再原地改（除阶段 1 兼容桥由旧代码写入）。
	// ------------------------------------------------------------------
	class Theme {
	public:
		static Theme Light();
		static Theme Dark();
		// 系统高对比色（黑底黄字 / 白底黑字）：background/foreground/border/ring
		// 全部走 GetSysColor，不写死任何主题色。
		static Theme HighContrast();

		// 定制：返回新 Theme，原对象不变；name 追加 "-custom"（已带后缀则不再追加）。
		[[nodiscard]] Theme With(const ThemeOverrides& overrides) const;

		// 阶段 1 兼容：把 token 映射成旧 WidgetContext 的 4 色（surface/accent/
		// outline/text）与旧主题色字段。
		[[nodiscard]] ThemeColors AsThemeColors() const;
		void SyncLegacyColors();

		std::wstring name = L"light";
		ThemeTokens tokens;

		// ---- 阶段 1 兼容桥（阶段 2 删除）----
		// 旧 `WidgetContext.theme` 读这些字段；Light()/Dark()/With() 会同步。
		D2D1_COLOR_F surfaceColor{ 1.0f, 1.0f, 1.0f, 1.0f };
		D2D1_COLOR_F surfaceAltColor{ 0.964f, 0.965f, 0.973f, 1.0f };
		D2D1_COLOR_F cardColor{ 0.988f, 0.988f, 0.992f, 0.98f };
		D2D1_COLOR_F cardOutlineColor{ 0.89f, 0.89f, 0.91f, 1.0f };
		D2D1_COLOR_F outlineColor{ 0.89f, 0.89f, 0.91f, 1.0f };
		D2D1_COLOR_F textColor{ 0.09f, 0.09f, 0.11f, 1.0f };
		D2D1_COLOR_F accentColor{ 0.106f, 0.165f, 0.325f, 1.0f };
		D2D1_COLOR_F primaryColor{ 0.09f, 0.09f, 0.11f, 1.0f };
		D2D1_COLOR_F mutedTextColor{ 0.45f, 0.45f, 0.50f, 1.0f };
		float bodyFontSize = 13.0f;
		float captionFontSize = 12.0f;
		float titleFontSize = 20.0f;
		std::wstring fontFamily = L"Segoe UI";
	};

	[[nodiscard]] inline bool operator==(const Theme& lhs, const Theme& rhs) {
		return lhs.name == rhs.name && lhs.tokens == rhs.tokens;
	}

	[[nodiscard]] inline bool operator!=(const Theme& lhs, const Theme& rhs) {
		return !(lhs == rhs);
	}

	// ------------------------------------------------------------------
	// ThemeRegistry：名字 → Theme，App 拥有（R19.3）。
	//   · 构造即注册 light / dark / high-contrast 三个内置项；
	//   · Register 同名返回 false（不改已有项）；
	//   · SetCurrent 只接受已注册名字；
	//   · 内部用不可变快照 + CAS 发布，Find/Current 无锁、可任意线程读。
	// ------------------------------------------------------------------
	class ThemeRegistry {
	public:
		ThemeRegistry();
		~ThemeRegistry();

		ThemeRegistry(const ThemeRegistry&) = delete;
		ThemeRegistry& operator=(const ThemeRegistry&) = delete;
		ThemeRegistry(ThemeRegistry&&) = delete;
		ThemeRegistry& operator=(ThemeRegistry&&) = delete;

		bool Register(std::wstring name, Theme theme);
		[[nodiscard]] std::optional<Theme> Find(std::wstring_view name) const;

		// 当前选中的（必须是已注册的）主题。
		bool SetCurrent(std::wstring_view name);
		[[nodiscard]] Theme Current() const;

		[[nodiscard]] std::size_t Size() const;

	private:
		struct Entry {
			std::wstring name;
			Theme theme;
		};

		struct Snapshot {
			std::vector<Entry> entries;
			// 退役链：注册成功后旧快照挂到这里，Registry 析构时统一回收；
			// 读者拿到快照指针后只读，因此永不 UAF（注册次数很少，内存有界）。
			mutable Snapshot* retiredNext = nullptr;
		};

		void Retire(Snapshot* snapshot) const;

		mutable std::atomic<Snapshot*> snapshot_{ nullptr };
		mutable std::atomic<Snapshot*> retired_{ nullptr };
		// Current 用 seqlock：SetCurrent 任意线程写、Current 任意线程有界重试读。
		mutable detail::SeqCellStorage<Theme> current_{};
	};

	// 进入绘制帧之前的主题输入（R19.3）：Light/Dark/System。
	enum class ThemeMode {
		Light,
		Dark,
		System,
	};

	[[nodiscard]] inline const wchar_t* ThemeModeName(ThemeMode mode) {
		switch (mode) {
		case ThemeMode::Light:
			return L"light";
		case ThemeMode::Dark:
			return L"dark";
		case ThemeMode::System:
			return L"system";
		}
		return L"unknown";
	}

	// ------------------------------------------------------------------
	// 实现
	// ------------------------------------------------------------------
	inline Theme Theme::Light() {
		Theme theme;
		theme.name = L"light";
		theme.tokens = ThemeTokens{};
		theme.SyncLegacyColors();
		return theme;
	}

	inline Theme Theme::Dark() {
		Theme theme;
		theme.name = L"dark";
		ThemeTokens& tokens = theme.tokens;
		tokens.background = rgb(0x09090B);
		tokens.foreground = rgb(0xFAFAFA);
		tokens.card = rgb(0x09090B);
		tokens.popover = rgb(0x09090B);
		tokens.primary = rgb(0xFAFAFA);
		tokens.primaryForeground = rgb(0x18181B);
		tokens.secondary = rgb(0x27272A);
		tokens.muted = rgb(0x27272A);
		tokens.mutedForeground = rgb(0xA1A1AA);
		tokens.accent = rgb(0x27272A);
		tokens.destructive = rgb(0x7F1D1D);
		tokens.destructiveForeground = rgb(0xFAFAFA);
		tokens.border = rgb(0x27272A);
		tokens.input = rgb(0x27272A);
		tokens.ring = rgb(0xD4D4D8);
		tokens.selection = tokens.primary;
		theme.SyncLegacyColors();
		return theme;
	}

	inline Theme Theme::HighContrast() {
		const auto systemColor = [](int index) {
			const COLORREF color = ::GetSysColor(index);
			return D2D1::ColorF(
				static_cast<float>(GetRValue(color)) / 255.0f,
				static_cast<float>(GetGValue(color)) / 255.0f,
				static_cast<float>(GetBValue(color)) / 255.0f,
				1.0f);
		};

		Theme theme;
		theme.name = L"high-contrast";
		ThemeTokens& tokens = theme.tokens;
		tokens.background = systemColor(COLOR_WINDOW);
		tokens.foreground = systemColor(COLOR_WINDOWTEXT);
		tokens.card = tokens.background;
		tokens.popover = tokens.background;
		tokens.primary = systemColor(COLOR_HIGHLIGHT);
		tokens.primaryForeground = systemColor(COLOR_HIGHLIGHTTEXT);
		tokens.secondary = systemColor(COLOR_BTNFACE);
		tokens.muted = tokens.secondary;
		tokens.accent = tokens.secondary;
		tokens.mutedForeground = systemColor(COLOR_GRAYTEXT);
		tokens.destructive = systemColor(COLOR_HIGHLIGHT);
		tokens.destructiveForeground = systemColor(COLOR_HIGHLIGHTTEXT);
		tokens.border = tokens.foreground;
		tokens.input = tokens.foreground;
		tokens.ring = systemColor(COLOR_HIGHLIGHT);
		tokens.selection = tokens.primary;
		theme.SyncLegacyColors();
		return theme;
	}

	inline Theme Theme::With(const ThemeOverrides& overrides) const {
		Theme theme = *this;

		const auto applyColor = [](const ThemeColor& source, D2D1_COLOR_F& target) {
			if (source.value.has_value()) {
				target = *source.value;
			}
		};
		applyColor(overrides.primary, theme.tokens.primary);
		applyColor(overrides.primaryForeground, theme.tokens.primaryForeground);
		applyColor(overrides.background, theme.tokens.background);
		applyColor(overrides.foreground, theme.tokens.foreground);
		applyColor(overrides.card, theme.tokens.card);
		applyColor(overrides.popover, theme.tokens.popover);
		applyColor(overrides.secondary, theme.tokens.secondary);
		applyColor(overrides.muted, theme.tokens.muted);
		applyColor(overrides.mutedForeground, theme.tokens.mutedForeground);
		applyColor(overrides.accent, theme.tokens.accent);
		applyColor(overrides.destructive, theme.tokens.destructive);
		applyColor(overrides.destructiveForeground, theme.tokens.destructiveForeground);
		applyColor(overrides.border, theme.tokens.border);
		applyColor(overrides.input, theme.tokens.input);
		applyColor(overrides.ring, theme.tokens.ring);
		applyColor(overrides.selection, theme.tokens.selection);

		const auto applyFloat = [](const std::optional<float>& source, float& target) {
			if (source.has_value()) {
				target = *source;
			}
		};
		applyFloat(overrides.radiusSm, theme.tokens.radiusSm);
		applyFloat(overrides.radiusMd, theme.tokens.radiusMd);
		applyFloat(overrides.radiusLg, theme.tokens.radiusLg);
		applyFloat(overrides.radiusXl, theme.tokens.radiusXl);
		applyFloat(overrides.controlHeight, theme.tokens.controlHeight);
		applyFloat(overrides.controlPaddingX, theme.tokens.controlPaddingX);
		applyFloat(overrides.cardPadding, theme.tokens.cardPadding);
		applyFloat(overrides.space1, theme.tokens.space1);
		applyFloat(overrides.space2, theme.tokens.space2);
		applyFloat(overrides.space3, theme.tokens.space3);
		applyFloat(overrides.space4, theme.tokens.space4);
		applyFloat(overrides.space6, theme.tokens.space6);
		applyFloat(overrides.fontXs, theme.tokens.fontXs);
		applyFloat(overrides.fontSm, theme.tokens.fontSm);
		applyFloat(overrides.fontBase, theme.tokens.fontBase);
		applyFloat(overrides.fontLg, theme.tokens.fontLg);
		applyFloat(overrides.fontXl, theme.tokens.fontXl);
		applyFloat(overrides.font2xl, theme.tokens.font2xl);
		applyFloat(overrides.font3xl, theme.tokens.font3xl);
		applyFloat(overrides.shadowSmOpacity, theme.tokens.shadowSmOpacity);
		applyFloat(overrides.shadowMdOpacity, theme.tokens.shadowMdOpacity);

		// 颜色派生项：只覆盖 primary 时 selection 跟随（shadcn ::selection = primary）。
		if (overrides.primary.value.has_value() && !overrides.selection.value.has_value()) {
			theme.tokens.selection = theme.tokens.primary;
		}

		// 名字可观测（R19.7）：不覆盖用户已写的自定义名。
		static constexpr std::wstring_view kCustomSuffix = L"-custom";
		if (!theme.name.ends_with(kCustomSuffix)) {
			theme.name += kCustomSuffix;
		}

		theme.SyncLegacyColors();
		return theme;
	}

	inline ThemeColors Theme::AsThemeColors() const {
		return ThemeColors{ tokens.background, tokens.primary, tokens.border, tokens.foreground };
	}

	inline void Theme::SyncLegacyColors() {
		surfaceColor = tokens.background;
		surfaceAltColor = tokens.muted;
		cardColor = tokens.card;
		cardOutlineColor = tokens.border;
		outlineColor = tokens.border;
		textColor = tokens.foreground;
		accentColor = tokens.primary;
		primaryColor = tokens.primary;
		mutedTextColor = tokens.mutedForeground;
	}

	// ------------------------------------------------------------------
	// ThemeRegistry 实现
	// ------------------------------------------------------------------
	inline ThemeRegistry::ThemeRegistry() {
		// 内置三套；Register 只在构造期调用一次，失败说明名字被占用（不可能）。
		Register(L"light", Theme::Light());
		Register(L"dark", Theme::Dark());
		Register(L"high-contrast", Theme::HighContrast());
		current_.Store(Theme::Light());
	}

	inline ThemeRegistry::~ThemeRegistry() {
		Snapshot* snapshot = snapshot_.exchange(nullptr, std::memory_order_acq_rel);
		delete snapshot;
		Snapshot* retired = retired_.exchange(nullptr, std::memory_order_acq_rel);
		while (retired != nullptr) {
			Snapshot* next = retired->retiredNext;
			delete retired;
			retired = next;
		}
	}

	inline void ThemeRegistry::Retire(Snapshot* snapshot) const {
		if (snapshot == nullptr) {
			return;
		}
		Snapshot* head = retired_.load(std::memory_order_relaxed);
		do {
			snapshot->retiredNext = head;
		} while (!retired_.compare_exchange_weak(head, snapshot,
			std::memory_order_release, std::memory_order_relaxed));
	}

	inline bool ThemeRegistry::Register(std::wstring name, Theme theme) {
		if (name.empty()) {
			return false;
		}
		for (;;) {
			Snapshot* old = snapshot_.load(std::memory_order_acquire);
			if (old != nullptr) {
				for (const Entry& entry : old->entries) {
					if (entry.name == name) {
						return false;
					}
				}
			}
			auto next = std::make_unique<Snapshot>();
			if (old != nullptr) {
				next->entries = old->entries;
			}
			next->entries.push_back(Entry{ name, theme });
			Snapshot* raw = next.get();
			if (snapshot_.compare_exchange_strong(old, raw,
				std::memory_order_acq_rel, std::memory_order_acquire)) {
				next.release();
				Retire(old);
				return true;
			}
			// CAS 失败：别的线程刚注册；重读快照重试（名字/主题仍可用，上面是拷贝）。
		}
	}

	inline std::optional<Theme> ThemeRegistry::Find(std::wstring_view name) const {
		const Snapshot* snapshot = snapshot_.load(std::memory_order_acquire);
		if (snapshot == nullptr) {
			return std::nullopt;
		}
		for (const Entry& entry : snapshot->entries) {
			if (entry.name == name) {
				return entry.theme;
			}
		}
		return std::nullopt;
	}

	inline bool ThemeRegistry::SetCurrent(std::wstring_view name) {
		const std::optional<Theme> theme = Find(name);
		if (!theme.has_value()) {
			return false;
		}
		current_.Store(*theme);
		return true;
	}

	inline Theme ThemeRegistry::Current() const {
		unsigned retries = 0;
		bool success = false;
		const Theme value = current_.Load(retries, Theme::Light(), success);
		return value;
	}

	inline std::size_t ThemeRegistry::Size() const {
		const Snapshot* snapshot = snapshot_.load(std::memory_order_acquire);
		return snapshot != nullptr ? snapshot->entries.size() : 0;
	}

} // namespace ui

#endif  // FUSION_UI_THEME_THEME_HPP
