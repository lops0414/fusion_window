#ifndef FUSION_UI_CORE_TRANSITION_HPP
#define FUSION_UI_CORE_TRANSITION_HPP

// 隐式过渡（transition）：外部写 facade 的 Property 时，不直接跳变，而是从**当前值**
// 动画到新值。与显式 `animate()` 的关系：显式动画优先（会取消并暂停该属性的隐式过渡）。
//
// 语义（逐条，见 docs/ANIMATION_API.md §Transition）：
//   1) 隐式过渡：属性被外部写入时从当前值动画到新值（duration/delay/easing 按 spec）；
//   2) 首次赋值不动画：配置 transition 后的**第一次**外部写视为初值（primed），直落；
//      控件初始值 / 首次 commit 的 layout 写不经过 facade 拦截器，天然不触发；
//   3) 中途改目标：新写立即改写目标，从**当前值**重新起一条过渡（旧过渡作废，不叠加），
//      值连续（新过渡首帧写入 = 当前值）；
//   4) 显式 animate() 优先：WidgetFacade::animate() 先取消隐式过渡并暂停隐式接管，
//      动画结束（Completed/Cancelled/Replaced）后恢复；
//   5) 动画自身写值不回环：过渡只写**原始 setter**（PropertyAccess::Writer），
//      不经过写拦截器；显式 animate 同样走原始 setter；所以不会触发新的过渡；
//   6) 布局写不回环：Arrange 写的是 detail Property，不经过 facade 拦截器；
//   7) cancel/freeze：transitionCancel() 取消过渡并冻结当前值（连续帧同值）；
//      clearTransition() 只清 spec，不动正在跑的过渡；
//   8) reduced-motion：直接落终值（不产生中间帧）；
//   9) 同一属性同时只有一条隐式过渡（每属性一个通道，新写替换旧过渡）；
//  10) transition() 配置任意线程可写（timing 原子发布）；过渡在帧内 Pump 采样。
//
// 采样驱动：一个进程级的 TransitionPump 用一条**无限循环**动画当"帧钟"（每帧写一次
// pulse），Pump 在 pulse 的写回调里按 wall clock 采样所有活跃通道。这样 100 个控件同时
// 过渡也只占 1 个动画槽（AnimationRuntime 单帧最多接收 16 个请求，逐通道 animate 会被
// 显式拒绝）；没有活跃过渡时驱动动画立即取消，窗口回到空闲。
//
// 线程契约：
//   | 操作                     | 允许线程 | 同步机制                          | 最坏阻塞          |
//   | transition()/clear/cancel| 任意（首次绑定建议 UI 线程） | 原子发布 timing + Bind 自旋 | 一次 Bind        |
//   | 属性外部写               | 任意     | 每属性 starting 原子标志串行化    | 一次 start（不重入）|
//   | 采样（Pump 帧内）        | 场景线程 | from/to seqlock 双槽 + 原子时间    | 0（不持锁）        |
//   | Active()                 | 任意     | 原子 bool                         | 0                |
//
// 颜色/矩形：TransitionLerp 对算术类型 / D2D1_COLOR_F / D2D1_RECT_F 做分量插值。

#include "fusion/ui/core/animation.hpp"
#include "fusion/ui/core/property.hpp"

#include <algorithm>
#include <atomic>
#include <semaphore>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include <d2d1.h>

namespace ui {

	// 与 ui::Timing 分开：Transition 只暴露 duration/delay/easing（轮次/方向对隐式过渡无意义）。
	struct TransitionTiming {
		double duration = 0.18;
		double delay = 0.0;
		Easing easing = Easing::EaseOut;
	};

