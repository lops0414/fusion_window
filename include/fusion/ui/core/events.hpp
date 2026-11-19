#ifndef FUSION_UI_CORE_EVENTS_HPP
#define FUSION_UI_CORE_EVENTS_HPP

// 事件与生命周期：ui::Signal<Args...>、ui::Connection / ui::Subscription、
// ui::LifetimeToken。
//
// 语义（docs/API_DESIGN.md §5、docs/THREADING.md §5 的落地版）：
//   · Connection = **持有句柄**：新 API（Signal::Connect(token, cb)、Property::OnChanged）
//     返回它；析构自动 Disconnect()（订阅者对象死了，回调不再触发）；Disconnect() 幂等、
//     任意线程可调；Connected() 可查（含 LifetimeToken 状态）。
//   · Subscription = **非持有句柄**：析构**不**断开。Signal::Listen / 需要显式取消时用它。
//   · 兼容（R-历史）：控件 facade 的 `Connection OnClick(...)` 里 `return signal.Connect(cb)`
//     且调用方普遍丢弃返回值（`ok.OnClick([&]{...});`，gallery/demo/hello 全这么写）。
//     C++ 的返回值省略让"丢弃的临时"和"存起来的局部"无法区分，所以 **不带 token 的
//     Signal::Connect / 控件 OnXxx 仍是旧的句柄语义：析构不断开**（`Connection` 不武装）。
//     要"离开作用域自动断开"，用下面任意一条：
//       Connection c = signal.Connect(token, cb);   // 带 LifetimeToken：武装
//       Connection c = property.OnChanged(cb);      // 新 API：武装
//       Connection c = signal.Listen(cb);           // Subscription -> Connection 升级：武装
//   · LifetimeToken = owner 的生命周期令牌：作为 Connect/OnChanged 的第一个参数传入；
//     owner 析构（或显式 Invalidate()）后所有绑定它的回调立即失效，且派发端在
//     **调用每个回调前**复查令牌，绝不在 owner 析构后再进回调（见 docs/THREADING.md §5）。
//   · Signal 订阅表：固定 32 槽的原子数组 + 不可变节点；Connect/Disconnect 任意线程，
//     Emit 可在任意线程；回调执行时不持任何锁。槽满显式失败（返回空句柄 + RejectedCount），
//     不静默丢弃。
//   · 回调默认在**触发线程**执行（Signal::Emit 的调用线程）。Property::OnChanged
//     走**宿主帧尾派发**（api/1b）：默认进当前宿主的 PropertyChangeQueue，帧尾统一 Drain，
//     同一帧多次写只回调一次末值；没有宿主上下文时退化为"写线程立即派发"（api/1a 行为，
//     无窗口工具/测试用）；FUSION_PROPERTY_IMMEDIATE=1 可强制恢复立即派发做 A/B。
//
// 线程契约矩阵：
//   | 操作                          | 允许线程 | 同步机制                          | 最坏阻塞        |
//   | Connect / Listen              | 任意     | 原子槽 CAS（不可变节点发布）      | 一次 CAS；满则立即失败 |
//   | Disconnect / 析构             | 任意     | 原子 store(release)               | 一次原子写      |
//   | Connected / SlotCount         | 任意     | 原子 load(acquire)                | 一次原子读      |
//   | Emit                          | 任意     | 原子快照 + 每回调复查令牌         | 0（不持锁）     |
//   | LifetimeToken::Invalidate     | owner 线程 | active=false + 等 inFlight 归零 | 一个正在跑的回调 |
//   | Property 写（无订阅）          | 任意     | 一次 relaxed 原子 load            | 一次原子读      |
//   | Property 写（有订阅）          | 任意     | 上述 + 每属性每帧一次入队 CAS      | 一次 CAS        |
//   | PropertyChangeQueue::Post     | 任意     | Vyukov MPSC 入队 CAS              | 一次 CAS；满则立即失败 |
//   | PropertyChangeQueue::Drain    | 宿主帧尾单消费者 | 出队 CAS + 回调不持锁      | 最多 2048 条    |
//   | PropertyChangeQueue::Cancel   | Property 析构线程 | 无锁 Cancel 栈            | 一次 CAS        |
//
// 已知技术债（写清楚，不假装没有）：
//   · Signal/Property 对象本身的销毁不能与其它线程的 Emit/写并发（对象生命周期契约）。
//   · 已经派发进 Emit 的回调可能跑完（Disconnect 只保证"之后不再进"）。
//   · Signal 析构后，外部残留的 Connection::Connected() 仍可能读到 token active=true
//     （token 不是 Signal 的弱引用）；Signal 析构前请先 DisconnectAll()/析构全部 Connection。

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace ui {

	namespace detail {

		struct LifetimeState;

		// 当前线程正在执行绑定到哪个 LifetimeState 的回调（用于"回调里析构 owner"时
		// 不让 Invalidate() 自等自）。
		inline thread_local LifetimeState* t_currentLifetime = nullptr;

		struct LifetimeState {
			std::atomic<bool> active{ true };
			std::atomic<int> inFlight{ 0 };

			[[nodiscard]] bool Active() const {
				return active.load(std::memory_order_acquire);
			}

			// owner 析构：先关闸，再等已经进入的回调退出。
			// 允许在回调内部析构 owner（t_currentLifetime == this）：此时不等待，
			// 但派发端会在下一个回调前复查 active，不会继续进用户代码。
			void Invalidate() {
				active.store(false, std::memory_order_release);
				if (t_currentLifetime == this) {
					return;
				}
				while (inFlight.load(std::memory_order_acquire) != 0) {
					std::this_thread::yield();
				}
			}
		};

		// Property 订阅槽的堆分配计数（进程级）：内联 8 槽是内嵌节点，不计；
		// 只有溢出链节点才 ++。测试用它证明"8 个以内零堆分配"（R4 订阅槽无上限）。
		inline std::uint64_t& ChangedSlotHeapAllocationCounter() {
			static std::uint64_t counter = 0;
			return counter;
		}

		inline std::uint64_t ChangedSlotHeapAllocationCount() {
			return ChangedSlotHeapAllocationCounter();
		}

		inline void NoteChangedSlotHeapAllocation() {
			++ChangedSlotHeapAllocationCounter();
		}

		// Signal / Property / Connection 共享的取消标志。用 shared_ptr 持有（不是
		// atomic<shared_ptr>）：这里是订阅表，不在属性路径上；每个槽与外部句柄
		// 各持一份，最后一份释放时统一回收。
		struct ConnectionToken {
			std::atomic<bool> active{ true };
			// 可选的 owner 生命周期令牌；nullptr = 不绑定生命周期。
			std::shared_ptr<LifetimeState> lifetime;

			[[nodiscard]] bool Active() const {
				if (!active.load(std::memory_order_acquire)) {
					return false;
				}
				const LifetimeState* life = lifetime.get();
				return life == nullptr || life->Active();
			}

			void Disconnect() {
				active.store(false, std::memory_order_release);
			}
		};

		class LifetimeCallbackScope {
		public:
			explicit LifetimeCallbackScope(LifetimeState* state)
				: state_(state), previous_(t_currentLifetime) {
				if (state_ != nullptr) {
					state_->inFlight.fetch_add(1, std::memory_order_acq_rel);
					t_currentLifetime = state_;
				}
			}

			~LifetimeCallbackScope() {
				if (state_ != nullptr) {
					t_currentLifetime = previous_;
					state_->inFlight.fetch_sub(1, std::memory_order_acq_rel);
				}
			}

			LifetimeCallbackScope(const LifetimeCallbackScope&) = delete;
			LifetimeCallbackScope& operator=(const LifetimeCallbackScope&) = delete;

		private:
			LifetimeState* state_ = nullptr;
			LifetimeState* previous_ = nullptr;
		};

		// 调用前复查令牌；绑定了 LifetimeToken 的订阅在回调期间登记 inFlight，
		// owner 的 Invalidate() 会等这个计数归零，保证回调返回前 owner 不析构。
		template <typename Callback>
		inline bool InvokeIfActive(ConnectionToken& token, Callback&& callback) {
			if (!token.Active()) {
				return false;
			}
			LifetimeState* life = token.lifetime.get();
			LifetimeCallbackScope scope(life);
			if (life != nullptr && !token.Active()) {
				return false;
			}
			callback();
			return true;
		}

		// 只有 alive 令牌（没有 ConnectionToken）的派发：给 Property 的帧尾队列用。
		// 派发期间登记 inFlight；Property 析构的 Invalidate() 会等回调退出，
		// 所以"取到 alive 之后 Property 被销毁"也不会在回调里用到已释放的 context。
		template <typename Callback>
		inline bool InvokeIfAlive(LifetimeState* state, Callback&& callback) {
			if (state != nullptr && !state->Active()) {
				return false;
			}
			LifetimeCallbackScope scope(state);
			if (state != nullptr && !state->Active()) {
				return false;
			}
			callback();
			return true;
		}

		// ---- api/1b：帧尾派发队列（每宿主一个实例）----
		//
		// PropertyBase（fusion::ui）= Property 在派发链路上的**类型擦除视图**（栈上临时对象，
		// 不是基类：不给成百上千个 Property 成员加 vtable）：
		//   context  → Property<T>*（不拥有；生命周期由 alive 令牌兜底）
		//   dispatch → "立即派发该属性的待处理变更"入口（读属性当前提交值）
		//   alive    → Property 析构时 Invalidate()；派发端调用前复查 + 回调期间登记
		//              inFlight，Property 析构会等回调退出 —— 队列里残留的视图绝不悬垂。
		//
		// 路由：
		//   · 每个宿主（ui::App 内部的 ShadowHost）有自己的 PropertyChangeQueue；
		//     宿主在帧首/帧尾/场景构建期间用 PropertyDispatchScope 把队列设为"当前"，
		//     这期间创建的 OnChanged 订阅与属性写都进该宿主的队列；
		//   · 没有宿主上下文时（无窗口工具/测试）用全局默认队列（SetPropertyChangeSink
		//     安装的就是它）；全局默认也没有 → 退化为 api/1a 的"写线程立即派发"。
		//   · FUSION_PROPERTY_IMMEDIATE=1 → 永远走 api/1a 的立即派发（A/B 对比开关）。
		//
		// 同一帧多次写只派发一次末值：每个 Property 的订阅表里有 `queued` 标志，
		// 第一次真值变化入队，后续写只更新值；帧尾 Drain 先清标志再回调（回调里再写
		// 会落到下一帧）。派发时读的是属性**当前提交值**，所以回调读到的是末值。
		//
		// 线程契约：
		//   | 操作            | 允许线程        | 同步机制                        | 最坏阻塞            |
		//   | Post            | 任意            | Vyukov MPSC 入队 CAS            | 一次 CAS；满则立即失败 |
		//   | Drain           | 宿主帧尾单消费者 | 出队 CAS + 回调不持锁           | 最多 kCapacity 条   |
		//   | Cancel          | Property 析构线程 | 无锁 Cancel 栈（每节点一次分配） | 一次 CAS            |
		//   | SetSink/SetDefault | 宿主启动/收尾（无并发写） | 普通写            | 0                   |
		struct PropertyDispatchItem {
			void* context = nullptr;
			void (*dispatch)(void* context) = nullptr;
			std::shared_ptr<LifetimeState> alive;

			[[nodiscard]] bool Alive() const {
				return alive == nullptr || alive->Active();
			}

			void DispatchNow() const {
				if (dispatch == nullptr) {
					return;
				}
				if (alive == nullptr) {
					dispatch(context);
					return;
				}
				InvokeIfAlive(alive.get(), [this] { dispatch(context); });
			}
		};

		class PropertyChangeQueue {
		public:
			static constexpr std::size_t kCapacity = 2048;
			using Sink = void (*)(void* context, PropertyDispatchItem* property);

			PropertyChangeQueue() {
				for (std::size_t index = 0; index < kCapacity; ++index) {
					cells_[index].sequence.store(index, std::memory_order_relaxed);
				}
			}

			~PropertyChangeQueue() {
				// 宿主销毁：不再有 Post/Drain 并发，未派发项与取消节点直接回收。
				std::shared_ptr<Pending> item;
				while (TryPop(item)) {
					item.reset();
				}
				CancelNode* node = cancelHead_.exchange(nullptr, std::memory_order_acq_rel);
				while (node != nullptr) {
					CancelNode* next = node->next;
					std::unique_ptr<CancelNode> owner(node);
					node = next;
				}
			}

			PropertyChangeQueue(const PropertyChangeQueue&) = delete;
			PropertyChangeQueue& operator=(const PropertyChangeQueue&) = delete;

			// 宿主覆盖 sink：nullptr = 队列默认行为（直接 view.DispatchNow()）。
			// 只允许在无并发写的启动/收尾阶段调用。
			void SetSink(Sink sink, void* context) {
				sinkContext_ = context;
				sink_ = sink;
			}

			[[nodiscard]] Sink GetSink() const {
				return sink_;
			}

			// 任意线程。返回 false = 队列满（RejectedCount++），调用方负责兜底。
			bool Post(const PropertyDispatchItem& view, std::uint64_t id,
				const std::shared_ptr<std::atomic<bool>>& queued) {
				auto item = std::make_shared<Pending>();
				item->view = view;
				item->id = id;
				item->queued = queued;
				if (!TryPush(std::move(item))) {
					rejected_.fetch_add(1, std::memory_order_relaxed);
					return false;
				}
				posted_.fetch_add(1, std::memory_order_relaxed);
				return true;
			}

			// Property 析构：把它的待派发项从逻辑队列里摘掉（Drain 时跳过）。
			// 分配一个取消节点（析构不热）；没有 Drain 时节点留到队列析构统一回收。
			void Cancel(std::uint64_t id) {
				std::unique_ptr<CancelNode> node = std::make_unique<CancelNode>();
				node->id = id;
				node->next = cancelHead_.load(std::memory_order_relaxed);
				while (!cancelHead_.compare_exchange_weak(node->next, node.get(),
					std::memory_order_release, std::memory_order_relaxed)) {
				}
				node.release();
				canceled_.fetch_add(1, std::memory_order_relaxed);
			}

			// 宿主帧尾单消费者：先摘除取消项，再按 FIFO 派发；回调执行时不持锁。
			// 只派发"本帧帧尾之前"入队的项：Drain 期间回调里新写的条目留到下一帧
			// （同一帧多次写只派发一次末值的边界定义）。
			std::size_t Drain() {
				std::vector<std::uint64_t> canceledIds;
				CancelNode* node = cancelHead_.exchange(nullptr, std::memory_order_acq_rel);
				while (node != nullptr) {
					canceledIds.push_back(node->id);
					CancelNode* next = node->next;
					std::unique_ptr<CancelNode> owner(node);
					node = next;
				}

				const std::size_t frameEnd = enqueuePos_.load(std::memory_order_acquire);
				std::size_t drained = 0;
				std::shared_ptr<Pending> item;
				while (drained < kCapacity
					&& dequeuePos_.load(std::memory_order_relaxed) < frameEnd
					&& TryPop(item)) {
					if (!canceledIds.empty()
						&& std::find(canceledIds.begin(), canceledIds.end(), item->id) != canceledIds.end()) {
						skipped_.fetch_add(1, std::memory_order_relaxed);
						item.reset();
						continue;
					}
					// 先清 queued 再回调：回调里再写同一属性会落到下一帧，不会本帧递归。
					if (item->queued) {
						item->queued->store(false, std::memory_order_release);
					}
					if (sink_ != nullptr) {
						if (item->view.Alive()) {
							sink_(sinkContext_, &item->view);
						}
					}
					else {
						item->view.DispatchNow();   // 内部再复查 alive 并登记 inFlight
					}
					item.reset();
					++drained;
					drained_.fetch_add(1, std::memory_order_relaxed);
				}
				return drained;
			}

			[[nodiscard]] std::uint64_t PostedCount() const {
				return posted_.load(std::memory_order_relaxed);
			}

			[[nodiscard]] std::uint64_t DrainedCount() const {
				return drained_.load(std::memory_order_relaxed);
			}

			[[nodiscard]] std::uint64_t RejectedCount() const {
				return rejected_.load(std::memory_order_relaxed);
			}

			[[nodiscard]] std::uint64_t CanceledCount() const {
				return canceled_.load(std::memory_order_relaxed);
			}

			[[nodiscard]] std::size_t PendingApprox() const {
				const std::uint64_t posted = posted_.load(std::memory_order_relaxed);
				const std::uint64_t drained = drained_.load(std::memory_order_relaxed);
				const std::uint64_t skipped = skipped_.load(std::memory_order_relaxed);
				return posted > drained + skipped
					? static_cast<std::size_t>(posted - drained - skipped)
					: 0;
			}

		private:
			struct Pending {
				PropertyDispatchItem view;
				std::uint64_t id = 0;
				std::shared_ptr<std::atomic<bool>> queued;
			};

			struct CancelNode {
				std::uint64_t id = 0;
				CancelNode* next = nullptr;
			};

			struct Cell {
				std::atomic<std::size_t> sequence{ 0 };
				std::shared_ptr<Pending> item;
			};

			bool TryPush(std::shared_ptr<Pending> item) {
				std::size_t position = enqueuePos_.load(std::memory_order_relaxed);
				for (;;) {
					Cell& cell = cells_[position % kCapacity];
					const std::size_t sequence = cell.sequence.load(std::memory_order_acquire);
					const auto difference = static_cast<std::ptrdiff_t>(sequence)
						- static_cast<std::ptrdiff_t>(position);
					if (difference == 0) {
						if (enqueuePos_.compare_exchange_weak(position, position + 1,
							std::memory_order_relaxed, std::memory_order_relaxed)) {
							cell.item = std::move(item);
							cell.sequence.store(position + 1, std::memory_order_release);
							return true;
						}
					}
					else if (difference < 0) {
						return false;   // 满
					}
					else {
						position = enqueuePos_.load(std::memory_order_relaxed);
					}
				}
			}

			bool TryPop(std::shared_ptr<Pending>& item) {
				std::size_t position = dequeuePos_.load(std::memory_order_relaxed);
				for (;;) {
					Cell& cell = cells_[position % kCapacity];
					const std::size_t sequence = cell.sequence.load(std::memory_order_acquire);
					const auto difference = static_cast<std::ptrdiff_t>(sequence)
						- static_cast<std::ptrdiff_t>(position + 1);
					if (difference == 0) {
						item = std::move(cell.item);
						cell.item = {};
						dequeuePos_.store(position + 1, std::memory_order_relaxed);
						cell.sequence.store(position + kCapacity, std::memory_order_release);
						return true;
					}
					if (difference < 0) {
						item = {};
						return false;
					}
					position = dequeuePos_.load(std::memory_order_relaxed);
				}
			}

			std::array<Cell, kCapacity> cells_{};
			std::atomic<std::size_t> enqueuePos_{ 0 };
			std::atomic<std::size_t> dequeuePos_{ 0 };
			std::atomic<std::uint64_t> posted_{ 0 };
			std::atomic<std::uint64_t> drained_{ 0 };
			std::atomic<std::uint64_t> skipped_{ 0 };
			std::atomic<std::uint64_t> rejected_{ 0 };
			std::atomic<std::uint64_t> canceled_{ 0 };
			std::atomic<CancelNode*> cancelHead_{ nullptr };
			Sink sink_ = nullptr;
			void* sinkContext_ = nullptr;
		};

		// 当前线程的宿主派发上下文（宿主帧首/帧尾/场景构建期间设置）。
		inline thread_local PropertyChangeQueue* t_currentPropertyQueue = nullptr;

		class PropertyDispatchScope {
		public:
			explicit PropertyDispatchScope(PropertyChangeQueue* queue)
				: previous_(t_currentPropertyQueue) {
				t_currentPropertyQueue = queue;
			}

			~PropertyDispatchScope() {
				t_currentPropertyQueue = previous_;
			}

			PropertyDispatchScope(const PropertyDispatchScope&) = delete;
			PropertyDispatchScope& operator=(const PropertyDispatchScope&) = delete;

		private:
			PropertyChangeQueue* previous_ = nullptr;
		};

		[[nodiscard]] inline PropertyChangeQueue* CurrentPropertyDispatchQueue() noexcept {
			return t_currentPropertyQueue;
		}

		inline std::atomic<PropertyChangeQueue*>& DefaultPropertyDispatchQueueSlot() {
			static std::atomic<PropertyChangeQueue*> slot{ nullptr };
			return slot;
		}

		[[nodiscard]] inline PropertyChangeQueue* DefaultPropertyDispatchQueue() noexcept {
			return DefaultPropertyDispatchQueueSlot().load(std::memory_order_acquire);
		}

		inline void SetDefaultPropertyDispatchQueue(PropertyChangeQueue* queue) noexcept {
			DefaultPropertyDispatchQueueSlot().store(queue, std::memory_order_release);
		}

		// 进程级默认队列：只有"显式安装全局默认 sink"（SetPropertyChangeSink）或
		// 无宿主的工具用；宿主自己的队列优先（多窗口互不串）。
		inline PropertyChangeQueue& GlobalDefaultPropertyQueue() {
			static PropertyChangeQueue queue;
			return queue;
		}

		inline std::size_t DrainDefaultPropertyDispatchQueue() {
			return GlobalDefaultPropertyQueue().Drain();
		}

		// FUSION_PROPERTY_IMMEDIATE=1 → 恢复 api/1a 的"写线程立即派发"（A/B 对比）。
		[[nodiscard]] inline bool PropertyImmediateDispatchEnabled() noexcept {
			static const bool enabled = [] {
				const char* env = std::getenv("FUSION_PROPERTY_IMMEDIATE");
				return env != nullptr && env[0] == '1' && env[1] == '\0';
			}();
			return enabled;
		}

		// 每个 Property 一个派发 id（取消/诊断用；0 保留）。
		inline std::atomic<std::uint64_t>& NextPropertyDispatchId() {
			static std::atomic<std::uint64_t> id{ 1 };
			return id;
		}

	} // namespace detail

	class Connection;
	class Subscription;

	// owner 生命周期令牌：作为 Connect/OnChanged 的第一个参数。
	//   LifetimeToken token;            // 通常是订阅者对象的成员
	//   auto c = widget.onClick.Connect(token, [this] { ... });
	//   ~LifetimeToken() -> Invalidate(); 之后回调不再触发。
	class LifetimeToken {
	public:
		LifetimeToken()
			: state_(std::make_shared<detail::LifetimeState>()) {
		}

		~LifetimeToken() {
			Invalidate();
		}

		LifetimeToken(const LifetimeToken&) = delete;
		LifetimeToken& operator=(const LifetimeToken&) = delete;
		LifetimeToken(LifetimeToken&&) = delete;
		LifetimeToken& operator=(LifetimeToken&&) = delete;

		// 幂等；可在任意线程调用。最坏阻塞 = 一个正在执行的回调（见文件头）。
		void Invalidate() {
			if (state_) {
				state_->Invalidate();
			}
		}

		[[nodiscard]] bool Valid() const {
			return state_ && state_->Active();
		}

		// 内部接口（Signal/Property 绑定 owner 生命周期用）：不要把 LifetimeState*
		// 泄给用户代码，用户只该传 LifetimeToken&。
		[[nodiscard]] std::shared_ptr<detail::LifetimeState> State() const {
			return state_;
		}

	private:
		std::shared_ptr<detail::LifetimeState> state_;
	};

	// 非持有句柄：析构不断开。Signal::Listen 返回它。
	class Subscription {
	public:
		Subscription() = default;
		explicit Subscription(std::shared_ptr<detail::ConnectionToken> token)
			: token_(std::move(token)) {
		}

		Subscription(Subscription&&) noexcept = default;
		Subscription& operator=(Subscription&&) noexcept = default;
		Subscription(const Subscription&) = delete;
		Subscription& operator=(const Subscription&) = delete;

		~Subscription() = default;   // 非持有：不断开。

		// 幂等；任意线程。
		void Disconnect() {
			if (token_) {
				token_->Disconnect();
			}
		}

		[[nodiscard]] bool Connected() const {
			return token_ && token_->Active();
		}

	private:
		friend class Connection;

		std::shared_ptr<detail::ConnectionToken> TakeToken() {
			return std::move(token_);
		}

		std::shared_ptr<detail::ConnectionToken> token_;
	};

	// 持有句柄：析构自动断开（仅限"武装"的 Connection，见文件头兼容说明）。
	//   · Property::OnChanged / Signal::Connect(token, cb) / Connection(Subscription&&)
	//     → 武装，析构即断开；
	//   · Signal::Connect(cb) / Signal::Listen 的旧写法 → 不武装（丢弃返回值仍订阅）。
	class Connection {
	public:
		Connection() = default;

		// 兼容旧代码（animation_backend 直接构造 token）：默认不武装，保持"句柄语义"。
		// 需要自动断开请用 Signal::Connect(token, cb) / Connection(Subscription)。
		explicit Connection(std::shared_ptr<detail::ConnectionToken> token)
			: token_(std::move(token)) {
		}

		// Subscription -> Connection：升级成持有句柄（析构自动断开）。
		Connection(Subscription&& subscription)   // NOLINT(google-explicit-constructor)
			: token_(subscription.TakeToken()), armed_(true) {
		}

		Connection(Connection&& other) noexcept
			: token_(std::move(other.token_)), armed_(other.armed_) {
			other.armed_ = false;
		}

		Connection& operator=(Connection&& other) noexcept {
			if (this != &other) {
				Disconnect();
				token_ = std::move(other.token_);
				armed_ = other.armed_;
				other.armed_ = false;
			}
			return *this;
		}

		Connection(const Connection&) = delete;
		Connection& operator=(const Connection&) = delete;

		~Connection() {
			if (armed_) {
				Disconnect();
			}
		}

		// 幂等；任意线程。
		void Disconnect() {
			if (token_) {
				token_->Disconnect();
			}
			armed_ = false;
		}

		[[nodiscard]] bool Connected() const {
			return token_ && token_->Active();
		}

	private:
		template <typename... Args>
		friend class Signal;

		// Signal::Connect(token, cb) 专用：武装（析构自动断开）。
		struct ArmedTag {};
		Connection(std::shared_ptr<detail::ConnectionToken> token, ArmedTag)
			: token_(std::move(token)), armed_(true) {
		}

		std::shared_ptr<detail::ConnectionToken> token_;
		bool armed_ = false;
	};

	// 旧名字：作用域自动断开。现在等价于"武装的 Connection"（从 Subscription 升级）。
	using ScopedConnection = Connection;

	template <typename... Args>
	class Signal {
	public:
		static constexpr std::size_t kCapacity = 32;
		using Callback = std::function<void(Args...)>;

		Signal() = default;
		Signal(const Signal&) = delete;
		Signal& operator=(const Signal&) = delete;

		~Signal() {
			DisconnectAll();
			while (owned_ != nullptr) {
				std::unique_ptr<Node> node(owned_);
				owned_ = node->nextOwned;
			}
		}

		// 旧句柄语义（兼容 `ok.OnClick(...)` 丢弃返回值）：析构不断开。
		Connection Connect(Callback callback) {
			return Connection(Claim(std::move(callback), nullptr));
		}

		// 持有句柄：析构自动断开；同时绑定 owner 生命周期。
		Connection Connect(LifetimeToken& lifetime, Callback callback) {
			return Connection(Claim(std::move(callback), lifetime.State()), Connection::ArmedTag{});
		}

		// 非持有句柄：丢弃返回值仍保持订阅（需要显式取消时调 Subscription::Disconnect）。
		Subscription Listen(Callback callback) {
			return Subscription(Claim(std::move(callback), nullptr));
		}

		Subscription Listen(LifetimeToken& lifetime, Callback callback) {
			return Subscription(Claim(std::move(callback), lifetime.State()));
		}

		// 同步派发：先对槽表做原子快照，再逐个复查令牌；回调里 Connect/Disconnect
		// 不会破坏本次遍历。回调执行时不持任何锁。
		void Emit(Args... args) {
			std::array<Node*, kCapacity> snapshot{};
			std::size_t count = 0;
			for (std::size_t index = 0; index < kCapacity; ++index) {
				if (Node* node = slots_[index].load(std::memory_order_acquire)) {
					snapshot[count++] = node;
				}
			}
			for (std::size_t index = 0; index < count; ++index) {
				Node* node = snapshot[index];
				if (node->token && node->callback) {
					detail::InvokeIfActive(*node->token, [&] { node->callback(args...); });
				}
			}
		}

		// 所有订阅一起取消（宿主析构前用）。节点本身保留到 Signal 析构（析构期间
		// 不再有派发，安全）。
		void DisconnectAll() {
			for (std::size_t index = 0; index < kCapacity; ++index) {
				if (Node* node = slots_[index].exchange(nullptr, std::memory_order_acq_rel)) {
					if (node->token) {
						node->token->Disconnect();
					}
				}
			}
		}

		[[nodiscard]] std::size_t SlotCount() const {
			std::size_t count = 0;
			for (std::size_t index = 0; index < kCapacity; ++index) {
				const Node* node = slots_[index].load(std::memory_order_acquire);
				if (node != nullptr && node->token && node->token->Active()) {
					++count;
				}
			}
			return count;
		}

		// 槽满导致 Connect/Listen 失败的累计次数（不静默）。
		[[nodiscard]] std::uint64_t RejectedCount() const {
			return rejected_.load(std::memory_order_relaxed);
		}

	private:
		struct Node {
			std::shared_ptr<detail::ConnectionToken> token;
			Callback callback;
			Node* nextOwned = nullptr;
		};

		std::shared_ptr<detail::ConnectionToken> Claim(Callback callback, std::shared_ptr<detail::LifetimeState> lifetime) {
			if (!callback) {
				return {};
			}
			auto token = std::make_shared<detail::ConnectionToken>();
			token->lifetime = std::move(lifetime);

			auto created = std::make_unique<Node>();
			created->token = token;
			created->callback = std::move(callback);
			Node* raw = created.get();
			// 节点发布前先挂到 owned 链：Signal 析构时统一回收；派发端可能刚快照到它，
			// 旧节点只读、不释放，不会 UAF。
			raw->nextOwned = owned_.load(std::memory_order_relaxed);
			while (!owned_.compare_exchange_weak(raw->nextOwned, raw,
				std::memory_order_release, std::memory_order_relaxed)) {
			}
			created.release();

			// 优先空槽；其次复用已失效（Disconnect 过）的槽。
			for (std::size_t index = 0; index < kCapacity; ++index) {
				for (int attempt = 0; attempt < 4; ++attempt) {
					Node* existing = slots_[index].load(std::memory_order_acquire);
					if (existing != nullptr && existing->token && existing->token->Active()) {
						break;   // 槽被有效订阅占用，换下一个
					}
					if (slots_[index].compare_exchange_weak(existing, raw,
						std::memory_order_acq_rel, std::memory_order_acquire)) {
						return token;
					}
				}
			}
			rejected_.fetch_add(1, std::memory_order_relaxed);
			return {};
		}

		std::array<std::atomic<Node*>, kCapacity> slots_{};
		std::atomic<Node*> owned_{ nullptr };
		std::atomic<std::uint64_t> rejected_{ 0 };
	};

} // namespace ui


