#ifndef FUSION_UI_CORE_ALIGN_HPP
#define FUSION_UI_CORE_ALIGN_HPP

// 布局基础取值类型（本文件是它们的**唯一宿主**，core/ 不再按类型拆小文件）。
//
//   Align —— 对齐枚举（`::ui`），布局策略与 Flow/Grid 共用；
//   Size  —— 一等尺寸（`fusion::ui` 定义，`::ui` 里 `using` 暴露；**只有 `ui::Size` 一个名字**，
//            取值写 `ui::Size::Unset` / `ui::Size::Auto` / `ui::Size::Inherit` 或直接写数字）。
//
// 两者都不依赖库内其它类型，所以既能被 facade（`ui/api/*.hpp`）包含，也能被组件层
// （`fusion/ui/components/**` 的 Options 里也有 `width`/`height`）包含。

#include <cstdint>

namespace fusion::ui {

	// R62 / docs/FACADE_SIZE.md：`widget.width` / `widget.height` 的取值域。
	//
	//   Unset（默认）  走 preferred* → 内容 SizeHint → 默认高度；
	//   数字（DIP）    显式固定尺寸，先按 min/max 夹紧；容器 stretch/align 不再覆盖；
	//   Inherit        继承父容器**同轴**的外框尺寸（父级自己是 auto 时，已在它的 rect 里解析完）；
	//   Auto           撑满父容器**同轴**的可用内尺寸（父 padding 已扣掉）。
	//
	// 浮点隐式构造让 `Add<Button>({ .width = 200 })` 直接可写；取值写 `ui::Size::Auto`
	// 这类**类内静态常量**（全部首字母大写），不存在 `ui::size::xxx` 小写别名。
	struct Size {
		enum class Kind : std::uint8_t {
			Unset,
			Fixed,
			Inherit,
			Auto,
		};

		Kind kind = Kind::Unset;
		float value = 0.0f;

		constexpr Size() = default;
		constexpr Size(float fixed) : kind(Kind::Fixed), value(fixed) {}
		constexpr Size(Kind k, float v) : kind(k), value(v) {}

		// 静态常量在类外定义：类内 constexpr 成员需要自身是完整类型。
		// **唯一写法**：`ui::Size::Unset` / `ui::Size::Auto` / `ui::Size::Inherit`
		// （不存在 `ui::size::unset` 这类小写别名，一个类型一套名字）。
		static const Size Unset;
		static const Size Inherit;
		static const Size Auto;

		// >0 的固定值才算"显式固定"（`.width = 0` 与不写等价，走内容尺寸，验收②）。
		[[nodiscard]] constexpr bool IsFixed() const {
			return kind == Kind::Fixed && value > 0.0f;
		}

		[[nodiscard]] constexpr bool IsInherit() const {
			return kind == Kind::Inherit;
		}

		[[nodiscard]] constexpr bool IsAuto() const {
			return kind == Kind::Auto;
		}

		// 是否显式指定过（Unset 之外都算；Fixed<=0 视为没指定）。
		[[nodiscard]] constexpr bool IsSet() const {
			return IsFixed() || IsInherit() || IsAuto();
		}

		bool operator==(const Size&) const = default;
	};

	// 类外定义（inline：不产生多 TU 重定义；constexpr 语义由字面量初始化保留）。
	inline constexpr Size Size::Unset{ Kind::Unset, 0.0f };
	inline constexpr Size Size::Inherit{ Kind::Inherit, 0.0f };
	inline constexpr Size Size::Auto{ Kind::Auto, 0.0f };

} // namespace fusion::ui

namespace ui {

	// R62：facade 侧写 `ui::Size` / `ui::Size::Auto`（组件层写 `fusion::ui::Size`）。
	using fusion::ui::Size;

	// 对齐枚举（布局与 Flow/Grid 共用）。
	//
	// 历史只有 Stretch/Left/Center/Right；契约 §2.3/§3.2 用 QML/CSS 口吻写 `Align::Start` /
	// `Align::End`，所以补两个**同义**枚举值，并在入口处归一化（`NormalizeAlign`）：
	// 下游所有 switch 仍然只会看到 Stretch/Left/Center/Right，不需要逐处改判。
	enum class Align {
		Stretch,
		Left,
		Center,
		Right,
		Start,   // == Left
		End,     // == Right
	};

	[[nodiscard]] constexpr Align NormalizeAlign(Align value) {
		switch (value) {
		case Align::Start:
			return Align::Left;
		case Align::End:
			return Align::Right;
		default:
			return value;
		}
	}

} // namespace ui

#endif // FUSION_UI_CORE_ALIGN_HPP