	// 每个字段设了就为对应属性启用隐式过渡。width/height 映射到 preferredWidth/preferredHeight。
	// background/foreground：facade 没有统一的颜色通道，用 transition(Property<D2D1_COLOR_F>&, t)
	// 绑定到具体颜色属性（例如 TextBlock::accentColor）；本 spec 里保留字段以固定 API。
	struct TransitionSpec {
		std::optional<TransitionTiming> opacity;
		std::optional<TransitionTiming> x;
		std::optional<TransitionTiming> y;
		std::optional<TransitionTiming> width;
		std::optional<TransitionTiming> height;
		std::optional<TransitionTiming> translateX;
		std::optional<TransitionTiming> translateY;
		std::optional<TransitionTiming> scale;
		std::optional<TransitionTiming> rotate;
		std::optional<TransitionTiming> background;
		std::optional<TransitionTiming> foreground;
	};

	namespace detail {

		template <typename T>
		struct TransitionLerp {
			static_assert(std::is_arithmetic_v<T>, "Transition 只支持算术/颜色/矩形类型");
			static T Value(const T& from, const T& to, float t) {
				return static_cast<T>(from + (to - from) * t);
			}
		};

		template <>
		struct TransitionLerp<D2D1_COLOR_F> {
			static D2D1_COLOR_F Value(const D2D1_COLOR_F& from, const D2D1_COLOR_F& to, float t) {
				return D2D1_COLOR_F{
					from.r + (to.r - from.r) * t,
					from.g + (to.g - from.g) * t,
					from.b + (to.b - from.b) * t,
					from.a + (to.a - from.a) * t,
				};
			}
		};

		template <>
		struct TransitionLerp<D2D1_RECT_F> {
			static D2D1_RECT_F Value(const D2D1_RECT_F& from, const D2D1_RECT_F& to, float t) {
				return D2D1_RECT_F{
					from.left + (to.left - from.left) * t,
					from.top + (to.top - from.top) * t,
					from.right + (to.right - from.right) * t,
					from.bottom + (to.bottom - from.bottom) * t,
				};
			}
		};

		// 一组接口（一个 spec/一次 transition 调用）共享的活跃标记。
		struct TransitionGroup {
			std::vector<std::weak_ptr<std::atomic<bool>>> flags;

			[[nodiscard]] bool Active() const {
				for (const auto& flag : flags) {
					if (auto shared = flag.lock(); shared && shared->load(std::memory_order_acquire)) {
						return true;
					}
				}
				return false;
			}
		};

		// 帧钟驱动（定义在文件末尾；通道写路径只依赖这些声明）。
		void EnsureTransitionPumpRunning();
		void RegisterTransitionManager(class TransitionManager* manager);
		void UnregisterTransitionManager(class TransitionManager* manager);

		class TransitionChannelBase {
		public:
			virtual ~TransitionChannelBase() = default;
			virtual void SetTiming(const TransitionTiming& timing) = 0;
			virtual void ClearSpec() = 0;
			virtual void Cancel() = 0;
			virtual void SuppressImplicit() = 0;
			virtual void ResumeImplicit() = 0;
			virtual void Retire() = 0;
			// 帧内采样：返回 true = 本通道仍有活跃过渡。
			virtual bool Tick(double nowSeconds) = 0;
			[[nodiscard]] virtual const void* TargetAddress() const = 0;
			[[nodiscard]] virtual std::shared_ptr<std::atomic<bool>> ActiveFlag() const = 0;
		};

		template <typename T>
		class TransitionChannel final : public TransitionChannelBase {
		public:
			TransitionChannel(Property<T>& target, void* owner, const TransitionTiming& timing)
				: target_(&target),
				  writer_(PropertyAccess::Writer(target)),
				  reader_(PropertyAccess::Reader(target)),
				  active_(std::make_shared<std::atomic<bool>>(false)) {
				(void)owner;   // 过渡由 pump 驱动，不绑 owner；facade 析构会 Cancel/Retire。
				PublishTiming(timing);
				target_->SetWriteInterceptor([this](const T& value) { return HandleWrite(value); });
			}

			~TransitionChannel() override {
				Cancel();
				if (target_ != nullptr) {
					target_->SetWriteInterceptor({});
				}
				while (TimingNode* node = retired_.load(std::memory_order_relaxed)) {
					retired_.store(node->next, std::memory_order_relaxed);
					std::unique_ptr<TimingNode> owner(node);
				}
			}