// ==== 拖拽事件（原 ui/core/drag_event.hpp，R58 合并进本文件） ====

namespace ui {

	// 与 Web DragEvent/PointEvent 字段对齐。坐标单位是 DIP（客户端坐标），
	// offset 相对控件 bounds 左上角，start 是按下点，delta 相对上一次 move。
	struct DragEvent {
		// 标准字段（与 PointerEvent 同名）：position 是当前客户端坐标，
		// startPosition 是按下点，delta 是相对**上一次**派发的增量（DIP）。
		// x/y 分量保留为 clientX/… ，方便现有回调与文档公式直接使用。
		D2D1_POINT_2F position{};
		D2D1_POINT_2F startPosition{};
		D2D1_POINT_2F delta{};
		float clientX = 0.0f;
		float clientY = 0.0f;
		float offsetX = 0.0f;
		float offsetY = 0.0f;
		float startX = 0.0f;
		float startY = 0.0f;
		float deltaX = 0.0f;
		float deltaY = 0.0f;
		float totalX = 0.0f;
		float totalY = 0.0f;
		// Web MouseEvent.button：0=左键、1=中键、2=右键；
		// buttons：位掩码 1=左键、2=右键、4=中键。
		int button = 0;
		int buttons = 0;
		int pointerId = 1;
		bool ctrlKey = false;
		bool shiftKey = false;
		bool altKey = false;
		bool metaKey = false;
		// 由 Esc / 捕获丢失 / 控件销毁终止。
		bool cancelled = false;
		// 捕获是被别人抢走/目标销毁（OnDragEnd 里据此区分"用户松开"）。
		bool captureLost = false;
	};

	// 控件的拖拽契约（facade 实现；UIComponent 转发）。返回值语义：
	//   DragStart 返回 false = 取消本次拖拽（不派发 OnDrag / OnDragEnd）；
	//   DragMove 返回值当前不参与路由（保留与 Web 的 preventDefault 对齐）。
	class DragTarget {
	public:
		virtual ~DragTarget() = default;
		[[nodiscard]] virtual bool WantsDrag() const = 0;
		[[nodiscard]] virtual float DragThreshold() const = 0;
		virtual bool DragStart(const DragEvent& event) = 0;
		virtual bool DragMove(const DragEvent& event) = 0;
		virtual void DragEnd(const DragEvent& event) = 0;
	};

	// TextBlock 富文本命中结果（v2 第 8c 步）：runIndex 是 styledRanges 下标，
	// -1 = 该点不在任何 run 内；charOffset 是全文内的字符偏移。
	struct TextHitResult {
		int runIndex = -1;
		std::size_t charOffset = 0;
	};

} // namespace ui

#endif  // FUSION_UI_CORE_EVENTS_HPP
