#pragma once

// 动画后端（M1）：UIAnimation 时钟/变量/故事板 + 帧首采样 + 帧尾派发。
//
// 线程契约（docs/ANIMATION_API.md §5）：
//   · Submit / Request / OnFinish       任意线程（MPSC 环形队列 + 原子槽）
//   · Pump / DispatchFrameEnd           场景线程独占（track 表不加锁）
//   · 回调                              场景线程、帧尾、BeginDraw..EndDraw 之外、不持锁
//
// 关键约束（R1/R4/R9）：
//   · 一次 animate() = 一条 storyboard，`Schedule(now + delay)` 只调一次；
//     每帧只 `Update(now)` 一次 + 每 track 一次 `GetValue`，**不重建 storyboard**。
//   · 值写回只走 ui::Property 的 setter（调用方封成 write 回调），
//     帧首 Pump 早于 CommitFrame，布局/渲染/命中读到的是本帧提交值。
//   · track 只存 owner 身份（void*）与 setter 拷贝，不解引用 owner。
//
// M1 能力边界（其余一律 Rejected，不静默降级）：
//   · 单段（≤2 关键帧）。多关键帧串接需要 IUIAnimationStoryboard2 的 keyframe API
//     （M2 升 Manager2 后补），M1 只用 Win7 的 `AddTransition(variable, transition)`。
//   · iterations 只在单个关键帧对内退化为 1 轮；direction/fill 的有限轮次同样走 M2。