			void SetTiming(const TransitionTiming& timing) override {
				PublishTiming(timing);
			}

			void ClearSpec() override {
				timing_.store(nullptr, std::memory_order_release);
			}

			// 冻结当前值：取消过渡，不再写；值保持最后一次提交值。
			void Cancel() override {
				active_->store(false, std::memory_order_release);
				started_.store(false, std::memory_order_release);
			}

			void SuppressImplicit() override {
				Cancel();
				suppressed_.store(true, std::memory_order_release);
			}

			void ResumeImplicit() override {
				suppressed_.store(false, std::memory_order_release);
			}

			void Retire() override {
				Cancel();
				timing_.store(nullptr, std::memory_order_release);
			}

			bool Tick(double nowSeconds) override {
				if (!active_->load(std::memory_order_acquire)) {
					return false;
				}
				if (!started_.load(std::memory_order_acquire)) {
					// 第一次采样才起表：写路径与首个采样帧之间的调度延迟不计入时长，
					// 也保证首帧写入 = from（不跳变）。
					startTime_.store(nowSeconds + delay_.load(std::memory_order_relaxed),
						std::memory_order_release);
					started_.store(true, std::memory_order_release);
				}
				const double start = startTime_.load(std::memory_order_acquire);
				if (nowSeconds < start) {
					return true;   // delay 期间：值停在 from
				}
				const double duration = duration_.load(std::memory_order_relaxed);
				const double progress = duration <= 0.0 ? 1.0 : (nowSeconds - start) / duration;
				ApplyProgress(static_cast<float>(progress));
				if (progress >= 1.0) {
					active_->store(false, std::memory_order_release);
					return false;
				}
				return true;
			}

			[[nodiscard]] const void* TargetAddress() const override {
				return target_;
			}

			[[nodiscard]] std::shared_ptr<std::atomic<bool>> ActiveFlag() const override {
				return active_;
			}

		private:
			struct TimingNode {
				TransitionTiming value{};
				TimingNode* next = nullptr;
			};

			// timing 原子发布：新节点挂进 retired 链（生命周期到通道销毁），timing_ 指向节点内的值。
			void PublishTiming(const TransitionTiming& timing) {
				auto node = std::make_unique<TimingNode>();
				node->value = timing;
				node->next = retired_.load(std::memory_order_relaxed);
				while (!retired_.compare_exchange_weak(node->next, node.get(),
					std::memory_order_release, std::memory_order_relaxed)) {
				}
				timing_.store(&node->value, std::memory_order_release);
				node.release();
			}

			// 写拦截器（外部写专用）；返回 true = 已处理。动画/布局等内部写走 writer_，不经过这里。
			bool HandleWrite(const T& value) {
				const TransitionTiming* timing = timing_.load(std::memory_order_acquire);
				if (timing == nullptr) {
					writer_(value);
					return true;
				}
				if (!primed_.load(std::memory_order_acquire)) {
					// 首次外部写 = 初值：直落，不动画（primed 状态）。
					primed_.store(true, std::memory_order_release);
					writer_(value);
					return true;
				}
				if (suppressed_.load(std::memory_order_acquire) || AnimationRuntime::ReducedMotion()) {
					// 显式 animate 期间不接管；reduced-motion 直接落终值。
					writer_(value);
					return true;
				}
				bool expected = false;
				if (!starting_.compare_exchange_strong(expected, true,
					std::memory_order_acq_rel, std::memory_order_acquire)) {
					// 同一属性并发写：不叠加，后到的直接落值（不阻塞写路径）。
					writer_(value);
					return true;
				}
				StartTransition(value, *timing);
				starting_.store(false, std::memory_order_release);
				return true;
			}

