#pragma once

// 事件：ui::Signal<Args...> + ui::Connection。
//
// 语义（与 docs/API_DESIGN.md §5 对齐，接口按终稿定下来）：
//   · 回调默认在**触发线程**执行：Click 在输入线程、TextChanged 在 TSF 线程；
//     执行前不持任何 GUI 锁（本步的实现只有一份 std::function 列表，单线程语义）。
//   · Signal 本身不做线程同步——第 5 步会把它换成无锁订阅表；对外接口不变。
//   · Connection 是"取消订阅"的句柄：显式 Disconnect() 后该回调不再执行。
//     **析构不会自动取消**：docs/API_DESIGN.md §1 的示例
//     `ok.OnClick([&]{ ... });` 丢弃返回值，回调仍必须生效。
//   · ScopedConnection 是 RAII 版：析构自动 Disconnect()；需要"作用域内才订阅"
//     时用它（`ui::ScopedConnection sub = widget.OnClick(...);`）。
//   · Disconnect() 可以在任意线程调用；本步用原子标志保证"已经进入 Emit
//     的回调不会被撕掉"（回调仍可能执行完），第 5 步换成无锁订阅表后语义不变。

#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace ui {

	namespace detail {

		// Signal 与 Connection 共享的取消标志。用 shared_ptr 持有（不是
		// atomic<shared_ptr>）：这里是订阅表，不在属性路径上；每个 Signal 的槽
		// 与外部 Connection 各持一份，最后一份释放时统一回收。
		struct ConnectionToken {
			std::atomic<bool> active{ true };
		};

	} // namespace detail

	class Connection {
	public:
		Connection() = default;
		explicit Connection(std::shared_ptr<detail::ConnectionToken> token)
			: token_(std::move(token)) {
		}

		Connection(Connection&&) noexcept = default;
		Connection& operator=(Connection&&) noexcept = default;
		Connection(const Connection&) = delete;
		Connection& operator=(const Connection&) = delete;

		~Connection() = default;  // 不自动取消，理由见文件头。

		// 取消订阅：幂等，任意线程可调用。
		void Disconnect() {
			if (token_) {
				token_->active.store(false, std::memory_order_release);
			}
		}

		[[nodiscard]] bool Connected() const {
			return token_ && token_->active.load(std::memory_order_acquire);
		}

	private:
		std::shared_ptr<detail::ConnectionToken> token_;
	};

	// RAII 版订阅：析构时自动 Disconnect()。
	// 与 Connection 的分工（docs/API_DESIGN.md §5）：
	//   · Connection       = 句柄语义：析构**不**断开，丢弃返回值仍保持订阅；
	//   · ScopedConnection = 作用域语义：离开作用域自动断开，适合"本对象活着才订阅"。
	// 从 Connection 构造：`ui::ScopedConnection sub = button.OnClick(...);`
	class ScopedConnection {
	public:
		ScopedConnection() = default;
		explicit ScopedConnection(Connection connection)
			: connection_(std::move(connection)) {
		}

		~ScopedConnection() {
			connection_.Disconnect();
		}

		ScopedConnection(ScopedConnection&&) noexcept = default;
		ScopedConnection& operator=(ScopedConnection&& other) noexcept {
			if (this != &other) {
				connection_.Disconnect();
				connection_ = std::move(other.connection_);
			}
			return *this;
		}

		ScopedConnection(const ScopedConnection&) = delete;
		ScopedConnection& operator=(const ScopedConnection&) = delete;

		void Disconnect() {
			connection_.Disconnect();
		}

		[[nodiscard]] bool Connected() const {
			return connection_.Connected();
		}

	private:
		Connection connection_;
	};

	template <typename... Args>
	class Signal {
	public:
		using Callback = std::function<void(Args...)>;

		Connection Connect(Callback callback) {
			if (!callback) {
				return {};
			}
			auto token = std::make_shared<detail::ConnectionToken>();
			slots_.push_back(Slot{ token, std::move(callback) });
			return Connection(std::move(token));
		}

		// 同步派发。遍历的是槽表拷贝：回调里 Connect/Disconnect 不会破坏本次遍历。
		// 回调执行时不持任何锁（本步根本没有锁）。
		void Emit(Args... args) {
			const std::vector<Slot> snapshot = slots_;
			for (const Slot& slot : snapshot) {
				if (slot.token && slot.token->active.load(std::memory_order_acquire) && slot.callback) {
					slot.callback(args...);
				}
			}
		}

		// 所有订阅一起取消（Signal 析构/宿主销毁前用）。
		void DisconnectAll() {
			for (Slot& slot : slots_) {
				if (slot.token) {
					slot.token->active.store(false, std::memory_order_release);
				}
			}
			slots_.clear();
		}

		[[nodiscard]] std::size_t SlotCount() const {
			return slots_.size();
		}

	private:
		struct Slot {
			std::shared_ptr<detail::ConnectionToken> token;
			Callback callback;
		};

		std::vector<Slot> slots_;
	};

} // namespace ui