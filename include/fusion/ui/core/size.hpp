#ifndef FUSION_UI_CORE_SIZE_HPP
#define FUSION_UI_CORE_SIZE_HPP

// 一等尺寸（R62 / docs/FACADE_SIZE.md）：`widget.width` / `widget.height` 的取值域。
//
//   Unset（默认）  走 preferred* → 内容 SizeHint → 默认高度；
//   数字（DIP）    显式固定尺寸，先按 min/max 夹紧；容器 stretch/align 不再覆盖；
//   Inherit        继承父容器**同轴**的外框尺寸（父级自己是 auto 时，已在它的 rect 里解析完）；
//   Auto           撑满父容器**同轴**的可用内尺寸（父 padding 已扣掉）。
//
// 浮点隐式构造让 `Add<Button>({ .width = 200 })` 直接可写；枚举值写 `ui::Size::Inherit`。
//
// 只放这一个 struct，不引任何依赖：facade 层（`::ui`）与组件层（`fusion::ui::detail`）
// 都要能用（组件的 Options 里也有 width/height 字段）。

#include <cstdint>

namespace fusion::ui {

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
	inline constexpr Size Size::Inherit{ Kind::Inherit, 0.0f };
	inline constexpr Size Size::Auto{ Kind::Auto, 0.0f };

	// 契约 §2.5 的写法：`.idealWidth = ui::size::unset`（= 按 Measure）。
	namespace size {
		inline constexpr Size unset{};
		inline constexpr Size autoSize{ Size::Kind::Auto, 0.0f };
		inline constexpr Size inherit{ Size::Kind::Inherit, 0.0f };
	} // namespace size

} // namespace fusion::ui

#endif  // FUSION_UI_CORE_SIZE_HPP
