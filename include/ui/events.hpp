#pragma once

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
//     api/1a 的默认策略同样是**写线程立即派发、不持锁**；派发钩子可注入
//     （fusion::ui::SetPropertyChangeSink），api/1b 用它替换成宿主帧尾派发。
//
// 线程契约矩阵：
//   | 操作                          | 允许线程 | 同步机制                          | 最坏阻塞        |
//   | Connect / Listen              | 任意     | 原子槽 CAS（不可变节点发布）      | 一次 CAS；满则立即失败 |
//   | Disconnect / 析构             | 任意     | 原子 store(release)               | 一次原子写      |
//   | Connected / SlotCount         | 任意     | 原子 load(acquire)                | 一次原子读      |
//   | Emit                          | 任意     | 原子快照 + 每回调复查令牌         | 0（不持锁）     |
//   | LifetimeToken::Invalidate     | owner 线程 | active=false + 等 inFlight 归零 | 一个正在跑的回调 |
//   | Property 写（无订阅）          | 任意     | 一次 relaxed 原子 load            | 一次原子读      |
//   | Property 写（有订阅）          | 任意     | 上述 + 每订阅一次无锁回调调用      | 一个用户回调    |
//
// 已知技术债（写清楚，不假装没有）：
//   · Signal/Property 对象本身的销毁不能与其它线程的 Emit/写并发（对象生命周期契约）。
//   · 已经派发进 Emit 的回调可能跑完（Disconnect 只保证"之后不再进"）。
//   · Signal 析构后，外部残留的 Connection::Connected() 仍可能读到 token active=true
//     （token 不是 Signal 的弱引用）；Signal 析构前请先 DisconnectAll()/析构全部 Connection。

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <thread>
#include <type_traits>
#include <utility>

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

		// ---- 帧尾回调队列（api/1b）----
		// api/1a 的默认派发是"写线程立即派发"（见 fusion::ui::Property 的派发钩子）。
		// api/1b 会把钩子接到宿主帧尾队列：那次改动只动 ui_component.hpp 的钩子接线与
		// app/host 的帧尾调用点，Connection/Property 的对外签名不变。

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