			void StartTransition(const T& targetValue, const TransitionTiming& timing) {
				const T current = reader_ ? reader_() : T{};
				PublishEndpoints(current, targetValue);
				duration_.store((std::max)(0.0, timing.duration), std::memory_order_relaxed);
				delay_.store((std::max)(0.0, timing.delay), std::memory_order_relaxed);
				// 第一次采样才起表：写路径与首个采样帧之间的调度延迟不计入时长。
				started_.store(false, std::memory_order_release);
				active_->store(true, std::memory_order_release);
				EnsureTransitionPumpRunning();
			}

			void ApplyProgress(float progress) {
				const float t = (std::clamp)(progress, 0.0f, 1.0f);
				T from{};
				T to{};
				if (!ReadEndpoints(from, to)) {
					return;
				}
				writer_(TransitionLerp<T>::Value(from, to, t));
			}

			// from/to 用 seqlock 双槽：写线程发布、场景线程读；奇数 = 正在写。
			void PublishEndpoints(const T& from, const T& to) {
				const std::uint32_t sequence = sequence_.load(std::memory_order_relaxed);
				sequence_.store(sequence + 1, std::memory_order_release);
				from_[sequence & 1u] = from;
				to_[sequence & 1u] = to;
				sequence_.store(sequence + 2, std::memory_order_release);
			}

			[[nodiscard]] bool ReadEndpoints(T& from, T& to) const {
				for (int attempt = 0; attempt < 4; ++attempt) {
					const std::uint32_t before = sequence_.load(std::memory_order_acquire);
					if ((before & 1u) != 0u) {
						std::this_thread::yield();
						continue;
					}
					from = from_[before & 1u];
					to = to_[before & 1u];
					if (sequence_.load(std::memory_order_acquire) == before) {
						return true;
					}
				}
				return false;
			}

			Property<T>* target_ = nullptr;
			typename Property<T>::Setter writer_;
			typename Property<T>::Getter reader_;
			std::atomic<const TransitionTiming*> timing_{ nullptr };
			std::atomic<TimingNode*> retired_{ nullptr };
			std::atomic<bool> primed_{ false };
			std::atomic<bool> suppressed_{ false };
			std::atomic<bool> starting_{ false };
			std::atomic<bool> started_{ false };
			std::atomic<double> startTime_{ 0.0 };
			std::atomic<double> duration_{ 0.2 };
			std::atomic<double> delay_{ 0.0 };
			std::atomic<std::uint32_t> sequence_{ 0 };
			T from_[2]{};
			T to_[2]{};
			std::shared_ptr<std::atomic<bool>> active_;
		};

		// 每个 WidgetFacade 一个：按属性地址管理通道（同一属性只有一条隐式过渡）。
		class TransitionManager {
		public:
			TransitionManager();
			~TransitionManager();

			TransitionManager(const TransitionManager&) = delete;
			TransitionManager& operator=(const TransitionManager&) = delete;

			template <typename T>
			TransitionChannel<T>* Bind(Property<T>& target, const TransitionTiming& timing,
				void* owner, TransitionGroup& group) {
				AcquireBind();
				TransitionChannel<T>* result = nullptr;
				const void* address = &target;
				for (auto& channel : channels_) {
					if (channel->TargetAddress() == address) {
						channel->SetTiming(timing);
						group.flags.push_back(channel->ActiveFlag());
						result = static_cast<TransitionChannel<T>*>(channel.get());
						break;
					}
				}
				if (result == nullptr) {
					auto channel = std::make_unique<TransitionChannel<T>>(target, owner, timing);
					result = channel.get();
					group.flags.push_back(result->ActiveFlag());
					channels_.push_back(std::move(channel));
				}
				ReleaseBind();
				return result;
			}

			void SuppressFor(const void* address) {
				for (auto& channel : channels_) {
					if (channel->TargetAddress() == address) {
						channel->SuppressImplicit();
					}
				}
			}

			void ResumeFor(const void* address) {
				for (auto& channel : channels_) {
					if (channel->TargetAddress() == address) {
						channel->ResumeImplicit();
					}
				}
			}

			void CancelAll() {
				for (auto& channel : channels_) {
					channel->Cancel();
				}
			}

