#ifndef FUSION_UI_CORE_GRID_TRACK_HPP
#define FUSION_UI_CORE_GRID_TRACK_HPP

// Grid 的纯值类型（契约 §2.4）：轨道定义 + 子项占位区间。
// 放在 core 是因为 facade（`gridColumn` / `gridRow`）与布局策略都要用，且不依赖库内其它类型。

namespace fusion::ui {

	// 一条列轨道 / 行轨道。
	//
	//   Fixed(px)      固定像素
	//   Fr(k)          按比例分剩余（等价 flex 的 grow）
	//   Auto()         内容自然尺寸，受可用空间约束
	//   MinContent()   该轨道子项最小尺寸的最大值
	//   MaxContent()   该轨道子项最大尺寸的最大值
	struct GridTrack {
		enum class Kind {
			Fixed,
			Fr,
			Auto,
			MinContent,
			MaxContent,
		};

		Kind kind = Kind::Auto;
		float value = 0.0f;

		[[nodiscard]] static constexpr GridTrack Fixed(float px) {
			return GridTrack{ Kind::Fixed, px };
		}

		[[nodiscard]] static constexpr GridTrack Fr(float ratio) {
			return GridTrack{ Kind::Fr, ratio };
		}

		[[nodiscard]] static constexpr GridTrack Auto() {
			return GridTrack{ Kind::Auto, 0.0f };
		}

		[[nodiscard]] static constexpr GridTrack MinContent() {
			return GridTrack{ Kind::MinContent, 0.0f };
		}

		[[nodiscard]] static constexpr GridTrack MaxContent() {
			return GridTrack{ Kind::MaxContent, 0.0f };
		}

		[[nodiscard]] constexpr bool IsContentTrack() const {
			return kind == Kind::Auto || kind == Kind::MinContent || kind == Kind::MaxContent;
		}

		bool operator==(const GridTrack&) const = default;
	};

	// 子项占位区间：**1-based、左闭右开** `[start, end)`。
	//   gridColumn = 1        → {1, 2}（占一格）
	//   gridColumn = {1, 3}   → 跨两格（列 1、列 2）
	//   gridColumn = {}       → 自动排布
	struct GridSpan {
		int start = 0;
		int end = 0;

		constexpr GridSpan() = default;
		constexpr GridSpan(int single) : start(single), end(single + 1) {}          // NOLINT
		constexpr GridSpan(int first, int lastExclusive) : start(first), end(lastExclusive) {}

		[[nodiscard]] constexpr bool IsAuto() const {
			return start <= 0;
		}

		[[nodiscard]] constexpr int Count() const {
			return end > start ? end - start : 1;
		}

		bool operator==(const GridSpan&) const = default;
	};

} // namespace fusion::ui

#endif // FUSION_UI_CORE_GRID_TRACK_HPP
