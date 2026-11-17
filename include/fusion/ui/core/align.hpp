#ifndef FUSION_UI_CORE_ALIGN_HPP
#define FUSION_UI_CORE_ALIGN_HPP

// 对齐枚举（布局与 Flow/Grid 共用）。
//
// 历史只有 Stretch/Left/Center/Right；契约 §2.3/§3.2 用 QML/CSS 口吻写 `Align::Start` /
// `Align::End`，所以补两个**同义**枚举值，并在入口处归一化（`NormalizeAlign`）：
// 下游所有 switch 仍然只会看到 Stretch/Left/Center/Right，不需要逐处改判。

namespace ui {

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