			void ClearSpecs() {
				for (auto& channel : channels_) {
					channel->ClearSpec();
				}
			}

			// 帧内采样（TransitionPump 调用）：返回 true = 还有活跃过渡。
			bool Tick(double nowSeconds) {
				bool any = false;
				for (auto& channel : channels_) {
					any = channel->Tick(nowSeconds) || any;
				}
				return any;
			}

		private:
			void AcquireBind() {
				while (bindBusy_.exchange(true, std::memory_order_acquire)) {
					std::this_thread::yield();
				}
			}

			void ReleaseBind() {
				bindBusy_.store(false, std::memory_order_release);
			}

			std::vector<std::unique_ptr<TransitionChannelBase>> channels_;
			std::atomic<bool> bindBusy_{ false };
		};

		// 进程级帧钟：一条无限循环 pulse 动画，每帧在写回调里采样全部活跃通道。
		class TransitionPump {
		public:
			static TransitionPump& Instance();

			void EnsureRunning();
			// 渲染线程帧首消费请求：driver_ 只归渲染线程，其他线程只置 startRequested_。
			void StartPending();
			bool Tick();
			// 宿主每帧登记自己的 runtime（带 serial）：后台线程启动过渡时，pulse 绑定到它，
			// 不会落到进程 fallback runtime 上导致过渡冻结。
			void SetDefaultRuntime(AnimationRuntime* runtime, uint64_t serial) {
				defaultSerial_.store(serial, std::memory_order_release);
				defaultRuntime_.store(runtime, std::memory_order_release);
			}
			// 宿主析构前调用：只有 serial 匹配才摘除/停 pulse，避免 A 宿主的清理
			// 把 B 宿主刚登记的 runtime 抹掉（R31 多 App）。
			void DetachRuntime(AnimationRuntime* runtime, uint64_t serial);
			void Register(TransitionManager* manager);
			void Unregister(TransitionManager* manager);

		private:
			TransitionPump();

			void AcquireList() {
				for (int spin = 0; listBusy_.exchange(true, std::memory_order_acquire); ++spin) {
					if (spin < 1024) {
						std::this_thread::yield();
					}
					else {
						std::this_thread::sleep_for(std::chrono::microseconds(50));
					}
				}
			}

			void ReleaseList() {
				listBusy_.store(false, std::memory_order_release);
			}

			Property<float> pulse_;
			std::atomic<float> pulseValue_{ 0.0f };
			std::atomic<bool> running_{ false };
			std::atomic<AnimationRuntime*> defaultRuntime_{ nullptr };
			std::atomic<uint64_t> defaultSerial_{ 0 };
			AnimationRuntime* driverRuntime_ = nullptr;
			uint64_t driverSerial_ = 0;
			std::atomic<bool> startRequested_{ false };
			Animation driver_{};
			std::vector<TransitionManager*> managers_;
			std::atomic<bool> listBusy_{ false };
		};

		inline TransitionManager::TransitionManager() {
			RegisterTransitionManager(this);
		}

		inline TransitionManager::~TransitionManager() {
			UnregisterTransitionManager(this);
			for (auto& channel : channels_) {
				channel->Retire();
			}
		}

		inline TransitionPump& TransitionPump::Instance() {
			static TransitionPump pump;
			return pump;
		}

		inline TransitionPump::TransitionPump()
			: pulse_([this] { return pulseValue_.load(std::memory_order_relaxed); },
				  [this](float value) {
					  pulseValue_.store(value, std::memory_order_relaxed);
					  Tick();
				  }) {
		}

		inline void TransitionPump::Register(TransitionManager* manager) {
			AcquireList();
			if (std::find(managers_.begin(), managers_.end(), manager) == managers_.end()) {
				managers_.push_back(manager);
			}
			ReleaseList();
		}

		inline void TransitionPump::Unregister(TransitionManager* manager) {
			AcquireList();
			std::erase(managers_, manager);
			ReleaseList();
		}