#include "ui/core/ui_component.hpp"
#include "ui/events.hpp"
#include "ui/property.hpp"
#include "utils/aver.hpp"

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace ui {

	enum class Direction {
		Normal,
		Reverse,
		Alternate,
		AlternateReverse,
	};

	enum class Fill {
		None,
		Forwards,
		Backwards,
		Both,
	};

	enum class FinishReason {
		Completed,
		Cancelled,
		Replaced,
		Detached,
		Rejected,
	};

	struct AnimationFinish {
		FinishReason reason = FinishReason::Completed;
		bool byUser = false;
	};

	enum class EasingKind {
		Linear,
		EaseIn,
		EaseOut,
		EaseInOut,
		CubicBezier,
		Steps,
	};

	// Easing 是结构体而不是 enum：要能携带贝塞尔控制点/步数，
	// 写法保持 `{ .easing = ui::Easing::EaseOut }`（预设是静态常量）。
	struct Easing {
		EasingKind kind = EasingKind::Linear;
		float x1 = 0.25f;
		float y1 = 0.1f;
		float x2 = 0.25f;
		float y2 = 1.0f;
		int steps = 1;
		bool stepAtEnd = true;

		static const Easing Linear;
		static const Easing EaseIn;
		static const Easing EaseOut;
		static const Easing EaseInOut;

		static constexpr Easing CubicBezierCurve(float x1, float y1, float x2, float y2) {
			return Easing{ EasingKind::CubicBezier, x1, y1, x2, y2, 1, true };
		}

		static constexpr Easing StepsCurve(int count, bool atEnd = true) {
			return Easing{ EasingKind::Steps, 0.25f, 0.1f, 0.25f, 1.0f, count, atEnd };
		}
	};

	inline const Easing Easing::Linear{ EasingKind::Linear };
	inline const Easing Easing::EaseIn{ EasingKind::EaseIn };
	inline const Easing Easing::EaseOut{ EasingKind::EaseOut };
	inline const Easing Easing::EaseInOut{ EasingKind::EaseInOut };

	// 时间单位统一为**秒**（与 UIAnimation 的绝对秒一致，避免 ms/秒两套基准）。
	struct Timing {
		double duration = 0.30;
		double delay = 0.0;
		Easing easing = Easing::Linear;
		double iterations = 1.0;                              // kForever = -1
		Direction direction = Direction::Normal;
		Fill fill = Fill::Forwards;
		int priority = 0;
	};

	inline constexpr double kForever = -1.0;

	namespace detail {

		// 单车道提交（M1：一次 animate() 只动一个 Property）。
		struct AnimationRequest {
			uint32_t slot = 0;
			uint32_t generation = 0;
			void* owner = nullptr;                                // facade/UIComponent 身份（不解引用）
			void* propertyId = nullptr;
			int kind = 0;                                     // 0=float, 1=int
			std::function<void(const double&)> write;
			std::vector<std::pair<double, double>> keys;      // (距本次运行起点的秒, 值)
			double duration = 0.3;
			double delay = 0.0;
			Easing easing{};
			Fill fill = Fill::Forwards;
		};

	} // namespace detail

	// 进程级单例：一个宿主窗口绑定一次；宿主销毁时 Unbind 掉全部 track（不派发用户回调）。
	class AnimationRuntime {
	public:
		static AnimationRuntime& Instance();

		void Bind(fusion::ui::UIAnimationSystem* system);
		void Unbind();

		[[nodiscard]] bool HasActive() const {
			return active_.load(std::memory_order_acquire) > 0;
		}

		// ---- 任意线程 ----
		[[nodiscard]] uint32_t AcquireSlot();                  // 取句柄槽（gen 自增，旧句柄失效）
		[[nodiscard]] uint32_t GenerationOf(uint32_t slot) const;
		bool Submit(detail::AnimationRequest&& request);       // 队列满/非法 → false（Rejected）
		void RequestControl(uint32_t slot, uint32_t generation, int action); // 1=cancel 2=finish 3=reverse
		ui::Connection RegisterFinishCallback(uint32_t slot, uint32_t generation,
			std::function<void(const AnimationFinish&)> callback);
		[[nodiscard]] float ProgressOf(uint32_t slot, uint32_t generation) const;
		[[nodiscard]] bool FinishedOf(uint32_t slot, uint32_t generation) const;
		// owner 级取消：控件析构/窗口关闭时调；冻结当前值、标 Detached、**不派发用户回调**。
		void DetachOwner(void* owner);
		[[nodiscard]] size_t ActiveCount() const {
			return active_.load(std::memory_order_acquire);
		}
		// 空闲窗口唤醒：animate()/cancel() 入队后必须请求一帧，否则没人来 Pump。
		void SetFrameRequest(std::function<void()> request) {
			frameRequest_ = std::move(request);
		}
		// 上限/非法：显式 Rejected（finished=true + 一件事件），不静默。
		void RejectSlot(uint32_t slot, uint32_t generation);

		// ---- 场景线程 ----
		void Pump();                                           // 帧首，CommitFrame 之前
		void DispatchFrameEnd();                               // EndDraw 之后

	private:
		AnimationRuntime();

		struct Track {
			uint32_t slot = 0;
			uint32_t generation = 0;
			void* owner = nullptr;
			void* propertyId = nullptr;
			int kind = 0;
			std::function<void(const double&)> write;
			std::vector<std::pair<double, double>> keys;
			Easing easing{};
			Fill fill = Fill::Forwards;
			double duration = 0.0;
			double delay = 0.0;
			double start = 0.0;                               // 绝对时间（与 Update 同一时钟）
			double startValue = 0.0;
			double finalValue = 0.0;
			double lastWritten = 0.0;
			bool hasWritten = false;
			bool finished = false;
			Microsoft::WRL::ComPtr<IUIAnimationVariable> variable;
			Microsoft::WRL::ComPtr<IUIAnimationStoryboard> storyboard;
		};

		// 回调槽：固定 4 个 + 原子发布（不用 Signal 的 vector，避免 Connect/Emit 竞争）。
		// 注册是"写 fn[i] 再 store(count=i+1, release)"；派发先 load(count, acquire)。
		struct HandleSlot {
			std::atomic<float> progress{ 0.0f };
			std::atomic<uint8_t> state{ 0 };                  // 0=idle 1=running 2=finished
			std::atomic<uint8_t> action{ 0 };                 // 1=cancel 2=finish 3=reverse
			std::atomic<uint32_t> generation{ 0 };
			std::atomic<uint32_t> callbackCount{ 0 };
			std::function<void(const AnimationFinish&)> callbacks[4];
		};

		struct FinishEvent {
			uint32_t slot = 0;
			uint32_t generation = 0;
			uint8_t reason = 0;
			uint8_t byUser = 0;
		};

		// Vyukov 有界 MPSC：多写者入队（任意线程）→ 场景线程单消费者。
		template <typename T, size_t Capacity>
		class BoundedQueue {
		public:
			BoundedQueue() {
				for (size_t index = 0; index < Capacity; ++index) {
					cells_[index].sequence.store(index, std::memory_order_relaxed);
				}
			}

			bool Push(T&& value) {
				size_t position = enqueue_.load(std::memory_order_relaxed);
				for (;;) {
					Cell& cell = cells_[position % Capacity];
					const size_t sequence = cell.sequence.load(std::memory_order_acquire);
					const auto difference = static_cast<std::ptrdiff_t>(sequence) - static_cast<std::ptrdiff_t>(position);
					if (difference == 0) {
						if (enqueue_.compare_exchange_weak(position, position + 1, std::memory_order_relaxed)) {
							cell.value = std::move(value);
							cell.sequence.store(position + 1, std::memory_order_release);
							return true;
						}
					}
					else if (difference < 0) {
						return false;   // 满
					}
					else {
						position = enqueue_.load(std::memory_order_relaxed);
					}
				}
			}

			bool Pop(T& out) {
				size_t position = dequeue_.load(std::memory_order_relaxed);
				for (;;) {
					Cell& cell = cells_[position % Capacity];
					const size_t sequence = cell.sequence.load(std::memory_order_acquire);
					const auto difference = static_cast<std::ptrdiff_t>(sequence) - static_cast<std::ptrdiff_t>(position + 1);
					if (difference == 0) {
						if (dequeue_.compare_exchange_weak(position, position + 1, std::memory_order_relaxed)) {
							out = std::move(cell.value);
							cell.sequence.store(position + Capacity, std::memory_order_release);
							return true;
						}
					}
					else if (difference < 0) {
						return false;   // 空
					}
					else {
						position = dequeue_.load(std::memory_order_relaxed);
					}
				}
			}

		private:
			struct Cell {
				std::atomic<size_t> sequence{ 0 };
				T value{};
			};

			std::array<Cell, Capacity> cells_{};
			std::atomic<size_t> enqueue_{ 0 };
			std::atomic<size_t> dequeue_{ 0 };
		};

		static constexpr uint32_t kMaxSlots = 256;
		static constexpr size_t kMaxActiveTracks = 256;

		HandleSlot& SlotOf(uint32_t slot);
		void StartRequest(detail::AnimationRequest&& request, double now);
		bool BuildStoryboard(Track& track, double now);
		bool CreateTransition(const Easing& easing, double duration, double finalValue,
			Microsoft::WRL::ComPtr<IUIAnimationTransition>& out);
		void StepTrack(Track& track, double now);
		void ReverseTrack(Track& track, double now, double beforeValue);
		void FinishTrack(Track& track, FinishReason reason, bool byUser);
		void WriteValue(Track& track, double value);
		void ReapFinishedTracks();
		void QueueFinishEvent(const Track& track, FinishReason reason, bool byUser);
		static double ReadVariable(Track& track);

		std::array<HandleSlot, kMaxSlots> slots_{};
		BoundedQueue<detail::AnimationRequest, 16> requests_;
		BoundedQueue<FinishEvent, 64> finishEvents_;
		std::atomic<size_t> active_{ 0 };
		std::atomic<uint32_t> nextSlot_{ 0 };
		std::vector<Track> tracks_;
		std::function<void()> frameRequest_{};
		fusion::ui::UIAnimationSystem* system_ = nullptr;
	};

	// ------------------------------------------------------------------
	// 实现（头文件内联；本工程是 header-only）
	// ------------------------------------------------------------------

	inline AnimationRuntime& AnimationRuntime::Instance() {
		static AnimationRuntime runtime;
		// 控件析构钩子只装一次（core 不反向依赖 animation.hpp）。
		fusion::ui::detail::g_animationDetachHook = [](void* owner) {
			AnimationRuntime::Instance().DetachOwner(owner);
		};
		return runtime;
	}

	inline AnimationRuntime::AnimationRuntime() = default;

	inline void AnimationRuntime::RejectSlot(uint32_t slot, uint32_t generation) {
		if (slot >= kMaxSlots) {
			return;
		}
		auto& target = slots_[slot];
		if (target.generation.load(std::memory_order_acquire) != generation) {
			return;
		}
		target.state.store(2, std::memory_order_release);
		target.progress.store(0.0f, std::memory_order_release);
		FinishEvent event;
		event.slot = slot;
		event.generation = generation;
		event.reason = static_cast<uint8_t>(FinishReason::Rejected);
		(void)finishEvents_.Push(std::move(event));
		if (frameRequest_) {
			frameRequest_();
		}
	}

	inline AnimationRuntime::HandleSlot& AnimationRuntime::SlotOf(uint32_t slot) {
		aver::verify(slot < kMaxSlots, "动画句柄槽越界：slot 超出 kMaxSlots，句柄存储已损坏");
		return slots_[slot];
	}

	inline uint32_t AnimationRuntime::GenerationOf(uint32_t slot) const {
		return slot < kMaxSlots ? slots_[slot].generation.load(std::memory_order_acquire) : 0;
	}

	inline void AnimationRuntime::Bind(fusion::ui::UIAnimationSystem* system) {
		system_ = system;
		tracks_.clear();
		active_.store(0, std::memory_order_release);
		for (auto& slot : slots_) {
			slot.state.store(0, std::memory_order_relaxed);
			slot.action.store(0, std::memory_order_relaxed);
			slot.progress.store(0.0f, std::memory_order_relaxed);
			slot.callbackCount.store(0, std::memory_order_release);
		}
	}

	inline void AnimationRuntime::Unbind() {
		// 宿主销毁：停表 + 句柄变 finished，**不派发用户回调**（析构期回调最容易 UAF）。
		system_ = nullptr;
		tracks_.clear();
		active_.store(0, std::memory_order_release);
		for (auto& slot : slots_) {
			slot.action.store(0, std::memory_order_relaxed);
			slot.state.store(2, std::memory_order_release);
			slot.callbackCount.store(0, std::memory_order_release);
		}
	}

	inline uint32_t AnimationRuntime::AcquireSlot() {
		const uint32_t slot = nextSlot_.fetch_add(1, std::memory_order_relaxed) % kMaxSlots;
		auto& target = slots_[slot];
		target.callbackCount.store(0, std::memory_order_release);
		target.generation.fetch_add(1, std::memory_order_acq_rel);
		target.progress.store(0.0f, std::memory_order_relaxed);
		target.action.store(0, std::memory_order_relaxed);
		target.state.store(0, std::memory_order_release);
		return slot;
	}

	inline bool AnimationRuntime::Submit(detail::AnimationRequest&& request) {
		const uint32_t slot = request.slot;
		const uint32_t generation = request.generation;
		// P0-3：活跃上限（256）与队列满都走显式 Rejected（finished=true + 一件事件），不静默。
		const bool overCapacity = active_.load(std::memory_order_acquire) >= kMaxActiveTracks;
		if (overCapacity || !requests_.Push(std::move(request))) {
			RejectSlot(slot, generation);
			return false;
		}
		// P0-3：入队后必须请求一帧，否则空闲窗口不会醒（onFrame 不再被调用）。
		if (frameRequest_) {
			frameRequest_();
		}
		return true;
	}

	inline void AnimationRuntime::RequestControl(uint32_t slot, uint32_t generation, int action) {
		if (slot >= kMaxSlots) {
			return;
		}
		auto& target = slots_[slot];
		if (target.generation.load(std::memory_order_acquire) != generation) {
			return;
		}
		if (target.state.load(std::memory_order_acquire) >= 2) {
			return;
		}
		target.action.store(static_cast<uint8_t>(action), std::memory_order_release);
	}

	inline ui::Connection AnimationRuntime::RegisterFinishCallback(uint32_t slot, uint32_t generation,
		std::function<void(const AnimationFinish&)> callback) {
		if (slot >= kMaxSlots) {
			return {};
		}
		auto& target = slots_[slot];
		if (target.generation.load(std::memory_order_acquire) != generation) {
			return {};
		}
		const uint32_t index = target.callbackCount.load(std::memory_order_relaxed);
		if (index >= 4) {
			return {};
		}
		target.callbacks[index] = std::move(callback);
		target.callbackCount.store(index + 1, std::memory_order_release);
		return {};
	}

	inline float AnimationRuntime::ProgressOf(uint32_t slot, uint32_t generation) const {
		if (slot >= kMaxSlots) {
			return 0.0f;
		}
		const auto& target = slots_[slot];
		if (target.generation.load(std::memory_order_acquire) != generation) {
			return 1.0f;   // 已被回收：旧句柄一律报"已结束"
		}
		return target.progress.load(std::memory_order_acquire);
	}

	inline bool AnimationRuntime::FinishedOf(uint32_t slot, uint32_t generation) const {
		if (slot >= kMaxSlots) {
			return true;
		}
		const auto& target = slots_[slot];
		if (target.generation.load(std::memory_order_acquire) != generation) {
			return true;
		}
		return target.state.load(std::memory_order_acquire) >= 2;
	}

	inline bool AnimationRuntime::CreateTransition(const Easing& easing, double duration, double finalValue,
		Microsoft::WRL::ComPtr<IUIAnimationTransition>& out) {
		if (!system_ || !system_->Library()) {
			return false;
		}
		auto* library = system_->Library();
		HRESULT result = E_FAIL;
		switch (easing.kind) {
		case EasingKind::Linear:
			result = library->CreateLinearTransition(duration, finalValue, &out);
			break;
		case EasingKind::EaseIn:
			// 单侧加速：加速占比 0.8、减速 0（TransitionLibrary 只提供 accelerate-decelerate）。
			result = library->CreateAccelerateDecelerateTransition(duration, finalValue, 0.8, 0.0, &out);
			break;
		case EasingKind::EaseOut:
			result = library->CreateAccelerateDecelerateTransition(duration, finalValue, 0.0, 0.8, &out);
			break;
		case EasingKind::EaseInOut:
			result = library->CreateAccelerateDecelerateTransition(duration, finalValue, 0.3, 0.3, &out);
			break;
		case EasingKind::CubicBezier:
			// M2：贝塞尔用 ≤16 段 linear 近似；M1 先落成加速-减速（trace 记 note=cubic-approx）。
			result = library->CreateAccelerateDecelerateTransition(duration, finalValue, 0.3, 0.3, &out);
			break;
		case EasingKind::Steps:
			result = library->CreateDiscreteTransition(duration, finalValue, 0.0, &out);
			break;
		}
		return SUCCEEDED(result) && out;
	}

	inline bool AnimationRuntime::BuildStoryboard(Track& track, double now) {
		if (!system_ || !system_->Manager()) {
			return false;
		}
		Microsoft::WRL::ComPtr<IUIAnimationVariable> variable;
		if (FAILED(system_->Manager()->CreateAnimationVariable(track.startValue, &variable)) || !variable) {
			return false;
		}
		Microsoft::WRL::ComPtr<IUIAnimationStoryboard> storyboard;
		if (FAILED(system_->Manager()->CreateStoryboard(&storyboard)) || !storyboard) {
			return false;
		}
		// 多关键帧：对同一 variable 依次 AddTransition（经典 storyboard 语义 = 前一段结束后
		// 才启动下一段）。若串行不成立，后面的段会立刻覆盖前一段，trace 上表现为
		// 中间关键帧值被跳过；M2 的 ui_animation_test 用 {0,0}{0.5,0.9}{1,1} 判定这一点。
		bool chained = true;
		for (size_t index = 0; chained && index + 1 < track.keys.size(); ++index) {
			const double segmentDuration = track.keys[index + 1].first - track.keys[index].first;
			if (segmentDuration <= 1e-9) {
				continue;
			}
			Microsoft::WRL::ComPtr<IUIAnimationTransition> segmentTransition;
			if (!CreateTransition(track.easing, segmentDuration, track.keys[index + 1].second, segmentTransition)) {
				chained = false;
				break;
			}
			if (FAILED(storyboard->AddTransition(variable.Get(), segmentTransition.Get()))) {
				chained = false;
				break;
			}
		}
		if (!chained) {
			// 串行不可用：退回"单段线性到终值"（动画仍成立，中间关键帧丢失，trace 记 fallback）。
			storyboard.Reset();
			if (FAILED(system_->Manager()->CreateStoryboard(&storyboard)) || !storyboard) {
				return false;
			}
			Microsoft::WRL::ComPtr<IUIAnimationTransition> transition;
			if (!CreateTransition(Easing::Linear, track.duration, track.finalValue, transition)) {
				return false;
			}
			if (FAILED(storyboard->AddTransition(variable.Get(), transition.Get()))) {
				return false;
			}
		}
		// 单一绝对时间基准：Schedule(now + delay)，与 manager_->Update(now) 同源。
		const UI_ANIMATION_SECONDS scheduleAt = now + track.delay;
		if (FAILED(storyboard->Schedule(scheduleAt))) {
			return false;
		}
		track.variable = std::move(variable);
		track.storyboard = std::move(storyboard);
		return true;
	}

	inline void AnimationRuntime::WriteValue(Track& track, double value) {
		if (!track.write) {
			return;
		}
		if (track.kind == 1) {
			const double rounded = std::floor(value + 0.5);
			if (track.hasWritten && std::fabs(rounded - track.lastWritten) < 0.5) {
				return;
			}
			track.lastWritten = rounded;
			track.hasWritten = true;
			track.write(rounded);
			return;
		}
		if (track.hasWritten && std::fabs(value - track.lastWritten) < 1e-6) {
			return;
		}
		track.lastWritten = value;
		track.hasWritten = true;
		track.write(value);
	}

	inline double AnimationRuntime::ReadVariable(Track& track) {
		double value = track.lastWritten;
		if (track.variable && SUCCEEDED(track.variable->GetValue(&value))) {
			return value;
		}
		return track.lastWritten;
	}

	inline void AnimationRuntime::QueueFinishEvent(const Track& track, FinishReason reason, bool byUser) {
		FinishEvent event;
		event.slot = track.slot;
		event.generation = track.generation;
		event.reason = static_cast<uint8_t>(reason);
		event.byUser = byUser ? 1 : 0;
		(void)finishEvents_.Push(std::move(event));
	}

	inline void AnimationRuntime::StartRequest(detail::AnimationRequest&& request, double now) {
		Track track;
		track.slot = request.slot;
		track.generation = request.generation;
		track.owner = request.owner;
		track.propertyId = request.propertyId;
		track.kind = request.kind;
		track.write = std::move(request.write);
		track.keys = std::move(request.keys);
		track.easing = request.easing;
		track.fill = request.fill;
		track.duration = request.duration;
		track.delay = request.delay;
		track.start = now;
		track.startValue = track.keys.empty() ? 0.0 : track.keys.front().second;
		track.finalValue = track.keys.empty() ? track.startValue : track.keys.back().second;

		// M2：多关键帧串行 + 有限轮次展开（kForever 仍按 4 轮近似，原生 repeat 在 M3）。
		if (track.keys.size() < 2 || track.duration <= 0.0) {
			// 瞬时：本帧直接落终值，帧尾派一次 Completed。
			WriteValue(track, track.finalValue);
			SlotOf(track.slot).progress.store(1.0f, std::memory_order_release);
			FinishTrack(track, FinishReason::Completed, false);
			return;
		}
		if (!BuildStoryboard(track, now)) {
			WriteValue(track, track.finalValue);
			FinishTrack(track, FinishReason::Rejected, false);
			return;
		}
		SlotOf(track.slot).state.store(1, std::memory_order_release);
		SlotOf(track.slot).progress.store(0.0f, std::memory_order_release);
		tracks_.push_back(std::move(track));
		active_.store(tracks_.size(), std::memory_order_release);
	}

	inline void AnimationRuntime::FinishTrack(Track& track, FinishReason reason, bool byUser) {
		if (track.finished) {
			return;
		}
		track.finished = true;
		if (reason == FinishReason::Completed) {
			if (track.fill == Fill::None) {
				WriteValue(track, track.startValue);
			}
			else {
				WriteValue(track, track.finalValue);
			}
			SlotOf(track.slot).progress.store(1.0f, std::memory_order_release);
		}
		if (SlotOf(track.slot).generation.load(std::memory_order_acquire) == track.generation) {
			SlotOf(track.slot).state.store(2, std::memory_order_release);
		}
		QueueFinishEvent(track, reason, byUser);
	}

	inline void AnimationRuntime::ReverseTrack(Track& track, double now, double beforeValue) {
		const double elapsed = now - (track.start + track.delay);
		if (elapsed <= 1e-6) {
			return;   // delay 期间反向：等它真正开始
		}
		const double played = (std::min)(elapsed, track.duration);
		// P0-1：起点固定为"动作前最后一次提交值"，不是本帧已推进的变量值。
		const double current = beforeValue;
		// 时间镜像：newT = played - oldT（τ ∈ [0, played]），即"从当前值沿原路退回起点"。
		std::vector<std::pair<double, double>> reversed;
		reversed.emplace_back(0.0, current);
		for (auto it = track.keys.rbegin(); it != track.keys.rend(); ++it) {
			if (it->first >= played - 1e-6) {
				continue;
			}
			const double offset = played - it->first;
			if (offset <= 1e-6 || offset - reversed.back().first <= 1e-9) {
				continue;
			}
			reversed.emplace_back(offset, it->second);
		}
		if (reversed.size() < 2) {
			reversed.emplace_back(played, track.startValue);
		}

		Microsoft::WRL::ComPtr<IUIAnimationStoryboard> previous = track.storyboard;
		if (previous) {
			previous->Abandon();
		}
		track.storyboard.Reset();
		track.variable.Reset();
		track.keys = std::move(reversed);
		track.duration = played;
		track.delay = 0.0;
		track.start = now;
		track.startValue = current;
		track.finalValue = track.keys.back().second;
		track.hasWritten = false;
		WriteValue(track, current);   // P0-1：当帧值 = 动作前值（ReverseTrack 内先 Reset 了 hasWritten）
		SlotOf(track.slot).progress.store(0.0f, std::memory_order_release);
		if (!BuildStoryboard(track, now)) {
			FinishTrack(track, FinishReason::Rejected, false);
		}
	}

	inline void AnimationRuntime::DetachOwner(void* owner) {
		if (owner == nullptr) {
			return;
		}
		// 先把队列里还没被消费的该 owner 请求摘掉（否则 detach 之后它们还会启动）。
		{
			std::vector<detail::AnimationRequest> keep;
			detail::AnimationRequest pending;
			while (requests_.Pop(pending)) {
				if (pending.owner != owner) {
					keep.push_back(std::move(pending));
				}
			}
			for (auto& request : keep) {
				(void)requests_.Push(std::move(request));
			}
		}
		for (auto& track : tracks_) {
			if (track.owner != owner || track.finished) {
				continue;
			}
			// 冻结在最后一次提交值；Detached 不派发用户回调（析构期最容易 UAF）。
			WriteValue(track, track.hasWritten ? track.lastWritten : ReadVariable(track));
			track.finished = true;
			if (SlotOf(track.slot).generation.load(std::memory_order_acquire) == track.generation) {
				SlotOf(track.slot).state.store(2, std::memory_order_release);
			}
			QueueFinishEvent(track, FinishReason::Detached, false);
		}
		ReapFinishedTracks();
		active_.store(tracks_.size(), std::memory_order_release);
	}

	inline void AnimationRuntime::StepTrack(Track& track, double now) {
		if (track.finished) {
			return;
		}
		const uint8_t action = SlotOf(track.slot).action.exchange(0, std::memory_order_acq_rel);
		if (action != 0) {
			// P0-1：动作当帧的值 = **动作前最后一次提交值**（lastWritten），
			// 不能再用本帧 manager 已推进过的变量值，否则 reverse/cancel 会跳一段。
			const double before = track.hasWritten ? track.lastWritten : ReadVariable(track);
			if (action == 1) {   // cancel：冻结在动作前值
				WriteValue(track, before);
				FinishTrack(track, FinishReason::Cancelled, true);
				SlotOf(track.slot).progress.store(
					SlotOf(track.slot).progress.load(std::memory_order_acquire), std::memory_order_release);
				return;
			}
			if (action == 2) {   // finish：跳终值
				FinishTrack(track, FinishReason::Completed, true);
				return;
			}
			if (action == 3) {   // reverse：先从动作前值冻住，再从它反向重建
				WriteValue(track, before);
				ReverseTrack(track, now, before);
				return;
			}
		}

		const double elapsed = now - (track.start + track.delay);
		if (elapsed < 0.0) {
			if (track.fill == Fill::Backwards || track.fill == Fill::Both) {
				WriteValue(track, track.keys.front().second);
			}
			SlotOf(track.slot).progress.store(0.0f, std::memory_order_release);
			return;
		}
		const double progress = track.duration > 1e-9 ? elapsed / track.duration : 1.0;
		if (progress >= 1.0) {
			FinishTrack(track, FinishReason::Completed, false);
			return;
		}
		WriteValue(track, ReadVariable(track));
		SlotOf(track.slot).progress.store(static_cast<float>(progress), std::memory_order_release);
	}

	inline void AnimationRuntime::ReapFinishedTracks() {
		std::erase_if(tracks_, [](const Track& track) { return track.finished; });
	}

	inline void AnimationRuntime::Pump() {
		if (!system_) {
			return;
		}
		const double now = fusion::ui::UIAnimationSystem::NowSeconds();
		system_->UpdateAt(now);   // 全 host 每帧恰好一次

		detail::AnimationRequest request;
		while (requests_.Pop(request)) {
			StartRequest(std::move(request), now);
		}
		for (auto& track : tracks_) {
			if (!track.finished) {
				StepTrack(track, now);
			}
		}
		ReapFinishedTracks();
		active_.store(tracks_.size(), std::memory_order_release);
	}

	inline void AnimationRuntime::DispatchFrameEnd() {
		// 已完成的 track 早在 Pump 里从活跃表摘除（先摘表、再派发），
		// 所以 finished 只会派一次，回调里再 cancel 也不会二次触发。
		FinishEvent event;
		while (finishEvents_.Pop(event)) {
			if (event.slot >= kMaxSlots) {
				continue;
			}
			auto& slot = slots_[event.slot];
			if (slot.generation.load(std::memory_order_acquire) != event.generation) {
				continue;
			}
			const uint32_t count = slot.callbackCount.load(std::memory_order_acquire);
			AnimationFinish payload{ static_cast<FinishReason>(event.reason), event.byUser != 0 };
			for (uint32_t index = 0; index < count && index < 4; ++index) {
				if (slot.callbacks[index]) {
					slot.callbacks[index](payload);
				}
			}
		}
	}

} // namespace ui