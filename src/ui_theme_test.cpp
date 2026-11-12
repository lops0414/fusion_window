// ui_theme_test —— R18/R19 主题 facade 的阶段 1 验收（headless，控制台工具）。
//
// 覆盖（对应 R19 a–g 中可在无窗口环境验证的部分）：
//   1) Light/Dark 每个颜色 token 与 R18 表逐字节相等（逐行打印 token 表）；
//   2) Theme::With 只改被覆盖的 token，其余不变；原 Theme 不被修改（不可变值类型）；
//   3) ThemeRegistry Register/Find/Current/SetCurrent；未知名字返回 nullopt；
//   4) ThemeService：mode=Light/Dark/System；System 可注入 fake reader 跟随 OS 偏好；
//   5) 帧边界：同一帧连续写 3 次 theme → 只有最后 1 次在下一帧生效（appliedCount +1）；
//   6) OnThemeChanged 帧尾派发（Apply 不派发、Dispatch 派发一次末值）；
//   7) HighContrast 用 SystemColors（GetSysColor），不写死主题色；
//   8) 对比度：正文/背景、按钮文字/按钮底 ≥4.5:1（WCAG 相对亮度），打印数值；
//   9) 任意线程写 theme：后台线程写、帧首 Apply 生效。
//
// 输出：控制台 + artifacts/selftest/ui_theme_accept.txt（文本，R12 允许进 git）。

#include "ui/theme/theme.hpp"
#include "ui/theme/theme_service.hpp"

#include "utils/console.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <windows.h>

namespace {

	struct Check {
		bool pass = false;
		std::string name;
	};

	std::vector<Check> g_checks;
	int g_failures = 0;

	void Expect(bool condition, std::string name) {
		if (!condition) {
			++g_failures;
		}
		g_checks.push_back(Check{ condition, std::move(name) });
	}

	std::ofstream* AcceptStream() {
		static std::ofstream stream = [] {
			std::ofstream file;
#ifdef FUSION_SOURCE_DIR
			const std::string directory = std::string(FUSION_SOURCE_DIR) + "/artifacts/selftest";
			std::error_code error;
			std::filesystem::create_directories(directory, error);
			file.open(directory + "/ui_theme_accept.txt", std::ios::binary | std::ios::trunc);
#endif
			return file;
		}();
		return &stream;
	}

	void Emit(const std::string& line) {
		utils::console("{}\n", line).wait();
		if (std::ofstream* stream = AcceptStream(); stream->is_open()) {
			*stream << line << '\n';
		}
	}

