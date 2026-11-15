#ifndef FUSION_UI_DETAIL_ANIMATION_BACKEND_HPP
#define FUSION_UI_DETAIL_ANIMATION_BACKEND_HPP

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

#include "fusion/ui/core/ui_component.hpp"
#include "fusion/ui/core/events.hpp"
#include "fusion/ui/core/property.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <functional>
#include <memory>
#include <semaphore>
#include <new>
#include <ostream>
#include <string>
#include <string_view>
#include <thread>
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

		// CubicBezier 缓动曲线：P0=(0,0) P3=(1,1)，控制点 (x1,y1)/(x2,y2)。
		// 用二分求 x(t)=x（x(t) 在 [0,1] 上单调），再取 y(t)。256 点采样近似误差由
		// AnimationRuntime::CubicBezierMaxError() 报告（要求 ≤1e-3）。
		inline double CubicBezierComponent(double p1, double p2, double t) {
			const double u = 1.0 - t;
			return 3.0 * u * u * t * p1 + 3.0 * u * t * t * p2 + t * t * t;
		}

		inline double CubicBezierYForX(double x, double x1, double y1, double x2, double y2) {
			if (x <= 0.0) {
				return 0.0;
			}
			if (x >= 1.0) {
				return 1.0;
			}
			double low = 0.0;
			double high = 1.0;
			double t = x;
			for (int iteration = 0; iteration < 32; ++iteration) {
				const double current = CubicBezierComponent(x1, x2, t);
				if (std::fabs(current - x) < 1e-12) {
					break;
				}
				if (current < x) {
					low = t;
				}
				else {
					high = t;
				}
				t = (low + high) * 0.5;
			}
			return CubicBezierComponent(y1, y2, t);
		}

		// 256 点采样：分段线性近似 vs 精确曲线的最大偏差（归一化 y 值）。
		inline double CubicBezierLinearError(const Easing& easing, const std::vector<double>& nodes) {
			if (nodes.size() < 2) {
				return 1.0;
			}
			const double segments = static_cast<double>(nodes.size() - 1);
			double worst = 0.0;
			for (int sample = 0; sample <= 256; ++sample) {
				const double x = static_cast<double>(sample) / 256.0;
				const double scaled = x * segments;
				size_t index = static_cast<size_t>(scaled);
				if (index >= nodes.size() - 1) {
					index = nodes.size() - 2;
				}
				const double local = scaled - static_cast<double>(index);
				const double approximate = nodes[index] + (nodes[index + 1] - nodes[index]) * local;
				const double exact = CubicBezierYForX(x, easing.x1, easing.y1, easing.x2, easing.y2);
				worst = (std::max)(worst, std::fabs(approximate - exact));
			}
			return worst;
		}

		// 单车道提交（M1：一次 animate() 只动一个 Property）。
		struct AnimationRequest {
			uint32_t slot = 0;
			uint32_t generation = 0;
			uint64_t bindToken = 0;                           // 提交时的绑定代际（P0-A2）
			void* owner = nullptr;                                // facade/UIComponent 身份（不解引用）
			void* propertyId = nullptr;
			int kind = 0;                                     // 0=float, 1=int
			std::function<void(const double&)> write;
			std::vector<std::pair<double, double>> keys;      // (距本次运行起点的秒, 值)
			double duration = 0.3;
			double delay = 0.0;
			Easing easing{};
			Fill fill = Fill::Forwards;
			// 无限循环（iterations < 0）：一个周期 = 1 轮（Normal/Reverse）或 2 轮（Alternate*）；
			// 优先交给原生 repeat，失败才按周期边界重建（nativeRepeat=false）。
			bool infinite = false;
			double roundDuration = 0.0;                       // 单轮时长（progress 归一化基准）
			double cycleDuration = 0.0;                       // 循环周期时长（repeat 区间）
			double iterations = 1.0;                          // 有限轮次（无限 = -1）
		};

		// 9e：容量降级日志（R2 的"函数内静态对象 + 返回地址，按环境变量开"）。
		// 只在 FUSION_ANIM_CAPACITY_LOG 指定文件时写；计数本身始终原子累加、可随时读。
		inline std::ostream* CapacityLogStream() {
			static std::ofstream stream = [] {
				std::ofstream file;
				if (const char* path = std::getenv("FUSION_ANIM_CAPACITY_LOG")) {
					file.open(path, std::ios::binary | std::ios::app);
				}
				return file;
			}();
			return stream.is_open() ? &stream : nullptr;
		}

		template <typename... Args>
		inline void CapacityLog(const utils::log_format& format, Args&&... args) {
			if (std::ostream* stream = CapacityLogStream()) {
				utils::console(*stream, format, std::forward<Args>(args)...);
			}
		}

		// 无限循环强制"周期重建"路径（验收 fallback 用）：FUSION_ANIM_LOOP_MODE=rebuild。
		// 未设置/其它值 = 优先原生 RepeatBetweenKeyframes（本机 Win10+ 均支持）。
		inline bool ForceLoopRebuild() {
			static const bool forced = [] {
				const char* mode = std::getenv("FUSION_ANIM_LOOP_MODE");
				return mode != nullptr && std::string_view(mode) == "rebuild";
			}();
			return forced;
		}

	} // namespace detail

	// 进程级单例：一个宿主窗口绑定一次；宿主销毁时 Unbind 掉全部 track（不派发用户回调）。
	// 无锁 MPSC 批量队列：生产者 CAS push，单消费者一次 exchange 取走整条链并反转 FIFO。
	template <typename T>
	class MpscBatchQueue {
		struct Node { T value; Node* next = nullptr; };
	public:
		void Push(T&& value) {
			auto node = std::make_unique<Node>();
			node->value = std::move(value);
			Node* raw = node.get();
			Node* expected = head_.load(std::memory_order_relaxed);
			do { raw->next = expected; }
			while (!head_.compare_exchange_weak(expected, raw,
				std::memory_order_acq_rel, std::memory_order_relaxed));
			node.release();
		}
		void Drain(std::vector<T>& out) {
			Node* list = head_.exchange(nullptr, std::memory_order_acquire);
			std::vector<Node*> nodes;
			while (list != nullptr) { nodes.push_back(list); list = list->next; }
			for (auto it = nodes.rbegin(); it != nodes.rend(); ++it) {
				out.push_back(std::move((*it)->value));
			}
			for (Node* node : nodes) { std::unique_ptr<Node> owner(node); }
		}
		void Clear() { std::vector<T> discard; Drain(discard); }
		[[nodiscard]] bool Empty() const { return head_.load(std::memory_order_acquire) == nullptr; }
	private:
		std::atomic<Node*> head_{ nullptr };
	};

	class AnimationRuntime {
	public:
		static AnimationRuntime& Instance();

		// R31/R26：每个 UiHost 持有自己的 runtime 实例。帧内（onFrame/输入派发/绘制）
		// 用 ScopedCurrentRuntime 把"当前宿主 runtime"挂到线程上，animate_for 优先用它；
		// 没有宿主作用域时回退到 Instance()（legacy/直接调 ui::animate 的测试）。
		static AnimationRuntime*& CurrentRuntime() {
			static thread_local AnimationRuntime* current = nullptr;
			return current;
		}
		class ScopedCurrentRuntime {
		public:
			explicit ScopedCurrentRuntime(AnimationRuntime* runtime)
				: previous_(CurrentRuntime()) {
				CurrentRuntime() = runtime;
			}
			~ScopedCurrentRuntime() {
				CurrentRuntime() = previous_;
			}
			ScopedCurrentRuntime(const ScopedCurrentRuntime&) = delete;
			ScopedCurrentRuntime& operator=(const ScopedCurrentRuntime&) = delete;
		private:
			AnimationRuntime* previous_ = nullptr;
		};

		void Bind(fusion::ui::UIAnimationSystem* system);
		// P0-2：返回 false 表示 frame-request 回调仍在飞行（2ms 有界等待超时）。
		// 调用方必须**推迟析构宿主**，等回调返回后再销毁（否则就是 UAF）。
		bool Unbind();

		[[nodiscard]] bool HasActive() const {
			if (active_.load(std::memory_order_acquire) == 0) {
				return false;
			}
			// R48：隐藏页/滚出视区的控件上的无限动画不能把整个窗口钉在 60fps。
			// 宿主注入"这个 owner 现在是否可见且在视口内"的判定；没注入时保持旧语义。
			if (ownerVisibility_ == nullptr) {
				return true;
			}
			for (const Track& track : tracks_) {
				if (track.finished) {
					continue;
				}
				if (track.owner == nullptr || ownerVisibility_(track.owner, ownerContext_)) {
					return true;
				}
			}
			return false;
		}

		using OwnerVisibilityPredicate = bool (*)(const void* owner, const void* context);
		void SetOwnerVisibilityPredicate(OwnerVisibilityPredicate predicate, const void* context) {
			ownerVisibility_ = predicate;
			ownerContext_ = context;
		}

		// ---- 任意线程 ----
		// 取句柄槽（gen 自增，旧句柄失效）。
		// persistent=true 走**保留槽池**（0..31）：无限/常驻循环不会被大量短动画
		//（淡出等，走 32..255）轮转踢掉——删除期 loop 句柄的 generation 必须连续。
		[[nodiscard]] uint32_t AcquireSlot(bool persistent = false);
		[[nodiscard]] uint32_t GenerationOf(uint32_t slot) const;
		// P0-A2：绑定代际令牌。Bind 只登记待发布代际，SetFrameRequest 最后 release 发布；
		// 句柄记住创建时的令牌，所有操作先校验令牌，旧宿主/旧句柄永远控制不到新宿主。
		[[nodiscard]] uint64_t BindToken() const {
			return bindGeneration_.load(std::memory_order_acquire);
		}
		bool Submit(detail::AnimationRequest&& request);       // 队列满/非法 → false（Rejected）
		void RequestControl(uint32_t slot, uint32_t generation, uint64_t bindToken, int action); // 1=cancel 2=finish 3=reverse
		ui::Connection RegisterFinishCallback(uint32_t slot, uint32_t generation, uint64_t bindToken,
			std::function<void(const AnimationFinish&)> callback);
		[[nodiscard]] float ProgressOf(uint32_t slot, uint32_t generation, uint64_t bindToken) const;
		[[nodiscard]] bool FinishedOf(uint32_t slot, uint32_t generation, uint64_t bindToken) const;
		// 已完成轮次数：无限循环下随帧递增；有限动画完成后 = iterations。
		[[nodiscard]] uint64_t IterationsCompletedOf(uint32_t slot, uint32_t generation, uint64_t bindToken) const;
		// 无限循环"周期重建"fallback 的次数（原生 repeat 可用时应为 0）。
		[[nodiscard]] uint64_t LoopRebuilds() const {
			return loopRebuilds_.load(std::memory_order_acquire);
		}
		// owner 级取消：控件析构/窗口关闭时调。
		// P0-B1：只把 (owner, 当前绑定代际) 写进**持久原子墓碑**（任意线程安全、不碰 track 表、
		// 不派发回调、Pump 不清表）；真正的冻结/清队列/state=Detached/callbacks=0 由场景线程
		// 在 Pump/StepTrack 里按实时 Tombstoned 位统一做，并 Abandon storyboard。
		void DetachOwner(void* owner);
		// 动态 Add 复用同一地址时调用（任意线程安全）：清掉该 owner 的历史墓碑。
		// 没有它，删掉的控件释放的堆地址被新控件复用后，新控件的动画会被旧墓碑误判 Detached。
		void ReviveOwner(void* owner);
		[[nodiscard]] size_t ActiveCount() const {
			const size_t total = active_.load(std::memory_order_acquire);
			const size_t internal = internalActive_.load(std::memory_order_acquire);
			return total > internal ? total - internal : 0;
		}
		// TransitionPump 的无限帧钟：算在 slot 里，但不计入用户可见 ActiveCount。
		void AddInternalTrack() {
			internalActive_.fetch_add(1, std::memory_order_acq_rel);
		}
		void RemoveInternalTrack() {
			size_t value = internalActive_.load(std::memory_order_acquire);
			while (value > 0 && !internalActive_.compare_exchange_weak(value, value - 1,
				std::memory_order_acq_rel, std::memory_order_acquire)) {
			}
		}
		// 自检探针：当前活跃 track 的 owner 指针（nullptr = 无 owner 的全局动画）。
		[[nodiscard]] std::vector<void*> ActiveOwnersForTest() const {
			std::vector<void*> owners;
			owners.reserve(tracks_.size());
			for (const Track& track : tracks_) {
				if (!track.finished) {
					owners.push_back(track.owner);
				}
			}
			return owners;
		}
		// 自检探针：活跃 track 的详细字段（定位 ActiveCount 与句柄状态不一致）。
		[[nodiscard]] std::vector<std::string> ActiveTrackDebug() const {
			std::vector<std::string> items;
			for (const Track& track : tracks_) {
				if (track.finished) {
					continue;
				}
				items.push_back("owner=" + std::to_string(reinterpret_cast<uintptr_t>(track.owner))
					+ " slot=" + std::to_string(track.slot)
					+ " gen=" + std::to_string(track.generation)
					+ " slotGen=" + std::to_string(SlotAt(track.slot).generation.load(std::memory_order_acquire))
					+ " state=" + std::to_string(SlotAt(track.slot).state.load(std::memory_order_acquire))
					+ " action=" + std::to_string(SlotAt(track.slot).action.load(std::memory_order_acquire))
					+ " infinite=" + std::to_string(track.infinite ? 1 : 0)
					+ " start=" + std::to_string(static_cast<long long>(track.start * 1000.0))
					+ " dur=" + std::to_string(static_cast<long long>(track.duration * 1000.0)));
			}
			return items;
		}
		// 空闲窗口唤醒（P0-A2）：宿主用 Bind 登记代际、SetFrameRequest 发布无捕获函数 + context，
		// **令牌最后发布**；令牌无效时任何 Submit/Reject 都不会回调宿主。
		void SetFrameRequest(void* context, void (*request)(void*));
		// 上限/非法：显式 Rejected（finished=true + 一件事件），不静默。
		void RejectSlot(uint32_t slot, uint32_t generation, uint64_t bindToken);
		// 验收计数（只读）：Unbind 等 in-flight 超时的次数（应为 0）；
		// 墓碑表满覆盖次数（正常为 0，非 0 只可能是同一宿主 256 个 owner 同帧销毁）。
		[[nodiscard]] uint64_t UnbindTimeouts() const {
			return unbindTimeouts_.load(std::memory_order_acquire);
		}
		// 9d3：是否还有 frame-request 回调在飞行（宿主析构前必须检查）。
		[[nodiscard]] bool FrameRequestInFlight() const {
			return frameRequestInFlight_.load(std::memory_order_acquire) != 0;
		}
		// 自检故障注入：人为把 in-flight 拉高，验证 Unbind 超时后的"延迟析构"路径。
		void BeginFrameRequestForTest() {
			frameRequestInFlight_.fetch_add(1, std::memory_order_acq_rel);
		}
		void EndFrameRequestForTest() {
			frameRequestInFlight_.fetch_sub(1, std::memory_order_acq_rel);
		}
		[[nodiscard]] uint64_t TombstoneOverflows() const {
			return tombstoneOverflows_.load(std::memory_order_acquire);
		}
		// 9e：容量降级计数（全量输出，不静默）。
		[[nodiscard]] uint64_t RejectedCount() const {
			return rejected_.load(std::memory_order_acquire);
		}
		[[nodiscard]] uint64_t RejectedQueueFull() const {
			return rejectedQueueFull_.load(std::memory_order_acquire);
		}
		[[nodiscard]] uint64_t RejectedSlotFull() const {
			return rejectedSlotFull_.load(std::memory_order_acquire);
		}
		// R26：不再有固定槽池/队列上限。这两个计数保留给旧测试读取（恒 0）；
		// 唯一允许的失败是分配失败（OutOfMemory），单独计数、不静默。
		[[nodiscard]] uint64_t RejectedOutOfMemory() const {
			return rejectedOutOfMemory_.load(std::memory_order_acquire);
		}
		// R26：软预算。超过 softLimit 时允许合并/降频；当前实现选择"全速推进 + 计数 + 日志"，
		// 绝不 Rejected/静默停。softLimited() = 处于软预算以上的 Pump 帧数。
		static constexpr size_t kDefaultSoftLimit = 4096;
		[[nodiscard]] size_t SoftLimit() const {
			return softLimit_.load(std::memory_order_acquire);
		}
		void SetSoftLimit(size_t limit) {
			softLimit_.store(limit == 0 ? kDefaultSoftLimit : limit, std::memory_order_release);
		}
		[[nodiscard]] uint64_t SoftLimited() const {
			return softLimited_.load(std::memory_order_acquire);
		}
		// R26：track 表峰值字节（capacity × sizeof(Track)，含已 reaped 预留空间）。
		[[nodiscard]] uint64_t PeakTrackBytes() const {
			return peakTrackBytes_.load(std::memory_order_acquire);
		}
		// 诊断：当前槽高水位（句柄索引空间的已分配上界）。
		[[nodiscard]] uint32_t SlotHighWater() const {
			return slotHighWater_.load(std::memory_order_acquire);
		}
		// 9e：CubicBezier 线性近似的段数与 256 点最大误差（最近一次构建）。
		[[nodiscard]] uint32_t CubicBezierSegments() const {
			return cubicBezierSegments_.load(std::memory_order_acquire);
		}
		[[nodiscard]] double CubicBezierMaxError() const {
			return cubicBezierMaxError_.load(std::memory_order_acquire);
		}
		// 9e：reduced-motion（环境变量或系统"显示动画"开关关闭时直接落终值）。
		static bool ReducedMotion() {
			if (const char* env = std::getenv("FUSION_REDUCED_MOTION")) {
				if (env[0] == '1') {
					return true;
				}
			}
			BOOL animationsEnabled = TRUE;
			if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animationsEnabled, 0)
				&& animationsEnabled == FALSE) {
				return true;
			}
			return false;
		}

		// ---- 场景线程 ----
		void Pump();                                           // 帧首，CommitFrame 之前
		void DispatchFrameEnd();                               // EndDraw 之后

	public:
		// R31/R26：每个 UiHost 一个实例（Instance() 仅 legacy/测试用）。
		AnimationRuntime();
	private:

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
			// 无限循环：progress/iterationsCompleted 以"轮"为基准；nativeRepeat=false 时
			// 每到一个周期边界重建 storyboard（无缝接续，见 PrepareLoopWraps）。
			bool infinite = false;
			bool nativeRepeat = false;
			double roundDuration = 0.0;
			double cycleDuration = 0.0;
			double iterations = 1.0;
			double loopBoundary = 0.0;                        // 下一个周期边界的绝对时刻
			Microsoft::WRL::ComPtr<IUIAnimationVariable> variable;
			Microsoft::WRL::ComPtr<IUIAnimationStoryboard> storyboard;
		};

		// 回调槽：固定 4 个。
		// 注册（P0-D）：`callbackCount` 用 CAS **占位**（index 唯一），先写 `callbacks[index]`，
		// 再 `ready[index].store(1, release)` 发布；未发布的槽绝不会被派发。
		// 派发顺序固定：`generation → count → ready → called/token → fn`（见 DispatchFrameEnd）。
		// P0-4：`called[]` 保证"同一终态事件对同一回调恰好一次"；`tokens[]` 让 Connection 可观察/可退订；
		// 注册时若槽已 terminal，则压一条 onlyIndex 补发事件（只喂这一个槽位，不会重复）。
		struct HandleSlot {
			std::atomic<float> progress{ 0.0f };
			std::atomic<uint64_t> iterationsCompleted{ 0 };
			std::atomic<uint8_t> state{ 0 };                  // 0=idle 1=running 2=finished（Detached 同态）
			std::atomic<uint8_t> action{ 0 };                 // 1=cancel 2=finish 3=reverse
			std::atomic<uint32_t> generation{ 0 };
			std::atomic<uint32_t> callbackCount{ 0 };
			std::atomic<uint8_t> ready[4]{};
			std::atomic<uint8_t> called[4]{};
			std::atomic<uint8_t> lastReason{ 0 };
			std::atomic<uint8_t> lastByUser{ 0 };
			// R26：槽回收表标记（防止同一已结束槽被重复压入 回收栈）。
			std::atomic<uint8_t> inFreeList{ 0 };
			std::atomic<uint32_t> freeNext{ 0xFFFFFFFFu };
			std::function<void(const AnimationFinish&)> callbacks[4];
			std::shared_ptr<detail::ConnectionToken> tokens[4];
		};

		struct FinishEvent {
			uint32_t slot = 0;
			uint32_t generation = 0;
			uint8_t reason = 0;
			uint8_t byUser = 0;
			uint8_t onlyIndex = 0xFF;   // 0xFF = 广播给全部已注册回调；否则只补发该槽位
		};

		// R26：请求/终态事件队列见下方 requests_/finishEvents_（无界 deque + 短锁），
		// 旧的 Vyukov 有界环（16/64）已删除——队列满不再 Rejected。

		// R26：旧的 kMaxSlots=256 / kMaxActiveTracks=250 / kMaxQueuedRequests=16 全部删除。
		// 槽池按页增长、队列无界；唯一容量失败是分配失败（OutOfMemory，显式计数）。
		// P0-B1：持久墓碑表（开放寻址线性探测；256 格，正常场景只用到个位数）。
		static constexpr size_t kMaxTombstones = 256;
		// 墓碑"正在插入"占位位：owner 指针至少 4 字节对齐，低 2 位空闲。
		static constexpr uintptr_t kTombstoneClaim = 1;

		HandleSlot& SlotOf(uint32_t slot);
		void StartRequest(detail::AnimationRequest&& request, double now);
		bool BuildStoryboard(Track& track, double now);
		// 无限循环：原生 `RepeatBetweenKeyframes(kfBegin, kfEnd, UI_ANIMATION_REPEAT_INDEFINITELY)`。
		// 失败或被 FUSION_ANIM_LOOP_MODE=rebuild 强制时走"周期重建"fallback（nativeRepeat=false）。
		bool BuildLoopStoryboard(Track& track, double now);
		bool BuildCycleStoryboard(Track& track, double scheduleAt);
		// 周期重建 fallback：在 Update **之前**把到期的循环 storyboard 原地重建，
		// 新 storyboard 的 Schedule 时刻 = 周期边界（过去几毫秒内），Update 后值正好接上。
		void PrepareLoopWraps(double now);
		void RebuildLoopCycle(Track& track, double boundary);
		// finish()：停在**当前轮**终值（把当前轮末关键帧的值写回），然后收尾 Completed。
		void FinishInfiniteAtRoundEnd(Track& track, double now, bool byUser);
		// reverse()：无限循环先退化成"当前轮的部分回路"（有限、可结束），再走 ReverseTrack。
		void ReverseInfiniteTrack(Track& track, double now, double beforeValue);
		bool CreateTransition(const Easing& easing, double duration, double finalValue,
			Microsoft::WRL::ComPtr<IUIAnimationTransition>& out);
		// 9e：一段关键帧 → storyboard transition；CubicBezier 展开成 ≤16 段线性近似。
		bool AppendSegment(IUIAnimationStoryboard* storyboard, IUIAnimationVariable* variable,
			const Easing& easing, double duration, double startValue, double endValue);
		// 关键帧版本：每段结束都插一个 keyframe（无限 repeat 需要 kfBegin..kfEnd 区间）。
		bool AppendKeyframeSegment(IUIAnimationStoryboard* storyboard, IUIAnimationVariable* variable,
			const Easing& easing, double duration, double startValue, double endValue,
			UI_ANIMATION_KEYFRAME& begin, UI_ANIMATION_KEYFRAME& end);
		void StepTrack(Track& track, double now, uint64_t bindToken);
		void ReverseTrack(Track& track, double now, double beforeValue);
		void FinishTrack(Track& track, FinishReason reason, bool byUser);
		void WriteValue(Track& track, double value);
		void ReapFinishedTracks();
		void QueueFinishEvent(const Track& track, FinishReason reason, bool byUser);
		static double ReadVariable(Track& track);

		// P0-B1：持久墓碑（owner + 绑定代际）。Pump 不清表；代际不同→历史墓碑不拦新宿主。
		struct Tombstone {
			std::atomic<void*> owner{ nullptr };
			std::atomic<uint64_t> bind{ 0 };
		};
		[[nodiscard]] bool Tombstoned(void* owner, uint64_t bindToken) const;
		void AddTombstone(void* owner);
		void ClearTombstones();
		void DiscardPendingRequests();
		// 冻结一个被 Detach 的 track：不写 setter、Abandon storyboard、state=Detached、callbacks=0。
		void FreezeTrack(Track& track);
		// 只把槽标成 Detached（句柄看 finished）+ 清回调，不碰 track 表（供丢弃的请求用）。
		void MarkSlotDetached(uint32_t slot, uint32_t generation);
		// P0-A2：只有令牌有效时才回调宿主；Unbind 用**有界** in-flight 等待配对。
		void RequestFrame();
		bool ClearFrameRequest();

		// R26：槽池不再是固定数组，也不再分 32/224 两个固定池。
		//   · 每个 HandleSlot 独立堆分配、地址稳定；页表用 RCU 方式发布（读端只 load 原子指针，
		//     增长时换新表、旧表延迟到 Unbind 才释放）；
		//   · 分配/回收用原子栈与 RCU 页表（只发生在 animate()/帧尾 GC，不在属性读写路径上，
		//     符合 R4 的"禁止在属性路径加锁"）；句柄读写仍然只碰原子字段。
		//   · 回收栈 freeHead_ 在 DispatchFrameEnd 事件派发完后统一填充（避免回收正在派发
		//     终态事件的槽）；只有 finished 且不在回收表的槽会被回收。
		static constexpr uint32_t kSlotPageSize = 64;
		struct SlotPage {
			std::array<HandleSlot, kSlotPageSize> items{};
		};
		struct SlotPageTable {
			uint32_t pageCapacity = 0;
			std::unique_ptr<std::atomic<SlotPage*>[]> pages;
			SlotPageTable* retiredNext = nullptr;
		};
		HandleSlot& SlotAt(uint32_t slot);
		const HandleSlot& SlotAt(uint32_t slot) const;
		[[nodiscard]] bool ValidSlot(uint32_t slot) const {
			return slot < slotHighWater_.load(std::memory_order_acquire);
		}
		// 以下均为无锁 RCU/原子栈路径。
		void EnsureSlot(uint32_t slot);
		void ReclaimFinishedSlots();
		void ResetAllSlots();
		void PushFinishEvent(FinishEvent&& event);

		std::atomic<SlotPageTable*> slotTable_{ nullptr };
		std::atomic<SlotPageTable*> retiredTables_{ nullptr };
		std::atomic<uint32_t> freeHead_{ 0xFFFFFFFFu };
		std::atomic<uint32_t> nextSlot_{ 0 };
		std::atomic<uint32_t> slotHighWater_{ 0 };
		// R26：请求队列/终态事件队列改为无界 deque + 短锁；Submit 任意线程，Pump/Dispatch 单消费。
		MpscBatchQueue<detail::AnimationRequest> requests_;
		MpscBatchQueue<FinishEvent> finishEvents_;
		std::atomic<size_t> active_{ 0 };
		std::atomic<size_t> internalActive_{ 0 };
		std::vector<Track> tracks_{};
		OwnerVisibilityPredicate ownerVisibility_ = nullptr;
		const void* ownerContext_ = nullptr;

		// R26：软预算 + track 峰值字节观测。
		std::atomic<size_t> softLimit_{ kDefaultSoftLimit };
		std::atomic<uint64_t> softLimited_{ 0 };
		std::atomic<uint64_t> peakTrackBytes_{ 0 };
		std::atomic<uint64_t> rejectedOutOfMemory_{ 0 };

		// P0-B1：持久墓碑表；tombstoneCount_ 让"没有墓碑"的常见路径只花一次 load。
		std::array<Tombstone, kMaxTombstones> tombstones_{};
		std::atomic<size_t> tombstoneCount_{ 0 };
		std::atomic<uint64_t> tombstoneOverflows_{ 0 };

		// P0-A2：宿主唤醒令牌。bindGeneration_ == 0 表示未绑定或令牌未发布；
		// Bind 只登记 pendingBindGeneration_，SetFrameRequest 先写 fn/context 再 release 发布令牌。
		std::atomic<uint64_t> bindGeneration_{ 0 };
		std::atomic<uint64_t> nextBindGeneration_{ 1 };
		uint64_t pendingBindGeneration_ = 0;   // 仅 Bind/SetFrameRequest（宿主线程）读写
		std::atomic<void*> frameRequestContext_{ nullptr };
		std::atomic<void (*)(void*)> frameRequestFn_{ nullptr };
		std::atomic<uint32_t> frameRequestInFlight_{ 0 };
		std::atomic<uint64_t> unbindTimeouts_{ 0 };
		// 9e：容量降级计数 + Bezier 近似误差。
		std::atomic<uint64_t> rejected_{ 0 };
		std::atomic<uint64_t> rejectedQueueFull_{ 0 };
		std::atomic<uint64_t> rejectedSlotFull_{ 0 };
		std::atomic<uint32_t> cubicBezierSegments_{ 0 };
		std::atomic<double> cubicBezierMaxError_{ 0.0 };
		std::atomic<uint64_t> loopRebuilds_{ 0 };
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

	inline AnimationRuntime::HandleSlot& AnimationRuntime::SlotAt(uint32_t slot) {
		SlotPageTable* table = slotTable_.load(std::memory_order_acquire);
		aver::verify(table != nullptr && slot / kSlotPageSize < table->pageCapacity
			&& table->pages[slot / kSlotPageSize].load(std::memory_order_acquire) != nullptr,
			"动画句柄槽表损坏：slot 没有对应页（句柄索引越界或页表未发布）");
		return table->pages[slot / kSlotPageSize].load(std::memory_order_acquire)->items[slot % kSlotPageSize];
	}

	inline const AnimationRuntime::HandleSlot& AnimationRuntime::SlotAt(uint32_t slot) const {
		SlotPageTable* table = slotTable_.load(std::memory_order_acquire);
		aver::verify(table != nullptr && slot / kSlotPageSize < table->pageCapacity
			&& table->pages[slot / kSlotPageSize].load(std::memory_order_acquire) != nullptr,
			"动画句柄槽表损坏：slot 没有对应页（句柄索引越界或页表未发布）");
		return table->pages[slot / kSlotPageSize].load(std::memory_order_acquire)->items[slot % kSlotPageSize];
	}

	// RCU 式页表：读端 acquire load；写端建新表后 CAS release 发布，旧表进原子 retired 链，
	// 永不回收（页数有界）。最坏阻塞 = 0。
	inline void AnimationRuntime::EnsureSlot(uint32_t slot) {
		const uint32_t pageIndex = slot / kSlotPageSize;
		for (;;) {
			SlotPageTable* table = slotTable_.load(std::memory_order_acquire);
			if (table == nullptr) {
				auto fresh = std::make_unique<SlotPageTable>();
				fresh->pageCapacity = 8;
				fresh->pages = std::make_unique<std::atomic<SlotPage*>[]>(8);
				SlotPageTable* expected = nullptr;
				if (slotTable_.compare_exchange_strong(expected, fresh.get(),
					std::memory_order_acq_rel, std::memory_order_acquire)) {
					fresh.release();
					continue;
				}
				continue;
			}
			if (pageIndex >= table->pageCapacity) {
				uint32_t capacity = table->pageCapacity;
				while (capacity <= pageIndex) {
					capacity *= 2;
				}
				auto fresh = std::make_unique<SlotPageTable>();
				fresh->pageCapacity = capacity;
				fresh->pages = std::make_unique<std::atomic<SlotPage*>[]>(capacity);
				for (uint32_t index = 0; index < capacity; ++index) {
					fresh->pages[index].store(index < table->pageCapacity
						? table->pages[index].load(std::memory_order_acquire) : nullptr,
						std::memory_order_relaxed);
				}
				SlotPageTable* expected = table;
				if (slotTable_.compare_exchange_strong(expected, fresh.get(),
					std::memory_order_acq_rel, std::memory_order_acquire)) {
					SlotPageTable* retired = retiredTables_.load(std::memory_order_relaxed);
					do {
						table->retiredNext = retired;
					} while (!retiredTables_.compare_exchange_weak(retired, table,
						std::memory_order_acq_rel, std::memory_order_relaxed));
					fresh.release();
				}
				continue;
			}
			SlotPage* existing = table->pages[pageIndex].load(std::memory_order_acquire);
			if (existing == nullptr) {
				auto page = std::make_unique<SlotPage>();
				SlotPage* expected = nullptr;
				if (table->pages[pageIndex].compare_exchange_strong(expected, page.get(),
					std::memory_order_acq_rel, std::memory_order_acquire)) {
					page.release();
				}
			}
			return;
		}
	}

	inline void AnimationRuntime::PushFinishEvent(FinishEvent&& event) {
		finishEvents_.Push(std::move(event));
	}

	// Bind/Unbind 的整池复位：旧句柄的 (slot,generation) 全部失效；页表/页内存保留复用。
	inline void AnimationRuntime::ResetAllSlots() {
		const uint32_t high = slotHighWater_.load(std::memory_order_relaxed);
		SlotPageTable* table = slotTable_.load(std::memory_order_acquire);
		if (table != nullptr) {
			for (uint32_t slot = 0; slot < high; ++slot) {
				const uint32_t pageIndex = slot / kSlotPageSize;
				if (pageIndex >= table->pageCapacity) {
					continue;
				}
				SlotPage* page = table->pages[pageIndex].load(std::memory_order_acquire);
				if (page == nullptr) {
					continue;
				}
				HandleSlot& target = page->items[slot % kSlotPageSize];
				target.state.store(0, std::memory_order_relaxed);
				target.action.store(0, std::memory_order_relaxed);
				target.progress.store(0.0f, std::memory_order_relaxed);
				target.iterationsCompleted.store(0, std::memory_order_relaxed);
				target.callbackCount.store(0, std::memory_order_release);
				target.lastReason.store(0, std::memory_order_release);
				target.lastByUser.store(0, std::memory_order_release);
				target.inFreeList.store(0, std::memory_order_relaxed);
				for (uint32_t index = 0; index < 4; ++index) {
					target.ready[index].store(0, std::memory_order_relaxed);
					target.called[index].store(0, std::memory_order_relaxed);
					if (target.tokens[index]) {
						target.tokens[index]->active.store(false, std::memory_order_release);
					}
				}
				target.generation.fetch_add(1, std::memory_order_acq_rel);
			}
		}
		freeHead_.store(0xFFFFFFFFu, std::memory_order_release);
		nextSlot_.store(0, std::memory_order_relaxed);
		slotHighWater_.store(0, std::memory_order_relaxed);
	}

	// 帧尾（终态事件派发完）统一回收 finished 槽，供下一次 animate 复用。
	inline void AnimationRuntime::ReclaimFinishedSlots() {
		const uint32_t high = slotHighWater_.load(std::memory_order_acquire);
		SlotPageTable* table = slotTable_.load(std::memory_order_acquire);
		if (table == nullptr) {
			return;
		}
		for (uint32_t slot = 0; slot < high; ++slot) {
			const uint32_t pageIndex = slot / kSlotPageSize;
			if (pageIndex >= table->pageCapacity) {
				continue;
			}
			SlotPage* page = table->pages[pageIndex].load(std::memory_order_acquire);
			if (page == nullptr) {
				continue;
			}
			HandleSlot& target = page->items[slot % kSlotPageSize];
			if (target.state.load(std::memory_order_acquire) < 2) {
				continue;
			}
			uint8_t expected = 0;
			if (target.inFreeList.compare_exchange_strong(expected, 1,
				std::memory_order_acq_rel, std::memory_order_relaxed)) {
				uint32_t head = freeHead_.load(std::memory_order_relaxed);
				do {
					target.freeNext.store(head, std::memory_order_relaxed);
				} while (!freeHead_.compare_exchange_weak(head, slot,
					std::memory_order_acq_rel, std::memory_order_relaxed));
			}
		}
	}

	inline void AnimationRuntime::RejectSlot(uint32_t slot, uint32_t generation, uint64_t bindToken) {
		if (!ValidSlot(slot) || bindToken == 0) {
			return;
		}
		if (bindGeneration_.load(std::memory_order_acquire) != bindToken) {
			return;   // 令牌已失效（宿主换了/已解绑）：不许写新宿主的槽
		}
		auto& target = SlotAt(slot);
		if (target.generation.load(std::memory_order_acquire) != generation) {
			return;
		}
		rejected_.fetch_add(1, std::memory_order_acq_rel);
		target.state.store(2, std::memory_order_release);
		target.lastReason.store(static_cast<uint8_t>(FinishReason::Rejected), std::memory_order_release);
		target.lastByUser.store(0, std::memory_order_release);
		target.progress.store(0.0f, std::memory_order_release);
		target.iterationsCompleted.store(0, std::memory_order_release);
		FinishEvent event;
		event.slot = slot;
		event.generation = generation;
		event.reason = static_cast<uint8_t>(FinishReason::Rejected);
		PushFinishEvent(std::move(event));
		RequestFrame();
	}

	inline AnimationRuntime::HandleSlot& AnimationRuntime::SlotOf(uint32_t slot) {
		aver::verify(ValidSlot(slot), "动画句柄槽越界：slot 不在已发布的高水位内，句柄存储已损坏");
		return SlotAt(slot);
	}

	inline uint32_t AnimationRuntime::GenerationOf(uint32_t slot) const {
		return ValidSlot(slot) ? SlotAt(slot).generation.load(std::memory_order_acquire) : 0;
	}

	inline void AnimationRuntime::DiscardPendingRequests() {
		requests_.Clear();
		finishEvents_.Clear();
	}

	inline void AnimationRuntime::Bind(fusion::ui::UIAnimationSystem* system) {
		system_ = system;
		tracks_.clear();
		active_.store(0, std::memory_order_release);
		internalActive_.store(0, std::memory_order_release);
		// R26：不再有固定槽池；整池复位只清状态，页表/页内存留给新宿主复用。
		ResetAllSlots();
		// 上一宿主残留的队列/墓碑一律清掉（新宿主是全新场景，旧 owner 指针不再有效）。
		DiscardPendingRequests();
		ClearTombstones();
		// P0-A2 ②：只登记待发布代际，令牌保持无效；SetFrameRequest 先写 fn/context 再 release 发布。
		const uint64_t next = nextBindGeneration_.fetch_add(1, std::memory_order_relaxed);
		pendingBindGeneration_ = next;
		bindGeneration_.store(0, std::memory_order_release);
		frameRequestFn_.store(nullptr, std::memory_order_relaxed);
		frameRequestContext_.store(nullptr, std::memory_order_relaxed);
	}

	inline bool AnimationRuntime::ClearFrameRequest() {
		// 先作废令牌再清函数指针：与 RequestFrame 的"先取令牌→in-flight→复查令牌"配对。
		bindGeneration_.store(0, std::memory_order_release);
		frameRequestFn_.store(nullptr, std::memory_order_release);
		frameRequestContext_.store(nullptr, std::memory_order_release);
		// P0-A2 ③：有界等待 in-flight（≤2ms）。UI 线程绝不能被回调拖过 2s（R23）；
		// 超时只计数、返回 false，由调用方**推迟析构宿主**（P0-2：UAF 防护）。
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2);
		while (frameRequestInFlight_.load(std::memory_order_acquire) != 0) {
			if (std::chrono::steady_clock::now() >= deadline) {
				unbindTimeouts_.fetch_add(1, std::memory_order_acq_rel);
				return false;
			}
			std::this_thread::yield();
		}
		return true;
	}

	inline bool AnimationRuntime::Unbind() {
		// 宿主销毁：P0-A2 先断唤醒令牌，再清两队列与活跃表；**不派发用户回调**。
		const bool drained = ClearFrameRequest();
		pendingBindGeneration_ = 0;
		system_ = nullptr;
		tracks_.clear();
		active_.store(0, std::memory_order_release);
		internalActive_.store(0, std::memory_order_release);
		DiscardPendingRequests();
		ClearTombstones();
		ResetAllSlots();
		return drained;
	}

	inline void AnimationRuntime::SetFrameRequest(void* context, void (*request)(void*)) {
		// P0-A2 ②：先写 fn/context，**最后** release 发布有效令牌。
		frameRequestContext_.store(context, std::memory_order_relaxed);
		frameRequestFn_.store(request, std::memory_order_relaxed);
		if (pendingBindGeneration_ != 0) {
			bindGeneration_.store(pendingBindGeneration_, std::memory_order_release);
		}
	}

	inline void AnimationRuntime::RequestFrame() {
		const uint64_t token = bindGeneration_.load(std::memory_order_acquire);
		if (token == 0) {
			return;   // 未绑定/令牌未发布/已 Unbind：绝不碰宿主
		}
		frameRequestInFlight_.fetch_add(1, std::memory_order_acq_rel);
		// 拿到 in-flight 后复查：Unbind 若已作废令牌，本次直接放弃（且 Unbind 的等待不会漏掉我们）；
		// 若令牌仍有效，Unbind 会（有界地）等本计数归零后才允许宿主析构。
		if (bindGeneration_.load(std::memory_order_acquire) == token) {
			auto request = frameRequestFn_.load(std::memory_order_acquire);
			void* context = frameRequestContext_.load(std::memory_order_acquire);
			if (request != nullptr) {
				request(context);
			}
		}
		frameRequestInFlight_.fetch_sub(1, std::memory_order_release);
	}

	inline uint32_t AnimationRuntime::AcquireSlot(bool /*persistent*/) {
		// R26：不再有固定 32/224 分区。所有槽都可增长、按需复用；infinite 动画只要不结束
		// 就一直是 active（不会被短动画轮转掉），分区已无必要。
		uint32_t slot = 0xFFFFFFFFu;
		for (;;) {
			uint32_t head = freeHead_.load(std::memory_order_acquire);
			if (head == 0xFFFFFFFFu) {
				break;
			}
			const uint32_t next = SlotAt(head).freeNext.load(std::memory_order_acquire);
			if (freeHead_.compare_exchange_weak(head, next,
				std::memory_order_acq_rel, std::memory_order_acquire)) {
				slot = head;
				SlotAt(slot).inFreeList.store(0, std::memory_order_relaxed);
				break;
			}
		}
		if (slot == 0xFFFFFFFFu) {
			slot = nextSlot_.fetch_add(1, std::memory_order_relaxed);
			EnsureSlot(slot);
			// 先发布页、再发布高水位：读者 acquire 到高水位时页一定可见（release/acquire）。
			const uint32_t want = slot + 1;
			uint32_t current = slotHighWater_.load(std::memory_order_relaxed);
			while (current < want
				&& !slotHighWater_.compare_exchange_weak(current, want,
					std::memory_order_release, std::memory_order_relaxed)) {
			}
		}
		auto& target = SlotAt(slot);
		// P0-B：先撤 ready 再换 generation，派发端"generation→count→ready→fn"就不会读到半新槽。
		// P0-4：called[] 一起清；旧 Connection 全部失效（token active=false），Dispatch 不会误派。
		for (uint32_t index = 0; index < 4; ++index) {
			target.ready[index].store(0, std::memory_order_release);
			target.called[index].store(0, std::memory_order_release);
			if (target.tokens[index]) {
				target.tokens[index]->active.store(false, std::memory_order_release);
			}
		}
		target.callbackCount.store(0, std::memory_order_release);
		target.generation.fetch_add(1, std::memory_order_acq_rel);
		target.progress.store(0.0f, std::memory_order_relaxed);
		target.iterationsCompleted.store(0, std::memory_order_relaxed);
		target.action.store(0, std::memory_order_relaxed);
		target.state.store(0, std::memory_order_release);
		return slot;
	}

	inline bool AnimationRuntime::Submit(detail::AnimationRequest&& request) {
		const uint32_t slot = request.slot;
		const uint32_t generation = request.generation;
		const uint64_t token = bindGeneration_.load(std::memory_order_acquire);
		// P0-A2：未绑定/令牌未发布 → 不排队、不唤醒。句柄按"令牌 0"报 finished。
		if (token == 0) {
			return false;
		}
		request.bindToken = token;
		// P0-B1：owner 已墓碑（同一绑定代际）→ 同样 Rejected（Detach 之后的新提交不许复活）。
		if (request.owner != nullptr && Tombstoned(request.owner, token)) {
			RejectSlot(slot, generation, token);
			return false;
		}
		// R26：无锁 MPSC 栈；消费者一次 Drain 反转成 FIFO，不因容量 Rejected。
		try {
			requests_.Push(std::move(request));
		}
		catch (const std::bad_alloc&) {
			const uint64_t total = rejectedOutOfMemory_.fetch_add(1, std::memory_order_acq_rel) + 1;
			detail::CapacityLog("anim-capacity: reason=outOfMemory rejectedOutOfMemory={} active={}\n",
				total, active_.load(std::memory_order_acquire));
			RejectSlot(slot, generation, token);
			return false;
		}
		// P0-A2 ②：Push 之后复查令牌；失效则**只标记失效并返回**。
		// P0-1：Submit 跑在 worker 线程，MPSC 队列的唯一消费者是 Pump/场景线程——
		// 这里绝不能 drain（会和 Pump 抢消费者、清掉新宿主的请求）。这条请求带旧 token，
		// Pump 会按 token 丢弃；若已换宿主，Bind 也会在场景线程整队清空。
		if (bindGeneration_.load(std::memory_order_acquire) != token) {
			return false;
		}
		// P0-3：入队后必须请求一帧，否则空闲窗口不会醒（onFrame 不再被调用）。
		RequestFrame();
		return true;
	}

	inline void AnimationRuntime::RequestControl(uint32_t slot, uint32_t generation, uint64_t bindToken, int action) {
		if (!ValidSlot(slot) || bindToken == 0) {
			return;
		}
		// 旧绑定代际的句柄不许控制新宿主。
		if (bindGeneration_.load(std::memory_order_acquire) != bindToken) {
			return;
		}
		auto& target = SlotAt(slot);
		if (target.generation.load(std::memory_order_acquire) != generation) {
			return;
		}
		if (target.state.load(std::memory_order_acquire) >= 2) {
			return;
		}
		target.action.store(static_cast<uint8_t>(action), std::memory_order_release);
	}

	inline ui::Connection AnimationRuntime::RegisterFinishCallback(uint32_t slot, uint32_t generation,
		uint64_t bindToken, std::function<void(const AnimationFinish&)> callback) {
		if (!ValidSlot(slot) || bindToken == 0) {
			return {};
		}
		if (bindGeneration_.load(std::memory_order_acquire) != bindToken) {
			return {};
		}
		auto& target = SlotAt(slot);
		if (target.generation.load(std::memory_order_acquire) != generation) {
			return {};
		}
		// P0-D：CAS 占位拿唯一 index（并发注册不会互相覆盖）。
		uint32_t index = target.callbackCount.load(std::memory_order_relaxed);
		for (;;) {
			if (index >= 4) {
				return {};   // 4 槽满：显式失败（调用方拿到空 Connection）
			}
			if (target.callbackCount.compare_exchange_weak(index, index + 1,
				std::memory_order_acq_rel, std::memory_order_relaxed)) {
				break;
			}
		}
		// 占位成功后才写 fn；ready[i] release 发布，派发端 acquire 读 `ready` 后才敢读 `callbacks[i]`。
		target.callbacks[index] = std::move(callback);
		// P0-4：复用槽位预建的持久 token（避免在派发并发路径上搬 shared_ptr）。
		auto token = target.tokens[index];
		if (!token) {
			token = std::make_shared<detail::ConnectionToken>();
			target.tokens[index] = token;
		}
		token->active.store(true, std::memory_order_release);
		target.called[index].store(0, std::memory_order_release);
		target.ready[index].store(1, std::memory_order_release);
		// P0-4：槽已经是 terminal（finished/Rejected/Detached）→ 压一条只喂本槽位的补发事件。
		// 用 onlyIndex + called[] 保证"恰好一次"：若原终态事件尚未派发，两条事件先到先得。
		if (target.state.load(std::memory_order_acquire) >= 2) {
			FinishEvent event;
			event.slot = slot;
			event.generation = generation;
			event.reason = target.lastReason.load(std::memory_order_acquire);
			event.byUser = target.lastByUser.load(std::memory_order_acquire);
			event.onlyIndex = static_cast<uint8_t>(index);
			PushFinishEvent(std::move(event));
			RequestFrame();
		}
		return ui::Connection(std::move(token));
	}

	inline float AnimationRuntime::ProgressOf(uint32_t slot, uint32_t generation, uint64_t bindToken) const {
		if (!ValidSlot(slot)) {
			return 0.0f;
		}
		// 令牌 0 / 令牌不符（宿主已换）→ 旧句柄一律报"已结束"。
		if (bindToken == 0 || bindGeneration_.load(std::memory_order_acquire) != bindToken) {
			return 1.0f;
		}
		const auto& target = SlotAt(slot);
		if (target.generation.load(std::memory_order_acquire) != generation) {
			return 1.0f;   // 已被回收：旧句柄一律报"已结束"
		}
		return target.progress.load(std::memory_order_acquire);
	}

	inline bool AnimationRuntime::FinishedOf(uint32_t slot, uint32_t generation, uint64_t bindToken) const {
		if (!ValidSlot(slot)) {
			return true;
		}
		if (bindToken == 0 || bindGeneration_.load(std::memory_order_acquire) != bindToken) {
			return true;
		}
		const auto& target = SlotAt(slot);
		if (target.generation.load(std::memory_order_acquire) != generation) {
			return true;
		}
		return target.state.load(std::memory_order_acquire) >= 2;
	}

	inline uint64_t AnimationRuntime::IterationsCompletedOf(uint32_t slot, uint32_t generation, uint64_t bindToken) const {
		if (!ValidSlot(slot)) {
			return 0;
		}
		if (bindToken == 0 || bindGeneration_.load(std::memory_order_acquire) != bindToken) {
			return 0;
		}
		const auto& target = SlotAt(slot);
		if (target.generation.load(std::memory_order_acquire) != generation) {
			return 0;
		}
		return target.iterationsCompleted.load(std::memory_order_acquire);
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

	inline bool AnimationRuntime::AppendSegment(IUIAnimationStoryboard* storyboard, IUIAnimationVariable* variable,
		const Easing& easing, double duration, double startValue, double endValue) {
		if (storyboard == nullptr || variable == nullptr) {
			return false;
		}
		if (duration <= 1e-9) {
			return true;
		}
		if (easing.kind != EasingKind::CubicBezier) {
			Microsoft::WRL::ComPtr<IUIAnimationTransition> transition;
			if (!CreateTransition(easing, duration, endValue, transition)) {
				return false;
			}
			return SUCCEEDED(storyboard->AddTransition(variable, transition.Get()));
		}
		if (!system_ || !system_->Library()) {
			return false;
		}
		// 9e：CubicBezier 用 ≤16 段线性近似。256 点采样的最大偏差 >1e-3 时加密（上限 64 段）。
		uint32_t segments = 16;
		std::vector<double> nodes;
		double error = 1.0;
		for (int attempt = 0; attempt < 3; ++attempt) {
			nodes.assign(static_cast<size_t>(segments) + 1, 0.0);
			nodes.back() = 1.0;
			for (uint32_t index = 1; index < segments; ++index) {
				const double x = static_cast<double>(index) / static_cast<double>(segments);
				nodes[index] = detail::CubicBezierYForX(x, easing.x1, easing.y1, easing.x2, easing.y2);
			}
			error = detail::CubicBezierLinearError(easing, nodes);
			if (error <= 1e-3) {
				break;
			}
			segments *= 2;
		}
		cubicBezierSegments_.store(segments, std::memory_order_release);
		cubicBezierMaxError_.store(error, std::memory_order_release);
		const double subDuration = duration / static_cast<double>(segments);
		for (uint32_t index = 0; index < segments; ++index) {
			const double target = startValue + (endValue - startValue) * nodes[index + 1];
			Microsoft::WRL::ComPtr<IUIAnimationTransition> transition;
			if (FAILED(system_->Library()->CreateLinearTransition(subDuration, target, &transition)) || !transition) {
				return false;
			}
			if (FAILED(storyboard->AddTransition(variable, transition.Get()))) {
				return false;
			}
		}
		return true;
	}

	inline bool AnimationRuntime::BuildStoryboard(Track& track, double now) {
		if (!system_ || !system_->Manager()) {
			return false;
		}
		if (track.infinite) {
			return BuildLoopStoryboard(track, now);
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
			if (!AppendSegment(storyboard.Get(), variable.Get(), track.easing, segmentDuration,
				track.keys[index].second, track.keys[index + 1].second)) {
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

	inline bool AnimationRuntime::AppendKeyframeSegment(IUIAnimationStoryboard* storyboard,
		IUIAnimationVariable* variable, const Easing& easing, double duration,
		double startValue, double endValue, UI_ANIMATION_KEYFRAME& begin, UI_ANIMATION_KEYFRAME& end) {
		if (storyboard == nullptr || variable == nullptr) {
			return false;
		}
		if (duration <= 1e-9) {
			return true;   // begin 保持不变
		}
		auto addSegment = [&](double segmentDuration, double target) {
			Microsoft::WRL::ComPtr<IUIAnimationTransition> transition;
			if (!CreateTransition(easing, segmentDuration, target, transition)) {
				return false;
			}
			UI_ANIMATION_KEYFRAME next = nullptr;
			if (FAILED(storyboard->AddKeyframeAtOffset(begin, segmentDuration, &next)) || next == nullptr) {
				return false;
			}
			if (FAILED(storyboard->AddTransitionBetweenKeyframes(variable, transition.Get(), begin, next))) {
				return false;
			}
			begin = next;
			end = next;
			return true;
		};
		if (easing.kind != EasingKind::CubicBezier) {
			return addSegment(duration, endValue);
		}
		// CubicBezier：与 AppendSegment 相同的 ≤16 段线性近似，但每段都插 keyframe。
		if (!system_ || !system_->Library()) {
			return false;
		}
		uint32_t segments = 16;
		std::vector<double> nodes;
		double error = 1.0;
		for (int attempt = 0; attempt < 3; ++attempt) {
			nodes.assign(static_cast<size_t>(segments) + 1, 0.0);
			nodes.back() = 1.0;
			for (uint32_t index = 1; index < segments; ++index) {
				const double x = static_cast<double>(index) / static_cast<double>(segments);
				nodes[index] = detail::CubicBezierYForX(x, easing.x1, easing.y1, easing.x2, easing.y2);
			}
			error = detail::CubicBezierLinearError(easing, nodes);
			if (error <= 1e-3) {
				break;
			}
			segments *= 2;
		}
		cubicBezierSegments_.store(segments, std::memory_order_release);
		cubicBezierMaxError_.store(error, std::memory_order_release);
		const double subDuration = duration / static_cast<double>(segments);
		for (uint32_t index = 0; index < segments; ++index) {
			const double target = startValue + (endValue - startValue) * nodes[index + 1];
			if (!addSegment(subDuration, target)) {
				return false;
			}
		}
		return true;
	}

	inline bool AnimationRuntime::BuildCycleStoryboard(Track& track, double scheduleAt) {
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
		UI_ANIMATION_KEYFRAME begin = nullptr;
		if (FAILED(storyboard->AddKeyframeAtOffset(UI_ANIMATION_KEYFRAME_STORYBOARD_START, 0.0, &begin))) {
			return false;
		}
		// 注意：begin 为 nullptr 是**合法**的——它就是 UI_ANIMATION_KEYFRAME_STORYBOARD_START
		// 的表示（Windows Animation 的哨兵值），后续 AddKeyframeAtOffset(begin, ...) 照样可用。
		UI_ANIMATION_KEYFRAME cursor = begin;
		for (size_t index = 0; index + 1 < track.keys.size(); ++index) {
			const double segmentDuration = track.keys[index + 1].first - track.keys[index].first;
			if (segmentDuration <= 1e-9) {
				continue;
			}
			if (!AppendKeyframeSegment(storyboard.Get(), variable.Get(), track.easing, segmentDuration,
				track.keys[index].second, track.keys[index + 1].second, cursor, cursor)) {
				return false;
			}
		}
		if (FAILED(storyboard->Schedule(scheduleAt))) {
			return false;
		}
		track.variable = std::move(variable);
		track.storyboard = std::move(storyboard);
		track.nativeRepeat = false;
		track.loopBoundary = scheduleAt + track.cycleDuration;
		return true;
	}

	inline bool AnimationRuntime::BuildLoopStoryboard(Track& track, double now) {
		if (!system_ || !system_->Manager()) {
			return false;
		}
		if (track.keys.size() < 2 || track.cycleDuration <= 1e-9) {
			return false;
		}
		const double scheduleAt = now + track.delay;
		if (!detail::ForceLoopRebuild()) {
			Microsoft::WRL::ComPtr<IUIAnimationVariable> variable;
			if (FAILED(system_->Manager()->CreateAnimationVariable(track.startValue, &variable)) || !variable) {
				return false;
			}
			Microsoft::WRL::ComPtr<IUIAnimationStoryboard> storyboard;
			if (FAILED(system_->Manager()->CreateStoryboard(&storyboard)) || !storyboard) {
				return false;
			}
			UI_ANIMATION_KEYFRAME begin = nullptr;
			if (SUCCEEDED(storyboard->AddKeyframeAtOffset(UI_ANIMATION_KEYFRAME_STORYBOARD_START, 0.0, &begin))) {
				UI_ANIMATION_KEYFRAME cursor = begin;
				bool chained = true;
				for (size_t index = 0; chained && index + 1 < track.keys.size(); ++index) {
					const double segmentDuration = track.keys[index + 1].first - track.keys[index].first;
					if (segmentDuration <= 1e-9) {
						continue;
					}
					chained = AppendKeyframeSegment(storyboard.Get(), variable.Get(), track.easing,
						segmentDuration, track.keys[index].second, track.keys[index + 1].second, cursor, cursor);
				}
				if (chained && SUCCEEDED(storyboard->RepeatBetweenKeyframes(begin, cursor, UI_ANIMATION_REPEAT_INDEFINITELY))
					&& SUCCEEDED(storyboard->Schedule(scheduleAt))) {
					track.variable = std::move(variable);
					track.storyboard = std::move(storyboard);
					track.nativeRepeat = true;
					track.loopBoundary = scheduleAt + track.cycleDuration;
					return true;
				}
			}
			if (storyboard) {
				storyboard->Abandon();
			}
		}
		// 原生 repeat 不可用（或强制 rebuild）：一个周期一条 storyboard，周期边界原地重建。
		return BuildCycleStoryboard(track, scheduleAt);
	}

	inline void AnimationRuntime::RebuildLoopCycle(Track& track, double boundary) {
		if (track.storyboard) {
			track.storyboard->Abandon();
		}
		track.storyboard.Reset();
		track.variable.Reset();
		if (!BuildCycleStoryboard(track, boundary)) {
			FinishTrack(track, FinishReason::Rejected, false);
			return;
		}
		loopRebuilds_.fetch_add(1, std::memory_order_acq_rel);
	}

	inline void AnimationRuntime::PrepareLoopWraps(double now) {
		// 必须在 system_->UpdateAt(now) 之前：新 storyboard 的 Schedule 时刻 = 周期边界
		// （已经在过去），Update 会把它推进到 now，于是本帧采样值与上一帧严格连续。
		for (auto& track : tracks_) {
			if (track.finished || !track.infinite || track.nativeRepeat) {
				continue;
			}
			if (track.cycleDuration <= 1e-9) {
				continue;
			}
			int rebuilt = 0;
			while (now >= track.loopBoundary && rebuilt < 8) {
				const double boundary = track.loopBoundary;
				RebuildLoopCycle(track, boundary);
				if (track.finished) {
					break;
				}
				track.loopBoundary = boundary + track.cycleDuration;
				++rebuilt;
			}
		}
	}

	inline void AnimationRuntime::FinishInfiniteAtRoundEnd(Track& track, double now, bool byUser) {
		const double elapsed = (std::max)(0.0, now - (track.start + track.delay));
		const double roundIndex = track.roundDuration > 1e-9
			? std::floor(elapsed / track.roundDuration)
			: 0.0;
		const double roundEnd = (roundIndex + 1.0) * track.roundDuration;
		double value = track.finalValue;
		// 当前轮终值 = 周期关键帧里最后一个 offset <= roundEnd 的值。
		for (const auto& key : track.keys) {
			if (key.first <= roundEnd + 1e-9) {
				value = key.second;
			}
			else {
				break;
			}
		}
		if (track.storyboard) {
			track.storyboard->Abandon();
		}
		track.storyboard.Reset();
		track.variable.Reset();
		FinishTrack(track, FinishReason::Completed, byUser);
		// FinishTrack 的 Completed 分支会写 finalValue（周期末值）；这里覆盖成本轮终值。
		WriteValue(track, value);
		SlotOf(track.slot).progress.store(1.0f, std::memory_order_release);
		SlotOf(track.slot).iterationsCompleted.store(static_cast<uint64_t>(roundIndex) + 1, std::memory_order_release);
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
		PushFinishEvent(std::move(event));
	}

	inline void AnimationRuntime::StartRequest(detail::AnimationRequest&& request, double now) {
		// P0-A2/P0-B1：启动前**双重校验**——令牌必须仍是提交时那个宿主，owner 必须没有墓碑
		// （Pump 处理期间也可能刚落墓碑）。任一不成立就丢弃：不写属性、不建 storyboard。
		const uint64_t token = bindGeneration_.load(std::memory_order_acquire);
		if (request.bindToken != token || token == 0) {
			return;
		}
		if (!ValidSlot(request.slot)
			|| SlotAt(request.slot).generation.load(std::memory_order_acquire) != request.generation) {
			return;
		}
		if (request.owner != nullptr && Tombstoned(request.owner, token)) {
			MarkSlotDetached(request.slot, request.generation);
			return;
		}
		// R26：活跃数不再有上限（只有 softLimit 计数）；这里只保留启动前的令牌/槽校验。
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
		track.infinite = request.infinite;
		track.roundDuration = request.roundDuration;
		track.cycleDuration = request.cycleDuration;
		track.iterations = request.iterations;
		track.nativeRepeat = false;
		track.loopBoundary = now + request.delay + request.cycleDuration;
		track.startValue = track.keys.empty() ? 0.0 : track.keys.front().second;
		track.finalValue = track.keys.empty() ? track.startValue : track.keys.back().second;

		if (track.infinite) {
			// 无限循环：永不进"瞬时完成"分支；周期/轮时长非法一律 Rejected（不静默降级）。
			if (track.keys.size() < 2 || track.roundDuration <= 1e-9 || track.cycleDuration <= 1e-9) {
				FinishTrack(track, FinishReason::Rejected, false);
				return;
			}
			if (!BuildStoryboard(track, now)) {
				FinishTrack(track, FinishReason::Rejected, false);
				return;
			}
			SlotOf(track.slot).state.store(1, std::memory_order_release);
			SlotOf(track.slot).progress.store(0.0f, std::memory_order_release);
			SlotOf(track.slot).iterationsCompleted.store(0, std::memory_order_release);
			tracks_.push_back(std::move(track));
			active_.store(tracks_.size(), std::memory_order_release);
			return;
		}

		// 多关键帧串行 + 有限轮次展开（轮次已在 animate_for 里按整数展开）。
		if (track.keys.size() < 2 || track.duration <= 0.0) {
			// 瞬时：本帧直接落终值，帧尾派一次 Completed。
			WriteValue(track, track.finalValue);
			SlotOf(track.slot).progress.store(1.0f, std::memory_order_release);
			SlotOf(track.slot).iterationsCompleted.store(
				track.iterations > 0.0 ? static_cast<uint64_t>(track.iterations) : 1,
				std::memory_order_release);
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
		SlotOf(track.slot).iterationsCompleted.store(0, std::memory_order_release);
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
			if (!track.infinite && track.iterations > 0.0) {
				SlotOf(track.slot).iterationsCompleted.store(
					static_cast<uint64_t>(track.iterations), std::memory_order_release);
			}
		}
		if (SlotOf(track.slot).generation.load(std::memory_order_acquire) == track.generation) {
			SlotOf(track.slot).state.store(2, std::memory_order_release);
			SlotOf(track.slot).lastReason.store(static_cast<uint8_t>(reason), std::memory_order_release);
			SlotOf(track.slot).lastByUser.store(byUser ? 1 : 0, std::memory_order_release);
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

	inline void AnimationRuntime::ReverseInfiniteTrack(Track& track, double now, double beforeValue) {
		// 无限循环的 reverse：退出循环，变成"从当前值沿当前轮原路退回本轮起点"的有限动画
		// （时长 = 本轮已播放时长，语义与有限动画 reverse 一致）。
		if (track.roundDuration <= 1e-9) {
			return;
		}
		const double elapsed = now - (track.start + track.delay);
		if (elapsed <= 1e-6) {
			return;   // delay 期间：等它真正开始
		}
		const double roundIndex = std::floor(elapsed / track.roundDuration);
		const double roundStart = roundIndex * track.roundDuration;
		const double played = (std::min)(elapsed - roundStart, track.roundDuration);
		if (played <= 1e-6) {
			return;
		}
		std::vector<std::pair<double, double>> roundKeys;
		roundKeys.reserve(track.keys.size());
		for (const auto& key : track.keys) {
			if (key.first < roundStart - 1e-9 || key.first > roundStart + track.roundDuration + 1e-9) {
				continue;
			}
			roundKeys.emplace_back(key.first - roundStart, key.second);
		}
		if (roundKeys.size() < 2) {
			return;
		}
		track.infinite = false;
		track.nativeRepeat = false;
		track.cycleDuration = 0.0;
		track.keys = std::move(roundKeys);
		track.duration = played;
		track.delay = 0.0;
		// ReverseTrack 用 now - (start+delay) 反推 played：把 start 挪到本轮起点，两者一致。
		track.start = now - played;
		track.startValue = track.keys.front().second;
		track.finalValue = track.keys.back().second;
		ReverseTrack(track, now, beforeValue);
	}

	inline bool AnimationRuntime::Tombstoned(void* owner, uint64_t bindToken) const {
		if (owner == nullptr || bindToken == 0) {
			return false;
		}
		if (tombstoneCount_.load(std::memory_order_acquire) == 0) {
			return false;   // 常见路径：本次绑定还没有任何 owner 销毁
		}
		const uintptr_t target = reinterpret_cast<uintptr_t>(owner);
		for (const auto& tombstone : tombstones_) {
			const uintptr_t current = reinterpret_cast<uintptr_t>(tombstone.owner.load(std::memory_order_acquire));
			if (current == 0 || (current & ~kTombstoneClaim) != target) {
				continue;
			}
			if ((current & kTombstoneClaim) != 0) {
				return true;   // 正在插入：保守视为墓碑（窗口只有几条指令）
			}
			// 代际不同的历史墓碑不拦新宿主（指针复用/宿主换代）。
			if (tombstone.bind.load(std::memory_order_acquire) == bindToken) {
				return true;
			}
		}
		return false;
	}

	inline void AnimationRuntime::AddTombstone(void* owner) {
		const uint64_t token = bindGeneration_.load(std::memory_order_acquire);
		if (owner == nullptr || token == 0) {
			return;
		}
		if (Tombstoned(owner, token)) {
			return;
		}
		const uintptr_t target = reinterpret_cast<uintptr_t>(owner);
		// 开放寻址：找空槽；CAS 占位（低位置 1）→ 写代际 → 发布 owner。
		for (auto& tombstone : tombstones_) {
			void* expected = nullptr;
			if (tombstone.owner.compare_exchange_strong(expected, reinterpret_cast<void*>(target | kTombstoneClaim),
				std::memory_order_acq_rel, std::memory_order_relaxed)) {
				tombstone.bind.store(token, std::memory_order_release);
				tombstone.owner.store(owner, std::memory_order_release);
				tombstoneCount_.fetch_add(1, std::memory_order_release);
				return;
			}
		}
		// 表满：优先覆盖"非本代"的历史墓碑（不会覆盖本代仍有效的墓碑）。
		for (auto& tombstone : tombstones_) {
			if (tombstone.bind.load(std::memory_order_acquire) != token) {
				tombstone.bind.store(token, std::memory_order_relaxed);
				tombstone.owner.store(owner, std::memory_order_release);
				return;
			}
		}
		// 极端：256 个本代 owner 同帧销毁。按地址哈希覆盖一格并计数（不静默）。
		tombstoneOverflows_.fetch_add(1, std::memory_order_acq_rel);
		const size_t index = (target / 16u) % kMaxTombstones;
		tombstones_[index].bind.store(token, std::memory_order_relaxed);
		tombstones_[index].owner.store(owner, std::memory_order_release);
	}

	inline void AnimationRuntime::ClearTombstones() {
		for (auto& tombstone : tombstones_) {
			tombstone.owner.store(nullptr, std::memory_order_release);
			tombstone.bind.store(0, std::memory_order_relaxed);
		}
		tombstoneCount_.store(0, std::memory_order_release);
	}

	inline void AnimationRuntime::DetachOwner(void* owner) {
		if (owner == nullptr) {
			return;
		}
		// P0-B1：析构可能在任意线程 —— 这里只有原子写 + 原子读，不碰队列/track/属性 setter。
		// 墓碑**持久**（Pump 不清），同一绑定代际内永久拦死该 owner；Detached 不入队完成事件。
		AddTombstone(owner);
		RequestFrame();   // 叫醒场景线程做统一清理；宿主已解绑时令牌已作废，什么都不做。
	}

	inline void AnimationRuntime::ReviveOwner(void* owner) {
		if (owner == nullptr || tombstoneCount_.load(std::memory_order_acquire) == 0) {
			return;
		}
		const uintptr_t target = reinterpret_cast<uintptr_t>(owner);
		for (auto& tombstone : tombstones_) {
			const uintptr_t current = reinterpret_cast<uintptr_t>(tombstone.owner.load(std::memory_order_acquire));
			if (current == 0 || (current & ~kTombstoneClaim) != target) {
				continue;
			}
			void* expected = reinterpret_cast<void*>(current);
			if (tombstone.owner.compare_exchange_strong(expected, nullptr,
				std::memory_order_acq_rel, std::memory_order_relaxed)) {
				tombstone.bind.store(0, std::memory_order_relaxed);
				if (tombstoneCount_.load(std::memory_order_acquire) > 0) {
					tombstoneCount_.fetch_sub(1, std::memory_order_acq_rel);
				}
			}
		}
	}

	inline void AnimationRuntime::MarkSlotDetached(uint32_t slot, uint32_t generation) {
		if (!ValidSlot(slot)) {
			return;
		}
		auto& target = SlotAt(slot);
		if (target.generation.load(std::memory_order_acquire) != generation) {
			return;
		}
		target.state.store(2, std::memory_order_release);
		target.lastReason.store(static_cast<uint8_t>(FinishReason::Detached), std::memory_order_release);
		target.lastByUser.store(0, std::memory_order_release);
		target.callbackCount.store(0, std::memory_order_release);
		for (uint32_t index = 0; index < 4; ++index) {
			target.ready[index].store(0, std::memory_order_release);
			target.called[index].store(0, std::memory_order_release);
		}
	}

	inline void AnimationRuntime::FreezeTrack(Track& track) {
		if (track.finished) {
			return;
		}
		track.finished = true;
		// P0-B1：Detached 必须真正停掉 UIAnimation（只标记 finished 的话 storyboard 还在跑，
		// 变量仍会被推进）。Abandon 后释放 variable/storyboard。
		if (track.storyboard) {
			track.storyboard->Abandon();
		}
		track.storyboard.Reset();
		track.variable.Reset();
		MarkSlotDetached(track.slot, track.generation);   // state=Detached（=2）+ callbacks=0
	}

	inline void AnimationRuntime::StepTrack(Track& track, double now, uint64_t bindToken) {
		if (track.finished) {
			return;
		}
		// 槽被复用（generation 变了）：旧 track 是孤儿，必须停掉；否则它会继续跑、
		// 继续写 Property，而句柄已经指向新槽（ActiveCount 也会与 finished 不自洽）。
		if (SlotOf(track.slot).generation.load(std::memory_order_acquire) != track.generation) {
			if (track.storyboard) {
				track.storyboard->Abandon();
			}
			track.storyboard.Reset();
			track.variable.Reset();
			track.finished = true;
			return;
		}
		// P0-B1 双校验①：进门先看实时墓碑（Detach 可能在上一次 Pump 之后才落）。
		if (track.owner != nullptr && Tombstoned(track.owner, bindToken)) {
			FreezeTrack(track);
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
				if (track.infinite) {
					// 无限循环的 finish：停在**当前轮**终值（不是整个周期末值），再收尾。
					FinishInfiniteAtRoundEnd(track, now, true);
					return;
				}
				FinishTrack(track, FinishReason::Completed, true);
				return;
			}
			if (action == 3) {   // reverse：先从动作前值冻住，再从它反向重建
				WriteValue(track, before);
				if (track.infinite) {
					ReverseInfiniteTrack(track, now, before);
					return;
				}
				ReverseTrack(track, now, before);
				return;
			}
		}

		const double elapsed = now - (track.start + track.delay);
		if (track.infinite) {
			// 无限循环：原生 repeat 的变量由 manager 每帧推进；这里只负责
			// progress（本轮 0..1）与 iterationsCompleted 的归一化，**永不**自动 finished。
			if (track.roundDuration <= 1e-9 || track.cycleDuration <= 1e-9) {
				FinishTrack(track, FinishReason::Rejected, false);
				return;
			}
			if (elapsed < 0.0) {
				if (track.owner != nullptr && Tombstoned(track.owner, bindToken)) {
					FreezeTrack(track);
					return;
				}
				SlotOf(track.slot).progress.store(0.0f, std::memory_order_release);
				return;
			}
			// P0-B1 双校验②：写 setter 前再查一次墓碑。
			if (track.owner != nullptr && Tombstoned(track.owner, bindToken)) {
				FreezeTrack(track);
				return;
			}
			const double completed = std::floor(elapsed / track.roundDuration);
			const double phase = (std::clamp)(elapsed - completed * track.roundDuration, 0.0, track.roundDuration);
			WriteValue(track, ReadVariable(track));
			SlotOf(track.slot).progress.store(
				static_cast<float>((std::clamp)(phase / track.roundDuration, 0.0, 1.0)),
				std::memory_order_release);
			SlotOf(track.slot).iterationsCompleted.store(
				static_cast<uint64_t>(completed), std::memory_order_release);
			return;
		}
		if (elapsed < 0.0) {
			// P0-B1 双校验②：写 setter 前再查一次墓碑（Detach 并发撞进本帧）。
			if (track.owner != nullptr && Tombstoned(track.owner, bindToken)) {
				FreezeTrack(track);
				return;
			}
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
		// P0-B1 双校验②：真正写值前再查一次墓碑，命中就冻结、绝不调已析构 owner 的 setter。
		if (track.owner != nullptr && Tombstoned(track.owner, bindToken)) {
			FreezeTrack(track);
			return;
		}
		WriteValue(track, ReadVariable(track));
		SlotOf(track.slot).progress.store(static_cast<float>(progress), std::memory_order_release);
	}

	inline void AnimationRuntime::ReapFinishedTracks() {
		std::erase_if(tracks_, [](const Track& track) { return track.finished; });
	}

	inline void AnimationRuntime::Pump() {
		const uint64_t token = bindGeneration_.load(std::memory_order_acquire);
		if (!system_ || token == 0) {
			return;   // 未绑定 / 令牌尚未发布（Bind 与 SetFrameRequest 之间）
		}
		const double now = fusion::ui::UIAnimationSystem::NowSeconds();

		// P0-B1：墓碑**持久**（不再 exchange 清空）。逐条消费请求时按实时墓碑 + 代际双重校验；
		// 死 owner 的未消费请求直接丢弃（= 清空该 owner 队列），不 re-push，避免挤丢别人的请求。
		// R26：队列无界，一次 Pump 会把当前所有请求都启动（不再受 16 条环限制）。
		std::vector<detail::AnimationRequest> requestBatch;
		requests_.Drain(requestBatch);
		for (auto& request : requestBatch) {
			if (request.bindToken != token) {
				continue;
			}
			if (request.owner != nullptr && Tombstoned(request.owner, token)) {
				MarkSlotDetached(request.slot, request.generation);
				continue;
			}
			StartRequest(std::move(request), now);
		}

		// 已启动的 track：按实时墓碑冻结（Abandon storyboard + state=Detached + callbacks=0）。
		for (auto& track : tracks_) {
			if (!track.finished && track.owner != nullptr && Tombstoned(track.owner, token)) {
				FreezeTrack(track);
			}
		}
		ReapFinishedTracks();

		// 无限循环的 fallback 路径：在 Update 之前把到期的周期 storyboard 重建到边界时刻，
		// Update 后本帧采样值与上一帧连续（原生 repeat 路径此步为空转）。
		PrepareLoopWraps(now);

		system_->UpdateAt(now);   // 全 host 每帧恰好一次

		for (auto& track : tracks_) {
			if (!track.finished) {
				StepTrack(track, now, token);
			}
		}
		ReapFinishedTracks();
		active_.store(tracks_.size(), std::memory_order_release);
		// R26 软预算：超过 softLimit 只做计数 + 日志（env 开关），仍全速推进——绝不 Rejected/静默停。
		// R26 允许合并/降频；当前实现选择"不降频"，因为 5000 并发仍能满足 60fps 中间值要求。
		const size_t activeTracks = tracks_.size();
		const size_t soft = softLimit_.load(std::memory_order_acquire);
		if (activeTracks > soft) {
			const uint64_t frames = softLimited_.fetch_add(1, std::memory_order_acq_rel) + 1;
			detail::CapacityLog("anim-soft: active={} softLimit={} softLimitedFrames={}\n",
				activeTracks, soft, frames);
		}
		// R26 观测：track 表峰值字节（capacity × sizeof(Track)），给 animation_capacity.txt 用。
		const uint64_t trackBytes = static_cast<uint64_t>(tracks_.capacity()) * sizeof(Track);
		uint64_t previousPeak = peakTrackBytes_.load(std::memory_order_relaxed);
		while (trackBytes > previousPeak
			&& !peakTrackBytes_.compare_exchange_weak(previousPeak, trackBytes,
				std::memory_order_acq_rel, std::memory_order_relaxed)) {
		}
	}

	inline void AnimationRuntime::DispatchFrameEnd() {
		// 已完成的 track 早在 Pump 里从活跃表摘除（先摘表、再派发），
		// 所以 finished 只会派一次，回调里再 cancel 也不会二次触发。
		// 派发顺序固定（P0-B/P0-D/P0-4）：generation → count → ready → called/token → fn。
		std::vector<FinishEvent> finishBatch;
		finishEvents_.Drain(finishBatch);
		for (auto& event : finishBatch) {
			if (!ValidSlot(event.slot)) {
				continue;
			}
			auto& slot = SlotAt(event.slot);
			if (slot.generation.load(std::memory_order_acquire) != event.generation) {
				continue;
			}
			const uint32_t count = slot.callbackCount.load(std::memory_order_acquire);
			AnimationFinish payload{ static_cast<FinishReason>(event.reason), event.byUser != 0 };
			const uint32_t begin = event.onlyIndex == 0xFF ? 0 : event.onlyIndex;
			const uint32_t end = event.onlyIndex == 0xFF ? count : static_cast<uint32_t>(event.onlyIndex) + 1;
			for (uint32_t index = begin; index < end && index < 4; ++index) {
				if (slot.ready[index].load(std::memory_order_acquire) == 0) {
					continue;   // 占位了但 fn 还没发布：本帧跳过，绝不去读 callbacks[index]
				}
				// P0-4：同一槽位对同一终态事件只喂一次（补发与正常事件谁先到谁生效）。
				if (slot.called[index].exchange(1, std::memory_order_acq_rel) != 0) {
					continue;
				}
				// 派发前复查 generation：槽已被复用则旧事件不许打给新回调。
				if (slot.generation.load(std::memory_order_acquire) != event.generation) {
					break;
				}
				// Connection 已退订 / 槽已被回收：跳过。
				if (!slot.tokens[index]
					|| !slot.tokens[index]->active.load(std::memory_order_acquire)) {
					continue;
				}
				if (slot.callbacks[index]) {
					slot.callbacks[index](payload);
				}
			}
		}
		// R26：终态事件派发完再回收 finished 槽；下一次 animate 从这里复用。
		ReclaimFinishedSlots();
	}

} // namespace ui

#endif  // FUSION_UI_DETAIL_ANIMATION_BACKEND_HPP
