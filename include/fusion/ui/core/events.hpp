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


namespace fusion::ui {

	// ------------------------------------------------------------------
	//  R62：派发原语已全部搬进 deps/utils/property.hpp（模块 utils.property）。
	//  这里只保留 using 别名，不改调用点拼写（禁止出现第二份定义）。
	// ------------------------------------------------------------------
	namespace facade {

		using common::ChangedSlotHeapAllocationCount;
		using common::ConnectionToken;
		using common::CurrentPropertyDispatchQueue;
		using common::DefaultPropertyDispatchQueue;
		using common::DrainDefaultPropertyDispatchQueue;
		using common::GlobalDefaultPropertyQueue;
		using common::InvokeIfActive;
		using common::InvokeIfAlive;
		using common::LifetimeCallbackScope;
		using common::LifetimeState;
		using common::NextPropertyDispatchId;
		using common::NoteChangedSlotHeapAllocation;
		using common::PropertyChangeQueue;
		using common::PropertyDispatchItem;
		using common::PropertyDispatchScope;
		using common::PropertyHost;
		using common::PropertyImmediateDispatchEnabled;
		using common::SetDefaultPropertyDispatchQueue;
		using common::t_currentLifetime;
		using common::t_currentPropertyQueue;

		using common::DefaultEqual;
		using common::PropertyCallback;
		using common::PropertyCallbackToken;
		using common::detail::PropertyAccess;

		// 批量提交的进程级状态（app.hpp 直接读它们）。
		using common::g_propertyBatchDepth;
		using common::g_propertyBatchPending;
		using common::g_propertyBatchRequestFrame;
		using common::g_propertyCommitActive;

	}  // namespace detail

	// R62：全仓唯一的 Property（值 + 视图两个模板都在 deps/utils/property.hpp）。
	using common::Property;

	using common::Connection;
	using common::LifetimeToken;
	using common::ScopedConnection;
	using common::Subscription;

	// 旧拼写兼容：ui::property::all(...)
	namespace property = common::property;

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
					facade::InvokeIfActive(*node->token, [&] { node->callback(args...); });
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
			std::shared_ptr<facade::ConnectionToken> token;
			Callback callback;
			Node* nextOwned = nullptr;
		};

		std::shared_ptr<facade::ConnectionToken> Claim(Callback callback, std::shared_ptr<facade::LifetimeState> lifetime) {
			if (!callback) {
				return {};
			}
			auto token = std::make_shared<facade::ConnectionToken>();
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

} // namespace fusion::ui


// ==== 拖拽事件（原 ui/core/drag_event.hpp，R58 合并进本文件） ====

namespace fusion::ui {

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

} // namespace fusion::ui

#endif  // FUSION_UI_CORE_EVENTS_HPP