	std::string Narrow(const std::wstring& text) {
		if (text.empty()) {
			return {};
		}
		const int length = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
			nullptr, 0, nullptr, nullptr);
		std::string result(static_cast<std::size_t>(length), '\0');
		::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
			result.data(), length, nullptr, nullptr);
		return result;
	}

	int ByteOf(float channel) {
		return static_cast<int>(std::lround(static_cast<double>(channel) * 255.0));
	}

	std::uint32_t HexOf(D2D1_COLOR_F color) {
		return (static_cast<std::uint32_t>(ByteOf(color.r)) << 16)
			| (static_cast<std::uint32_t>(ByteOf(color.g)) << 8)
			| static_cast<std::uint32_t>(ByteOf(color.b));
	}

	std::string HexText(std::uint32_t hex) {
		return std::format("#{:06X}", hex & 0xFFFFFFu);
	}

	std::uint32_t HexOfColorref(COLORREF color) {
		return (static_cast<std::uint32_t>(GetRValue(color)) << 16)
			| (static_cast<std::uint32_t>(GetGValue(color)) << 8)
			| static_cast<std::uint32_t>(GetBValue(color));
	}

	// ------------------------------------------------------------------
	// 1) R18 token 表
	// ------------------------------------------------------------------
	struct ColorToken {
		const char* name;
		D2D1_COLOR_F ui::ThemeTokens::* field;
		std::uint32_t light;
		std::uint32_t dark;
	};

	const std::array<ColorToken, 16> kColorTokens{ {
		{ "background", &ui::ThemeTokens::background, 0xFFFFFF, 0x09090B },
		{ "foreground", &ui::ThemeTokens::foreground, 0x09090B, 0xFAFAFA },
		{ "card", &ui::ThemeTokens::card, 0xFFFFFF, 0x09090B },
		{ "popover", &ui::ThemeTokens::popover, 0xFFFFFF, 0x09090B },
		{ "primary", &ui::ThemeTokens::primary, 0x18181B, 0xFAFAFA },
		{ "primaryForeground", &ui::ThemeTokens::primaryForeground, 0xFAFAFA, 0x18181B },
		{ "secondary", &ui::ThemeTokens::secondary, 0xF4F4F5, 0x27272A },
		{ "muted", &ui::ThemeTokens::muted, 0xF4F4F5, 0x27272A },
		{ "mutedForeground", &ui::ThemeTokens::mutedForeground, 0x71717A, 0xA1A1AA },
		{ "accent", &ui::ThemeTokens::accent, 0xF4F4F5, 0x27272A },
		{ "destructive", &ui::ThemeTokens::destructive, 0xEF4444, 0x7F1D1D },
		{ "destructiveForeground", &ui::ThemeTokens::destructiveForeground, 0xFAFAFA, 0xFAFAFA },
		{ "border", &ui::ThemeTokens::border, 0xE4E4E7, 0x27272A },
		{ "input", &ui::ThemeTokens::input, 0xE4E4E7, 0x27272A },
		{ "ring", &ui::ThemeTokens::ring, 0xA1A1AA, 0xD4D4D8 },
		{ "selection", &ui::ThemeTokens::selection, 0x18181B, 0xFAFAFA },
	} };

	void CheckTokenTable(const wchar_t* mode, const ui::Theme& theme, bool dark) {
		Emit(std::format("theme: token-table mode={} name={}", Narrow(mode), Narrow(theme.name)));
		for (const ColorToken& token : kColorTokens) {
			const D2D1_COLOR_F actual = theme.tokens.*(token.field);
			const std::uint32_t expected = dark ? token.dark : token.light;
			const std::uint32_t actualHex = HexOf(actual);
			const bool pass = actualHex == expected && actual.a == 1.0f;
			Expect(pass, std::format("token {} {} == {}", Narrow(mode), token.name, HexText(expected)));
			Emit(std::format("theme: token {} {}={} expect={} alpha={:.2f} pass={}",
				Narrow(mode), token.name, HexText(actualHex), HexText(expected), actual.a, pass ? 1 : 0));
		}
		// 几何/字号/间距/阴影默认值（R18/R19 表）
		const ui::ThemeTokens& tokens = theme.tokens;
		Expect(tokens.radiusSm == 4.0f && tokens.radiusMd == 6.0f
			&& tokens.radiusLg == 8.0f && tokens.radiusXl == 12.0f,
			std::format("token {} 圆角阶梯 4/6/8/12", Narrow(mode)));
		Expect(tokens.controlHeight == 36.0f && tokens.controlPaddingX == 12.0f
			&& tokens.cardPadding == 24.0f, std::format("token {} 控件几何 36/12/24", Narrow(mode)));
		Expect(tokens.space1 == 4.0f && tokens.space2 == 8.0f && tokens.space3 == 12.0f
			&& tokens.space4 == 16.0f && tokens.space6 == 24.0f,
			std::format("token {} 间距 4/8/12/16/24", Narrow(mode)));
		Expect(tokens.fontXs == 12.0f && tokens.fontSm == 14.0f && tokens.fontBase == 16.0f
			&& tokens.fontLg == 18.0f && tokens.fontXl == 20.0f && tokens.font2xl == 24.0f
			&& tokens.font3xl == 30.0f,
			std::format("token {} 字号阶梯 12..30", Narrow(mode)));
		Expect(tokens.shadowSmOpacity == 0.05f && tokens.shadowMdOpacity == 0.10f,
			std::format("token {} 阴影 alpha .05/.10", Narrow(mode)));
		Emit(std::format("theme: token {} radius={}/{}/{}/{} control={}/{}/{} space={}/{}/{}/{}/{} fonts={}/{}/{}/{}/{}/{}/{} shadow={:.2f}/{:.2f}",
			Narrow(mode),
			tokens.radiusSm, tokens.radiusMd, tokens.radiusLg, tokens.radiusXl,
			tokens.controlHeight, tokens.controlPaddingX, tokens.cardPadding,
			tokens.space1, tokens.space2, tokens.space3, tokens.space4, tokens.space6,
			tokens.fontXs, tokens.fontSm, tokens.fontBase, tokens.fontLg, tokens.fontXl,
			tokens.font2xl, tokens.font3xl, tokens.shadowSmOpacity, tokens.shadowMdOpacity));
	}

	// ------------------------------------------------------------------
	// 2) With：不可变 + 只改被覆盖项
	// ------------------------------------------------------------------
	void RunWithOverrides() {
		const ui::Theme dark = ui::Theme::Dark();
		const std::uint32_t originalPrimary = HexOf(dark.tokens.primary);
		const std::uint32_t originalRing = HexOf(dark.tokens.ring);
		const float originalRadius = dark.tokens.radiusMd;

		const ui::Theme brand = dark.With({
			.primary = 0x7C3AED,
			.radiusMd = 10.0f,
			.controlHeight = 40.0f,
			.cardPadding = 28.0f,
			.space4 = 20.0f,
		});

		Expect(HexOf(brand.tokens.primary) == 0x7C3AED, "With(.primary=0x7C3AED) 生效");
		Expect(HexOf(brand.tokens.selection) == 0x7C3AED, "With(primary) 时 selection 跟随 primary");
		Expect(brand.tokens.radiusMd == 10.0f, "With(.radiusMd=10) 生效");
		Expect(brand.tokens.controlHeight == 40.0f, "With(.controlHeight=40) 生效");
		Expect(brand.tokens.cardPadding == 28.0f, "With(.cardPadding=28) 生效");
		Expect(brand.tokens.space4 == 20.0f, "With(.space4=20) 生效");
		Expect(brand.name == L"dark-custom", "With 后 name 追加 -custom（可观测）");

		// 其余 token 一个都没变
		bool othersSame = true;
		for (const ColorToken& token : kColorTokens) {
			if (std::string_view(token.name) == "primary" || std::string_view(token.name) == "selection") {
				continue;
			}
			if (HexOf(brand.tokens.*(token.field)) != HexOf(dark.tokens.*(token.field))) {
				othersSame = false;
				Emit(std::format("theme: with-unexpected-change token={}", token.name));
			}
		}
		Expect(othersSame, "With 只改 primary/selection，其余 14 个颜色 token 不变");
		Expect(brand.tokens.space1 == 4.0f && brand.tokens.space2 == 8.0f
			&& brand.tokens.space3 == 12.0f && brand.tokens.space6 == 24.0f,
			"With 未覆盖的间距不变");
		Expect(brand.tokens.fontBase == 16.0f && brand.tokens.radiusXl == 12.0f,
			"With 未覆盖的几何/字号不变");

		// 原 Theme 不可变（值语义）
		Expect(HexOf(dark.tokens.primary) == originalPrimary, "原 Theme.primary 未被 With 修改");
		Expect(HexOf(dark.tokens.ring) == originalRing, "原 Theme.ring 未被 With 修改");
		Expect(dark.tokens.radiusMd == originalRadius, "原 Theme.radiusMd 未被 With 修改");
		Expect(dark.name == L"dark", "原 Theme.name 未变");
		Emit(std::format("theme: with base={} original={} custom={} radius={} control={}",
			HexText(originalPrimary), HexText(HexOf(dark.tokens.primary)), Narrow(brand.name),
			brand.tokens.radiusMd, brand.tokens.controlHeight));

		// AsThemeColors 兼容 4 色
		const ui::ThemeColors colors = brand.AsThemeColors();
		Expect(HexOf(colors.surface) == HexOf(brand.tokens.background)
			&& HexOf(colors.accent) == HexOf(brand.tokens.primary)
			&& HexOf(colors.outline) == HexOf(brand.tokens.border)
			&& HexOf(colors.text) == HexOf(brand.tokens.foreground),
			"AsThemeColors 映射 background/primary/border/foreground");
	}

	// ------------------------------------------------------------------
	// 3) ThemeRegistry
	// ------------------------------------------------------------------
	void RunRegistry() {
		ui::ThemeRegistry registry;
		Expect(registry.Size() == 3, "Registry 构造即注册 light/dark/high-contrast");
		Expect(registry.Find(L"light").has_value(), "Find(light) 命中");
		Expect(!registry.Find(L"missing").has_value(), "Find(未知名字) == nullopt");

		const auto dark = registry.Find(L"dark");
		Expect(dark.has_value() && *dark == ui::Theme::Dark(), "Find(dark) 与 Theme::Dark() 相等");
		Expect(registry.Current() == ui::Theme::Light(), "Registry 默认 Current == Light");

		const ui::Theme brand = ui::Theme::Light().With({ .primary = 0x7C3AED });
		Expect(registry.Register(L"brand", brand), "Register(brand) 成功");
		Expect(!registry.Register(L"brand", brand), "Register 同名返回 false（不覆盖）");
		const auto found = registry.Find(L"brand");
		Expect(found.has_value() && HexOf(found->tokens.primary) == 0x7C3AED, "Find(brand).primary == #7C3AED");
		Expect(registry.SetCurrent(L"brand"), "SetCurrent(brand) 成功");
		Expect(registry.Current() == brand, "Current == brand");
		Expect(!registry.SetCurrent(L"missing"), "SetCurrent(未知名字) 失败");
		Expect(registry.Current() == brand, "失败的 SetCurrent 不改变 Current");
		Expect(registry.Size() == 4, "Registry Size == 4");
		Emit(std::format("theme: registry size={} current={} brandPrimary={}",
			registry.Size(), Narrow(registry.Current().name), HexText(HexOf(registry.Current().tokens.primary))));
	}

	// ------------------------------------------------------------------
	// 4) ThemeService 基本切换 + 帧边界
	// ------------------------------------------------------------------
	void RunServiceBasics() {
		ui::ThemeService service;
		Expect(service.Current() == ui::Theme::Light(), "ThemeService 初始 Current == Light");
		Expect(service.AppliedMode() == ui::ThemeMode::Light, "ThemeService 初始 mode == Light");

		service.mode = ui::ThemeMode::Dark;
		Expect(service.mode == ui::ThemeMode::Dark, "mode 读回请求值（Dark）");
		Expect(service.ApplyPendingTheme(), "mode=Dark 在帧首 Apply 生效");
		Expect(service.Current() == ui::Theme::Dark(), "Apply 后 Current == Dark");
		Expect(service.AppliedMode() == ui::ThemeMode::Dark, "AppliedMode == Dark");

		service.mode = ui::ThemeMode::Light;
		Expect(service.ApplyPendingTheme(), "mode=Light 在帧首 Apply 生效");
		Expect(service.Current() == ui::Theme::Light(), "Apply 后 Current == Light");
	}

	void RunFrameBoundary() {
		ui::ThemeService service;
		const std::uint64_t appliedBefore = service.AppliedCount();

		service.theme = ui::Theme::Dark();
		service.theme = ui::Theme::Light().With({ .primary = 0x7C3AED });
		service.theme = ui::Theme::HighContrast();
		Expect(service.PendingThemeWrites() == 3, "同一帧写 3 次 theme：pending 收到 3 次");
		Expect(service.AppliedCount() == appliedBefore, "Apply 之前 0 次生效（帧边界）");
		Expect(service.Current() == ui::Theme::Light(), "Apply 之前 Current 仍是旧主题");

		Expect(service.ApplyPendingTheme(), "帧首 Apply 应用最后 1 次写入");
		Expect(service.AppliedCount() == appliedBefore + 1, "连续 3 写只生效 1 次（appliedCount +1）");
		Expect(service.Current().name == L"high-contrast", "生效的是最后 1 次写入（high-contrast）");
		Expect(!service.ApplyPendingTheme(), "没有 pending 时 Apply 返回 false");
		Expect(service.AppliedCount() == appliedBefore + 1, "空 Apply 不再增加 appliedCount");
		Emit(std::format("theme: frame-boundary writes=3 appliedBefore={} appliedAfter={} current={}",
			appliedBefore, service.AppliedCount(), Narrow(service.Current().name)));
	}

	// ------------------------------------------------------------------
	// 5) System 模式（注入 fake reader，模拟注册表值变化）
	// ------------------------------------------------------------------
	void RunSystemMode() {
		ui::ThemeService service;
		bool osPrefersLight = true;
		service.SetSystemThemeReader([&osPrefersLight] { return osPrefersLight; });

		service.mode = ui::ThemeMode::System;
		service.ApplyPendingTheme();
		Expect(service.Current() == ui::Theme::Light(), "System + AppsUseLightTheme=1 → Light");

		osPrefersLight = false;   // 模拟注册表 AppsUseLightTheme: 1 → 0
		service.OnSystemSettingChanged();   // 模拟 WM_SETTINGCHANGE
		Expect(service.ApplyPendingTheme(), "WM_SETTINGCHANGE 后帧首 Apply 发生切换");
		Expect(service.Current() == ui::Theme::Dark(), "System + AppsUseLightTheme=0 → Dark");
		Expect(service.AppliedMode() == ui::ThemeMode::System, "AppliedMode 保持 System");

		osPrefersLight = true;
		service.OnSystemSettingChanged();
		Expect(service.ApplyPendingTheme(), "系统改回浅色后帧首 Apply 再次切换");
		Expect(service.Current() == ui::Theme::Light(), "System 跟随回 Light");

		// 非 System 模式忽略 WM_SETTINGCHANGE
		service.mode = ui::ThemeMode::Light;
		service.ApplyPendingTheme();
		const std::uint64_t applied = service.AppliedCount();
		osPrefersLight = false;
		service.OnSystemSettingChanged();
		Expect(!service.ApplyPendingTheme(), "mode != System 时 WM_SETTINGCHANGE 不切换");
		Expect(service.AppliedCount() == applied, "mode != System 时 appliedCount 不变");
		Emit(std::format("theme: system-mode appliedCount={} current={} mode={}",
			service.AppliedCount(), Narrow(service.Current().name), Narrow(ui::ThemeModeName(service.AppliedMode()))));
	}

	// ------------------------------------------------------------------
	// 6) OnThemeChanged：帧尾派发
	// ------------------------------------------------------------------
	void RunThemeChangedDispatch() {
		ui::ThemeService service;
		int hits = 0;
		std::wstring lastName;
		auto connection = service.OnThemeChanged([&](const ui::Theme& applied) {
			++hits;
			lastName = applied.name;
		});

		service.theme = ui::Theme::Dark();
		service.ApplyPendingTheme();
		Expect(hits == 0, "Apply（帧首）不派发 OnThemeChanged");
		Expect(service.DispatchThemeChanged(), "帧尾 Dispatch 派发一次");
		Expect(hits == 1 && lastName == L"dark", "OnThemeChanged 回调拿到生效主题 Dark");
		Expect(!service.DispatchThemeChanged(), "同一帧只派发一次（无新切换时 false）");
		Expect(hits == 1, "没有新切换不再派发");

		// 同一帧两次切换：Apply 两次只在帧尾派发末值一次
		service.theme = ui::Theme::Dark().With({ .primary = 0x7C3AED });
		service.ApplyPendingTheme();
		service.theme = ui::Theme::Light();
		service.ApplyPendingTheme();
		Expect(service.DispatchThemeChanged(), "同帧两次切换帧尾派发一次");
		Expect(hits == 2 && lastName == L"light", "派发的是末值 Light");
		connection.Disconnect();
		Expect(!connection.Connected(), "OnThemeChanged Connection 可断开");
	}

	// ------------------------------------------------------------------
	// 7) HighContrast = SystemColors
	// ------------------------------------------------------------------
	void RunHighContrast() {
		const ui::Theme highContrast = ui::Theme::HighContrast();
		const COLORREF window = ::GetSysColor(COLOR_WINDOW);
		const COLORREF text = ::GetSysColor(COLOR_WINDOWTEXT);
		const COLORREF highlight = ::GetSysColor(COLOR_HIGHLIGHT);
		Expect(HexOf(highContrast.tokens.background) == HexOfColorref(window),
			"HighContrast.background == GetSysColor(COLOR_WINDOW)");
		Expect(HexOf(highContrast.tokens.foreground) == HexOfColorref(text),
			"HighContrast.foreground == GetSysColor(COLOR_WINDOWTEXT)");
		Expect(HexOf(highContrast.tokens.ring) == HexOfColorref(highlight),
			"HighContrast.ring == GetSysColor(COLOR_HIGHLIGHT)");
		Expect(HexOf(highContrast.tokens.border) == HexOf(highContrast.tokens.foreground),
			"HighContrast.border == foreground");
		Emit(std::format("theme: high-contrast background={} foreground={} ring={}",
			HexText(HexOf(highContrast.tokens.background)),
			HexText(HexOf(highContrast.tokens.foreground)),
			HexText(HexOf(highContrast.tokens.ring))));
	}

	// ------------------------------------------------------------------
	// 8) 对比度（WCAG 2.x 相对亮度）
	// ------------------------------------------------------------------
	double Linearize(double channel) {
		return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
	}

	double RelativeLuminance(D2D1_COLOR_F color) {
		return 0.2126 * Linearize(static_cast<double>(color.r))
			+ 0.7152 * Linearize(static_cast<double>(color.g))
			+ 0.0722 * Linearize(static_cast<double>(color.b));
	}

	double ContrastRatio(D2D1_COLOR_F foreground, D2D1_COLOR_F background) {
		const double lhs = RelativeLuminance(foreground);
		const double rhs = RelativeLuminance(background);
		const double lighter = (std::max)(lhs, rhs);
		const double darker = (std::min)(lhs, rhs);
		return (lighter + 0.05) / (darker + 0.05);
	}

	void CheckContrast(const char* mode, const ui::Theme& theme) {
		const double body = ContrastRatio(theme.tokens.foreground, theme.tokens.background);
		const double button = ContrastRatio(theme.tokens.primaryForeground, theme.tokens.primary);
		const double muted = ContrastRatio(theme.tokens.mutedForeground, theme.tokens.background);
		const double destructive = ContrastRatio(theme.tokens.destructiveForeground, theme.tokens.destructive);
		Expect(body >= 4.5, std::format("对比度 {} 正文/背景 {:.2f} >= 4.5", mode, body));
		Expect(button >= 4.5, std::format("对比度 {} 按钮文字/按钮底 {:.2f} >= 4.5", mode, button));
		Expect(muted >= 4.5, std::format("对比度 {} 次要文字/背景 {:.2f} >= 4.5", mode, muted));
		Emit(std::format("theme: contrast {} body/bg={:.2f} buttonText/button={:.2f} muted/bg={:.2f} destructiveText/destructive={:.2f} (需 >=4.5；destructive 为 R18 原值，仅记录)",
			mode, body, button, muted, destructive));
	}

	// ------------------------------------------------------------------
	// 9) 任意线程写 theme
	// ------------------------------------------------------------------
	void RunCrossThreadWrite() {
		ui::ThemeService service;
		std::thread writer([&service] { service.theme = ui::Theme::Dark(); });
		writer.join();
		Expect(service.Current() == ui::Theme::Light(), "后台线程写后、帧首 Apply 前仍是旧主题");
		Expect(service.ApplyPendingTheme(), "后台线程写的 theme 在帧首 Apply 生效");
		Expect(service.Current() == ui::Theme::Dark(), "后台线程写入的 Dark 生效");
	}

	void PrintSummary() {
		for (const Check& check : g_checks) {
			Emit(std::format("theme: {} {}", check.pass ? "PASS" : "FAIL", check.name));
		}
#ifndef NDEBUG
		const char* configName = "debug";
#else
		const char* configName = "release";
#endif
		Emit(std::format("theme: config={} checks={} failures={} result={}",
			configName, g_checks.size(), g_failures, g_failures == 0 ? "PASS" : "FAIL"));
	}

} // namespace

int main() {
	RunWithOverrides();
	CheckTokenTable(L"light", ui::Theme::Light(), false);
	CheckTokenTable(L"dark", ui::Theme::Dark(), true);
	RunRegistry();
	RunServiceBasics();
	RunFrameBoundary();
	RunSystemMode();
	RunThemeChangedDispatch();
	RunHighContrast();
	CheckContrast("light", ui::Theme::Light());
	CheckContrast("dark", ui::Theme::Dark());
	RunCrossThreadWrite();
	PrintSummary();
	return g_failures == 0 ? 0 : 1;
}