#pragma once

// 动画 API（M1 公开面）：`animate(Property<T>&, keyframes, timing)` + `Animation` 句柄。
// 设计见 docs/ANIMATION_API.md；本文件只做"把用户意图变成一次提交"，不碰 COM。
//
// 线程（R4）：`animate()` / `cancel()` / `finish()` / `reverse()` / `OnFinish` 任意线程可调，
// 只做无锁入队与原子置位；真正的 storyboard 创建、采样、写回发生在场景线程帧首（Pump）。
// 值写回走 `ui::Property` 的 setter（帧首、CommitFrame 之前），布局/渲染/命中读的是本帧提交值。
//
// M1 能力边界：标量单段（≤2 关键帧）、float/int。多关键帧/循环/颜色/布局通道在 M2/M3
// 落地，超额一律 `Rejected`（不静默降级）。

#include "ui/detail/animation_backend.hpp"
#include "ui/property.hpp"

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

	namespace detail {

		// 归一化 + 补齐端点 + 按轮次展开 iterations/direction（M2：有限轮次在构建期展开）。
		inline std::vector<std::pair<double, double>> ExpandKeyframes(
			std::vector<std::pair<float, double>> keys,
			double current, Direction direction, double duration, double iterations) {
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

			const bool forever = iterations < 0.0;
			int rounds = forever ? 4 : static_cast<int>(std::ceil(iterations));
			rounds = (std::clamp)(rounds, 1, 8);   // 展开上限；kForever 的近似，原生 repeat 在 M3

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
				  }) {
			}

			Property<float> progress;
			Property<bool> finished;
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
		AnimationRuntime& runtime = AnimationRuntime::Instance();
		// 9e：reduced-motion（环境变量 FUSION_REDUCED_MOTION=1 或系统"显示动画"关闭）——
		// 不跑补间，直接落终值 + 一帧内 Completed（trace 只有终值）。
		if (AnimationRuntime::ReducedMotion()) {
			timing.duration = 0.0;
			timing.delay = 0.0;
			timing.iterations = 1.0;
		}
		const uint32_t slot = runtime.AcquireSlot();
		const uint32_t generation = runtime.GenerationOf(slot);
		const uint64_t bindToken = runtime.BindToken();

		std::vector<std::pair<float, double>> raw;
		raw.reserve(keyframes.size());
		for (const auto& keyframe : keyframes) {
			raw.emplace_back(keyframe.offset, static_cast<double>(keyframe.value));
		}
		const double current = static_cast<double>(static_cast<T>(target));

		detail::AnimationRequest request;
		request.slot = slot;
		request.generation = generation;
		request.bindToken = bindToken;
		request.owner = owner;
		request.propertyId = &target;
		request.kind = detail::AnimationKindOf<T>();
		request.keys = detail::ExpandKeyframes(std::move(raw), current, timing.direction, timing.duration, timing.iterations);
		// P0-4：总时长 = 单轮 × 轮次（以展开后的末键时刻为准，含 Alternate 取整）。
		request.duration = request.keys.empty() ? 0.0 : request.keys.back().first;
		request.delay = timing.delay;
		request.easing = timing.easing;
		request.fill = timing.fill;

		// P0-4：kForever 在 M2 不静默降级——显式 Rejected（原生 repeat 在 M3）。
		if (timing.iterations < 0.0) {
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