		inline void TransitionPump::EnsureRunning() {
			// 任意线程只置请求位；driver_ 由渲染线程 StartPending 独占创建。
			startRequested_.store(true, std::memory_order_release);
		}

		inline void TransitionPump::StartPending() {
			if (!startRequested_.exchange(false, std::memory_order_acq_rel) || running_.load(std::memory_order_acquire)) {
				return;
			}
			Timing timing;
			timing.duration = 1.0;
			timing.delay = 0.0;
			timing.easing = Easing::Linear;
			timing.iterations = kForever;
			timing.fill = Fill::Forwards;
			pulseValue_.store(0.0f, std::memory_order_relaxed);
			AnimationRuntime* runtime = defaultRuntime_.load(std::memory_order_acquire);
			const uint64_t serial = defaultSerial_.load(std::memory_order_acquire);
			if (runtime != nullptr) {
				AnimationRuntime::ScopedCurrentRuntime scope{ runtime };
				driver_ = ui::animate_for(nullptr, pulse_, { KeyframeOf<float>{ 1.0f, 1.0f } }, timing);
				runtime->AddInternalTrack();
				driverRuntime_ = runtime;
				driverSerial_ = serial;
			}
			else {
				driver_ = ui::animate_for(nullptr, pulse_, { KeyframeOf<float>{ 1.0f, 1.0f } }, timing);
				driverRuntime_ = nullptr;
				driverSerial_ = 0;
			}
			running_.store(true, std::memory_order_release);
		}

		inline void TransitionPump::DetachRuntime(AnimationRuntime* runtime, uint64_t serial) {
			if (driverRuntime_ == runtime && driverSerial_ == serial) {
				driver_.cancel();
				driver_ = Animation{};
				if (driverRuntime_ != nullptr) driverRuntime_->RemoveInternalTrack();
				driverRuntime_ = nullptr;
				driverSerial_ = 0;
				running_.store(false, std::memory_order_release);
			}
			if (defaultSerial_.load(std::memory_order_acquire) == serial
				&& defaultRuntime_.load(std::memory_order_acquire) == runtime) {
				defaultRuntime_.store(nullptr, std::memory_order_release);
				defaultSerial_.store(0, std::memory_order_release);
			}
		}

		inline bool TransitionPump::Tick() {
			const double now = std::chrono::duration<double>(
				std::chrono::steady_clock::now().time_since_epoch()).count();
			bool any = false;
			AcquireList();
			for (TransitionManager* manager : managers_) {
				any = manager->Tick(now) || any;
			}
			ReleaseList();
			if (!any) {
				// 没有活跃过渡：停掉帧钟，窗口回到空闲（下次外部写再 EnsureRunning）。
				if (running_.exchange(false, std::memory_order_acq_rel)) {
					driver_.cancel();
					driver_ = Animation{};
					if (driverRuntime_ != nullptr) {
						driverRuntime_->RemoveInternalTrack();
					}
					driverRuntime_ = nullptr;
					driverSerial_ = 0;
				}
			}
			return any;
		}

		inline void EnsureTransitionPumpRunning() {
			TransitionPump::Instance().EnsureRunning();
		}

		inline void RegisterTransitionManager(TransitionManager* manager) {
			TransitionPump::Instance().Register(manager);
		}

		inline void UnregisterTransitionManager(TransitionManager* manager) {
			TransitionPump::Instance().Unregister(manager);
		}

	} // namespace detail

	// transition() 返回的可查询句柄：Active() = 这次调用绑定到的通道里还有正在跑的隐式过渡。
	class Transition {
	public:
		Transition() = default;
		explicit Transition(std::shared_ptr<detail::TransitionGroup> group)
			: group_(std::move(group)) {
		}

		[[nodiscard]] bool Active() const {
			return group_ && group_->Active();
		}

	private:
		std::shared_ptr<detail::TransitionGroup> group_;
	};

} // namespace ui

#endif  // FUSION_UI_CORE_TRANSITION_HPP
