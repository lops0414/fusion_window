#ifndef FUSION_UI_CORE_ANIMATION_HPP
#define FUSION_UI_CORE_ANIMATION_HPP

// 动画 API（M1 公开面）：`animate(Property<T>&, keyframes, timing)` + `Animation` 句柄。
// 设计见 docs/ANIMATION_API.md；本文件只做"把用户意图变成一次提交"，不碰 COM。
//
// 线程（R4）：`animate()` / `cancel()` / `finish()` / `reverse()` / `OnFinish` 任意线程可调，
// 只做无锁入队与原子置位；真正的 storyboard 创建、采样、写回发生在场景线程帧首（Pump）。
// 值写回走 `ui::Property` 的 setter（帧首、CommitFrame 之前），布局/渲染/命中读的是本帧提交值。
//
// M2 能力边界：标量关键帧（任意段）+ 有限轮次 + 无限循环（iterations < 0）。颜色/布局
// 通道不在本文件；语义越界一律 `Rejected`（不静默降级）：
//   · iterations < 0            → 无限循环（原生 RepeatBetweenKeyframes，永不 finished）
//   · iterations == 0           → Rejected（"0 轮"没有可观察语义，不静默当 1 轮）
//   · iterations 非整数（2.5）  → Rejected（不 ceil）
//   · iterations > 16           → Rejected（有限轮次在构建期展开，超过展开上限显式拒绝）

