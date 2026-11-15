#ifndef FUSION_UI_THEME_THEME_COLOR_MAP_HPP
#define FUSION_UI_THEME_THEME_COLOR_MAP_HPP

// 主题颜色解析（R19 阶段 2）：控件在构造时拿走的是**语义颜色**（来自 tokens），
// 绘制时把"构造期的颜色"映射成"当前生效主题的同角色 token"，从而做到
//
//   · 运行期切换主题不重建控件、不重排（布局几何没变）；
//   · 子树作用域：每个控件绘制前由宿主设置它自己生效的 tokens；
//   · 旧调色板（gallery 自己的颜色）也能登记角色后参与映射。
//
// 机制：
//   · `PublishThemeTokens(tokens)`（渲染线程帧首）发布当前主题，并把它的 16 个
//     token 颜色登记成"源颜色 → 角色"；多个主题切换后源表同时包含多套调色板。
//   · `RegisterThemeColorSource(color, role)` 给非 token 来源的调色板（gallery）
//     登记角色。
//   · `ResolveThemeColor(color)`（绘制期）按 RGB（忽略 alpha）查源表，命中角色后
//     返回**当前生效 tokens** 的同角色颜色，alpha 保留调用方的值（悬停/淡入淡出
//     都是 alpha 调制，不受影响）；查不到原样返回。
//
// 线程契约：
//   | 操作                     | 允许线程 | 同步机制            | 最坏阻塞 |
//   | PublishThemeTokens       | 渲染线程 | thread_local 普通写 | 0       |
//   | RegisterThemeColorSource | 渲染线程（建场景期间） | thread_local 普通写 | 0 |
//   | ResolveThemeColor        | 渲染线程 | thread_local 线性查表 | 16×N 次比较 |
//   | SetActiveThemeTokens     | 渲染线程（每控件绘制前） | thread_local 普通写 | 0 |
//
// 每窗口一条渲染线程 → thread_local 天然隔离多窗口；没有跨线程共享，不加锁、不分配
// （源表固定容量，溢出时静默丢弃并可用 OverflowCount() 观察）。

#include "fusion/ui/theme/theme.hpp"

#include <cstddef>
#include <cstdint>

namespace ui::detail {

	enum class ThemeColorRole : int {
		Background = 0,
		Foreground,
		Card,
		Popover,
		Primary,
		PrimaryForeground,
		Secondary,
		Muted,
		MutedForeground,
		Accent,
		Destructive,
		DestructiveForeground,
		Border,
		Input,
		Ring,
		Selection,
		Count,
	};

	inline constexpr std::size_t kThemeColorRoleCount = static_cast<std::size_t>(ThemeColorRole::Count);

	[[nodiscard]] inline D2D1_COLOR_F ThemeRoleColor(const ThemeTokens& tokens, ThemeColorRole role) {
		switch (role) {
		case ThemeColorRole::Background:
			return tokens.background;
		case ThemeColorRole::Foreground:
			return tokens.foreground;
		case ThemeColorRole::Card:
			return tokens.card;
		case ThemeColorRole::Popover:
			return tokens.popover;
		case ThemeColorRole::Primary:
			return tokens.primary;
		case ThemeColorRole::PrimaryForeground:
			return tokens.primaryForeground;
		case ThemeColorRole::Secondary:
			return tokens.secondary;
		case ThemeColorRole::Muted:
			return tokens.muted;
		case ThemeColorRole::MutedForeground:
			return tokens.mutedForeground;
		case ThemeColorRole::Accent:
			return tokens.accent;
		case ThemeColorRole::Destructive:
			return tokens.destructive;
		case ThemeColorRole::DestructiveForeground:
			return tokens.destructiveForeground;
		case ThemeColorRole::Border:
			return tokens.border;
		case ThemeColorRole::Input:
			return tokens.input;
		case ThemeColorRole::Ring:
			return tokens.ring;
		case ThemeColorRole::Selection:
			return tokens.selection;
		case ThemeColorRole::Count:
			break;
		}
		return tokens.background;
	}