#include "fusion/ui/detail/animation_backend.hpp"
#include "fusion/ui/core/property.hpp"

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace ui {

	// 通用关键帧：`{ float offset; T value; }`。offset 属于 [0,1]，数组内必须非降。
	template <typename T>
	struct KeyframeOf {
		float offset = 0.0f;
		T value{};
	};

	// 有限轮次在构建期展开的上限（超过显式 Rejected，不静默截断）。
	inline constexpr int kMaxFiniteIterations = 16;

	namespace detail {

		// 归一化 + 补齐端点：把用户关键帧变成"以 0 开头、以 1 结尾"的一段。
		inline std::vector<std::pair<float, double>> NormalizeKeys(
			std::vector<std::pair<float, double>> keys, double current) {
			if (keys.empty()) {
				return {};
			}
			std::sort(keys.begin(), keys.end(), [](const auto& lhs, const auto& rhs) {
				return lhs.first < rhs.first;
			});
			for (auto& key : keys) {
				key.first = (std::clamp)(key.first, 0.0f, 1.0f);
			}
			if (keys.size() == 1) {
				// 单关键帧 = "当前值 → 该值"（JS 语义是空操作，UI 语义才有用）。
				keys.front().first = 1.0f;
				keys.insert(keys.begin(), { 0.0f, current });
			}
			if (keys.front().first > 0.0f) {
				keys.insert(keys.begin(), { 0.0f, current });
			}
			if (keys.back().first < 1.0f) {
				keys.push_back({ 1.0f, keys.back().second });
			}
			return keys;
		}

		// 归一化 + 补齐端点 + 按轮次展开 direction（有限轮次在构建期展开）。
		inline std::vector<std::pair<double, double>> ExpandKeyframes(
			std::vector<std::pair<float, double>> keys,
			double current, Direction direction, double duration, double iterations) {
			keys = NormalizeKeys(std::move(keys), current);
			if (keys.empty()) {
				return {};
			}
			const int rounds = (std::clamp)(static_cast<int>(iterations), 1, kMaxFiniteIterations);

			std::vector<std::pair<double, double>> expanded;
			expanded.reserve(keys.size() * static_cast<size_t>(rounds) + 2);
			for (int round = 0; round < rounds; ++round) {
				const bool reverseRound = (direction == Direction::Reverse)
					|| (direction == Direction::Alternate && (round % 2) == 1)
					|| (direction == Direction::AlternateReverse && (round % 2) == 0);
				const double roundStart = round * duration;
				if (!reverseRound) {
					for (const auto& key : keys) {
						expanded.emplace_back(roundStart + key.first * duration, key.second);
					}
				}
				else {
					for (auto it = keys.rbegin(); it != keys.rend(); ++it) {
						expanded.emplace_back(roundStart + (1.0 - it->first) * duration, it->second);
					}
				}
			}
			// 轮次接缝：上一轮末值与下一轮首值同刻时，把末值挪到 t-ε 保留一帧，
// 否则 iterations=2 的第一轮永远看不到终点值（a→b 变成 a→a 不动）。
			std::vector<std::pair<double, double>> deduped;
			deduped.reserve(expanded.size() + 4);
			for (const auto& key : expanded) {
				if (!deduped.empty() && key.first - deduped.back().first <= 1e-9) {
					if (std::fabs(key.second - deduped.back().second) > 1e-12) {
						deduped.back().first -= 1e-6;
					}
					else {
						deduped.back().second = key.second;
						continue;
					}
				}
				deduped.push_back(key);
			}
			return deduped;
		}

		// 无限循环：只展开**一个循环周期**的关键帧，重复交给 UIAnimation 的
		// `RepeatBetweenKeyframes` 原生完成（真无限，不重建、不丢帧）。
		//   Normal / Reverse      → 周期 = 1 轮
		//   Alternate*           → 周期 = 2 轮（正向 + 反向，接缝值相同 → 无跳变）
		// 与有限展开的差别：接缝**不做 ε 挪移**（时间必须严格递增，循环边界由 repeat 负责）；
		// 同刻且同值的重复关键帧直接合并。
		inline std::vector<std::pair<double, double>> ExpandCycle(
			std::vector<std::pair<float, double>> keys,
			double current, Direction direction, double duration, int cycleRounds) {
			keys = NormalizeKeys(std::move(keys), current);
			if (keys.empty() || duration <= 0.0) {
				return {};
			}
			std::vector<std::pair<double, double>> cycle;
			cycle.reserve(keys.size() * static_cast<size_t>((std::max)(cycleRounds, 1)) + 2);
			auto append = [&cycle](double time, double value) {
				if (!cycle.empty() && time - cycle.back().first <= 1e-9) {
					if (std::fabs(value - cycle.back().second) <= 1e-12) {
						return;   // 完全重复的接缝点
					}
					// Normal 循环的"末值 → 首值"跳变点：不放进 storyboard，
					// RepeatBetweenKeyframes 会从周期起点重新开始（与 CSS 一致）。
					cycle.back().second = value;
					return;
				}
				cycle.emplace_back(time, value);
			};
			for (int round = 0; round < cycleRounds; ++round) {
				const bool reverseRound = (direction == Direction::Reverse)
					|| (direction == Direction::Alternate && (round % 2) == 1)
					|| (direction == Direction::AlternateReverse && (round % 2) == 0);
				const double roundStart = round * duration;
				if (!reverseRound) {
					for (const auto& key : keys) {
						append(roundStart + key.first * duration, key.second);
					}
				}
				else {
					for (auto it = keys.rbegin(); it != keys.rend(); ++it) {
						append(roundStart + (1.0 - it->first) * duration, it->second);
					}
				}
			}
			return cycle;
		}

		template <typename T>
		constexpr int AnimationKindOf() {
			return std::is_same_v<T, int> ? 1 : 0;
		}

	} // namespace detail

	// ---- 句柄：值语义、可拷贝；析构不取消（与 Connection 同一取舍）----
	class Animation {
	public:
		Animation() = default;

		Animation(AnimationRuntime* runtime, uint32_t slot, uint32_t generation, uint64_t bindToken)
			: state_(std::make_shared<State>(runtime, slot, generation, bindToken)),
			  runtime_(runtime), slot_(slot), generation_(generation), bindToken_(bindToken) {
		}

		[[nodiscard]] Property<float>& progress() const {
			return state_->progress;
		}

		[[nodiscard]] Property<bool>& finished() const {
			return state_->finished;
		}

		// 已完成轮次数（无限循环下持续递增；有限轮次动画结束时 = iterations）。
		// 无限循环里 `progress` 归一化到**本轮** 0..1（Alternate 反向轮的值在回落，
		// 但 progress 仍是该轮的时间比例 0→1）。
		[[nodiscard]] Property<uint64_t>& iterationsCompleted() const {
			return state_->iterationsCompleted;
		}

		// 任意线程；冻结在当前提交值（不回底层值）。
		void cancel() {
			if (runtime_ != nullptr) {
				runtime_->RequestControl(slot_, generation_, bindToken_, 1);
			}
		}

		// 任意线程；跳终值并完成。
		void finish() {
			if (runtime_ != nullptr) {
				runtime_->RequestControl(slot_, generation_, bindToken_, 2);
			}
		}

		// 任意线程；以当前值为起点、沿原路退回（剩余时长 = 已播放时长），可反复调用。
		void reverse() {
			if (runtime_ != nullptr) {
				runtime_->RequestControl(slot_, generation_, bindToken_, 3);
			}
		}

		// 任意线程订阅；回调在场景线程帧尾派发（EndDraw 之后、不持锁）。
		Connection OnFinish(std::function<void(const AnimationFinish&)> callback) {
			if (runtime_ == nullptr) {
				return {};
			}
			return runtime_->RegisterFinishCallback(slot_, generation_, bindToken_, std::move(callback));
		}

	private:
		struct State {
			State(AnimationRuntime* runtime, uint32_t slot, uint32_t generation, uint64_t bindToken)
				: progress([runtime, slot, generation, bindToken] {
					  return runtime->ProgressOf(slot, generation, bindToken);
				  }),
				  finished([runtime, slot, generation, bindToken] {
					  return runtime->FinishedOf(slot, generation, bindToken);
				  }),
				  iterationsCompleted([runtime, slot, generation, bindToken] {
					  return runtime->IterationsCompletedOf(slot, generation, bindToken);
				  }) {
			}

			Property<float> progress;
			Property<bool> finished;
			Property<uint64_t> iterationsCompleted;
		};

		std::shared_ptr<State> state_{};
		AnimationRuntime* runtime_ = nullptr;
		uint32_t slot_ = 0;
		uint32_t generation_ = 0;
		uint64_t bindToken_ = 0;
	};

	// 分组壳（M1 只做"一起取消 / 一起订阅"；时间轴交错在 M3）。
	class AnimationGroup {
	public:
		void add(Animation animation) {
			items_.push_back(std::move(animation));
		}

		void cancel() {
			for (auto& item : items_) {
				item.cancel();
			}
		}

		[[nodiscard]] bool finished() const {
			for (const auto& item : items_) {
				if (!static_cast<bool>(item.finished())) {
					return false;
				}
			}
			return true;
		}

		void OnFinish(std::function<void(const AnimationFinish&)> callback) {
			for (auto& item : items_) {
				item.OnFinish(callback);
			}
		}

	private:
		std::vector<Animation> items_;
	};

	// ---- 唯一入口：任意线程、任意 Property<T>（M1：float / int）----
	template <typename T>
		requires (std::same_as<T, float> || std::same_as<T, int>)
	Animation animate_for(void* owner, Property<T>& target, std::initializer_list<KeyframeOf<T>> keyframes, Timing timing = {}) {
		AnimationRuntime* currentRuntime = AnimationRuntime::CurrentRuntime();
		AnimationRuntime& runtime = currentRuntime != nullptr ? *currentRuntime : AnimationRuntime::Instance();
		// 9e：reduced-motion（环境变量 FUSION_REDUCED_MOTION=1 或系统"显示动画"关闭）——
		// 不跑补间，直接落终值 + 一帧内 Completed（trace 只有终值）。
		if (AnimationRuntime::ReducedMotion()) {
			timing.duration = 0.0;
			timing.delay = 0.0;
			timing.iterations = 1.0;
		}
		// ---- iterations 语义（见文件头）：负=无限、0/非整数/超上限=显式 Rejected ----
		const bool infinite = timing.iterations < 0.0;
		// 无限循环走保留槽池：删除期大量短淡出动画轮转不到它。
		const uint32_t slot = runtime.AcquireSlot(infinite);
		const uint32_t generation = runtime.GenerationOf(slot);
		const uint64_t bindToken = runtime.BindToken();

		std::vector<std::pair<float, double>> raw;
		raw.reserve(keyframes.size());
		for (const auto& keyframe : keyframes) {
			raw.emplace_back(keyframe.offset, static_cast<double>(keyframe.value));
		}
		const double current = static_cast<double>(static_cast<T>(target));

		// ---- iterations 语义（见文件头）：负=无限、0/非整数/超上限=显式 Rejected ----
		if (infinite || timing.iterations == 0.0
			|| timing.iterations != std::floor(timing.iterations)
			|| timing.iterations > static_cast<double>(kMaxFiniteIterations)) {
			if (!infinite) {
				runtime.RejectSlot(slot, generation, bindToken);
				return Animation(&runtime, slot, generation, bindToken);
			}
			if (timing.duration <= 0.0) {
				// 零时长 × 无限轮没有可观察语义：显式 Rejected（不静默变成"瞬时完成"）。
				runtime.RejectSlot(slot, generation, bindToken);
				return Animation(&runtime, slot, generation, bindToken);
			}
		}

		detail::AnimationRequest request;
		request.slot = slot;
		request.generation = generation;
		request.bindToken = bindToken;
		request.owner = owner;
		request.propertyId = &target;
		request.kind = detail::AnimationKindOf<T>();
		request.infinite = infinite;
		request.roundDuration = timing.duration;
		request.iterations = infinite ? -1.0 : timing.iterations;
		if (infinite) {
			// 一个周期：Normal/Reverse 1 轮，Alternate* 2 轮（正向+反向）。
			const int cycleRounds = (timing.direction == Direction::Alternate
				|| timing.direction == Direction::AlternateReverse) ? 2 : 1;
			request.keys = detail::ExpandCycle(std::move(raw), current, timing.direction, timing.duration, cycleRounds);
			request.cycleDuration = request.keys.empty() ? 0.0 : request.keys.back().first;
			request.duration = request.cycleDuration;   // 循环周期（供诊断/日志）
		}
		else {
			request.keys = detail::ExpandKeyframes(std::move(raw), current, timing.direction, timing.duration, timing.iterations);
			// P0-4：总时长 = 单轮 × 轮次（以展开后的末键时刻为准，含 Alternate 取整）。
			request.duration = request.keys.empty() ? 0.0 : request.keys.back().first;
		}
		request.delay = timing.delay;
		request.easing = timing.easing;
		request.fill = timing.fill;

		// 展开后关键帧不足（例如空 initializer_list）：显式 Rejected，不建空 storyboard。
		// 有限动画的 duration==0 仍走 StartRequest 的"瞬时落终值 + Completed"（9e reduced-motion）。
		if (request.keys.size() < 2) {
			runtime.RejectSlot(slot, generation, bindToken);
			return Animation(&runtime, slot, generation, bindToken);
		}

		auto setter = detail::PropertyAccess::Writer(target);
		request.write = [setter](const double& value) {
			setter(static_cast<T>(value));
		};
		(void)runtime.Submit(std::move(request));
		return Animation(&runtime, slot, generation, bindToken);
	}

	template <typename T>
		requires (std::same_as<T, float> || std::same_as<T, int>)
	Animation animate(Property<T>& target, std::initializer_list<KeyframeOf<T>> keyframes, Timing timing = {}) {
		return animate_for(nullptr, target, std::move(keyframes), timing);
	}

	template <typename T>
		requires (std::same_as<T, float> || std::same_as<T, int>)
	Animation animate_to(Property<T>& target, T value, Timing timing = {}) {
		return animate(target, { KeyframeOf<T>{ 0.0f, value } }, timing);
	}

} // namespace ui

#endif  // FUSION_UI_CORE_ANIMATION_HPP