	struct ThemeColorSource {
		D2D1_COLOR_F color{};
		ThemeColorRole role = ThemeColorRole::Background;
	};

	struct ThemeDrawState {
		// 当前主题（全局；App 帧首发布）。
		ThemeTokens global{};
		// 当前控件生效的 tokens（子树作用域；宿主绘制前设置）。
		ThemeTokens active{};
		// 源颜色 → 角色（多套调色板共用；先到先得）。
		ThemeColorSource sources[96]{};
		std::size_t sourceCount = 0;
		std::uint64_t overflow = 0;
	};

	inline ThemeDrawState& ThemeDrawStateRef() {
		thread_local ThemeDrawState state;
		return state;
	}

	[[nodiscard]] inline bool SameThemeRgb(D2D1_COLOR_F lhs, D2D1_COLOR_F rhs) {
		return lhs.r == rhs.r && lhs.g == rhs.g && lhs.b == rhs.b;
	}

	inline void RegisterThemeColorSource(D2D1_COLOR_F color, ThemeColorRole role) {
		ThemeDrawState& state = ThemeDrawStateRef();
		for (std::size_t index = 0; index < state.sourceCount; ++index) {
			if (SameThemeRgb(state.sources[index].color, color)) {
				return;   // 已有角色：先到先得（同一颜色在不同主题里角色相同的场景占绝大多数）
			}
		}
		if (state.sourceCount >= std::size(state.sources)) {
			++state.overflow;
			return;
		}
		state.sources[state.sourceCount++] = ThemeColorSource{ color, role };
	}

	inline void PublishThemeTokens(const ThemeTokens& tokens) {
		ThemeDrawState& state = ThemeDrawStateRef();
		state.global = tokens;
		state.active = tokens;
		// 当前主题自身的 token 也要成为源：控件用当前主题构造时颜色就是这些值，
		// 下一次切换仍然要能查到角色。
		for (std::size_t index = 0; index < kThemeColorRoleCount; ++index) {
			const auto role = static_cast<ThemeColorRole>(index);
			RegisterThemeColorSource(ThemeRoleColor(tokens, role), role);
		}
	}

	[[nodiscard]] inline const ThemeTokens& GlobalThemeTokens() {
		return ThemeDrawStateRef().global;
	}

	inline void SetActiveThemeTokens(const ThemeTokens& tokens) {
		ThemeDrawStateRef().active = tokens;
	}

	[[nodiscard]] inline const ThemeTokens& ActiveThemeTokens() {
		return ThemeDrawStateRef().active;
	}

	[[nodiscard]] inline std::uint64_t ThemeColorSourceOverflowCount() {
		return ThemeDrawStateRef().overflow;
	}

	// 绘制期颜色解析：忽略 alpha 匹配源颜色，命中后换成本控件生效 tokens 的同角色颜色。
	[[nodiscard]] inline D2D1_COLOR_F ResolveThemeColor(const D2D1_COLOR_F& color) {
		const ThemeDrawState& state = ThemeDrawStateRef();
		for (std::size_t index = 0; index < state.sourceCount; ++index) {
			const ThemeColorSource& source = state.sources[index];
			if (SameThemeRgb(source.color, color)) {
				D2D1_COLOR_F resolved = ThemeRoleColor(state.active, source.role);
				resolved.a = color.a;
				return resolved;
			}
		}
		return color;
	}

	// 绘制前设置"本控件生效主题"的作用域守卫；析构恢复全局主题。
	class ThemeDrawScope {
	public:
		explicit ThemeDrawScope(const ThemeTokens& tokens)
			: previous_(ActiveThemeTokens()) {
			SetActiveThemeTokens(tokens);
		}

		~ThemeDrawScope() {
			SetActiveThemeTokens(previous_);
		}

		ThemeDrawScope(const ThemeDrawScope&) = delete;
		ThemeDrawScope& operator=(const ThemeDrawScope&) = delete;

	private:
		ThemeTokens previous_{};
	};

} // namespace ui::detail

#endif  // FUSION_UI_THEME_THEME_COLOR_MAP_HPP
