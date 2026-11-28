// ============================================================================
//  utils.console —— 异步、带格式化的统一控制台输出
//
//  规则：
//    * 源码中一切“打印消息”必须走 utils::console，它自带 std::format 格式化，
//      并通过后台打印 / 落盘 / 回放三条线程异步完成，不拖慢计算。
//    * 所有 set_xxx / get_xxx 配置项一律由 common::Property 统一管理：
//          utils::log().prefix          = "[bot] ";
//          utils::log().cout_color      = "";
//          utils::log().source_location = true;
//          utils::log().memory_budget   = utils::usage<utils::mb>(64);
//    * 本文件是模块接口单元，文件名保持 .hpp；不出现散落的 std 头文件。
//    * 导出面只包含外部真正使用的名字：
//          console(...) / log() / log_future / log_format / async_print /
//          usage / unit / AsStream / mpmc_queue / mpmc_stats
//      注意：AsStream 的 std::formatter 特化按语言规则不能 export（MSVC C7760），
//      它留在模块净区；import 方 std::format 实例化时仍能匹配到该特化。
//      其余实现（last_puller、sync_state_ptr、LogRecord、log_awaiter、
//      promise_awaiter、queue_detail、pop_chunk/pop_all、wrap/vformat_to 等）
//      全部留在模块内部，不导出，import 方不可见。
// ============================================================================
export module utils.console;

export import std;
import utils.property;

// ---------------------------------------------------------------------------
//  16 字节双字 CAS 的 MSVC 通道
//
//  MSVC STL 的 std::atomic<16 字节结构> 由内部自旋锁实现
//  （sizeof == 32、is_always_lock_free == false），拿不到单指令双字 CAS。
//  这里在全局命名空间直接绑定编译器内建指令，并用 #pragma intrinsic 强制它
//  内联为单条 lock cmpxchg16b（/Od 与 /O2 均用 dumpbin 确认过指令确实发射）。
//  只声明原型、不引入任何头文件；该声明不导出给模块使用者。
// ---------------------------------------------------------------------------
#if defined(_MSC_VER) && defined(_M_X64)
extern "C" unsigned char _InterlockedCompareExchange128(
	volatile long long* destination, long long exchange_high,
	long long exchange_low, long long* comparand_result);
#pragma intrinsic(_InterlockedCompareExchange128)
#endif

// ---------------------------------------------------------------------------
//  编译期可选项：非控制台流（文件 / 字符串流）是否过滤 ANSI 转义码。
//  默认 1 = 过滤：写进文件的 \033[0K、\033[93m 这类序列是阅读噪音。
//  想保留（例如输出到支持 ANSI 的终端转发文件）时，在构建系统里定义
//      UTILS_CONSOLE_STRIP_ANSI_FOR_FILE=0
// ---------------------------------------------------------------------------
#ifndef UTILS_CONSOLE_STRIP_ANSI_FOR_FILE
#define UTILS_CONSOLE_STRIP_ANSI_FOR_FILE 1
#endif

// ===========================================================================
//  模块内部实现：以下名字均不导出（import 方不可见）。
//  对外 API 只有显式标注 export 的少数声明。
// ===========================================================================
namespace utils {

	// 文件流是否过滤 ANSI 转义码（编译期常量，默认 true）。
	inline constexpr bool strip_ansi_for_file_stream =
		(UTILS_CONSOLE_STRIP_ANSI_FOR_FILE != 0);

	template <std::size_t N, typename T>
	constexpr T scale(T v) {
		if constexpr (N == 0) return v;
		else return scale<N - 1>(v * static_cast<T>(1024));
	}

	export enum class unit { b, kb, mb, gb };
	export using enum unit;

	export template <unit U, typename T>
		requires std::is_arithmetic_v<T>
	constexpr std::uint64_t usage(T v) {
		if constexpr (std::is_floating_point_v<T>) {
			return static_cast<std::uint64_t>(
				scale<static_cast<std::size_t>(U)>(static_cast<long double>(v))
				);
		}
		else {
			return static_cast<std::uint64_t>(
				scale<static_cast<std::size_t>(U)>(static_cast<unsigned long long>(v))
				);
		}
	}

	inline std::string timestamp_prefix() {
		auto now = std::chrono::system_clock::now();
		auto ms = std::chrono::time_point_cast<std::chrono::milliseconds>(now);
		std::chrono::zoned_time zt{ std::chrono::current_zone(), ms };
		return std::format("[{:%Y-%m-%d %H:%M:%S}] ", zt);
	}

	class last_puller : public std::enable_shared_from_this<last_puller> {
	public:
		using StopFunc = std::function<bool()>;
		using WorkFunc = std::function<void(const StopFunc&)>;
		using PullFunc = std::function<void()>;

		static std::shared_ptr<last_puller> create(
			std::vector<WorkFunc> workers,
			PullFunc puller = nullptr
		) {
			auto p = std::shared_ptr<last_puller>(
				new last_puller(static_cast<std::ptrdiff_t>(workers.size()))
			);
			p->start(std::move(workers), std::move(puller));
			return p;
		}

		void request_stop() {
			bool expected = false;
			if (stop_.compare_exchange_strong(
				expected, true, std::memory_order_acq_rel
			)) {
				for (auto& t : threads_) {
					if (t.joinable()) t.detach();
				}
			}
		}

		~last_puller() { request_stop(); }
		bool is_stop_requested() const noexcept { return stop_.load(std::memory_order_acquire); }
		void wait_for_exit() noexcept { exit_latch_.wait(); }

	private:
		explicit last_puller(std::ptrdiff_t thread_count) : exit_latch_(thread_count) {}

		struct exit_guard {
			last_puller* self;
			~exit_guard() noexcept {
				if (self->running_count_.fetch_sub(1, std::memory_order_acq_rel) == 1
					&& self->puller_) {
					try {
						self->puller_();
					}
					catch (...) {
						// 吞掉扫尾异常，防止 terminate 崩溃
					}
				}
				self->exit_latch_.count_down();
			}
		};

		void start(std::vector<WorkFunc> workers, PullFunc puller) {
			running_count_.store(
				static_cast<int>(workers.size()),
				std::memory_order_release
			);
			puller_ = std::move(puller);
			auto self = shared_from_this();

			for (auto& w : workers) {
				threads_.emplace_back([self, w = std::move(w)]() {
					exit_guard guard{ self.get() };
					StopFunc stop = [self]() { return self->is_stop_requested(); };
					w(stop);
					});
			}
		}

		std::latch exit_latch_;
		std::atomic<bool> stop_{ false };
		std::atomic<int> running_count_{ 0 };
		std::vector<std::thread> threads_;
		PullFunc puller_;
	};

	// =================================================================
	// 侵入式无锁状态复用节点
	// =================================================================
	struct log_sync_state {
		std::atomic<void*> coro_handle{ nullptr };       // 已发布：可安全 resume
		std::atomic<void*> pending_handle{ nullptr };    // await_suspend 记录，待包装层发布
		std::atomic<bool> suspended{ false };            // 协程确实已挂起
		std::atomic<bool> printed{ false }, caller_waiting{ false };
		std::size_t coro_frame_size = 0;
		std::atomic<int> ref_count{ 0 };
		log_sync_state* next = nullptr;
	};

	// =================================================================
	// 侵入式智能指针：对象池与生命周期管理完全隐藏在类内部
	// =================================================================
	class sync_state_ptr {
	private:
		class sync_state_pool {
		private:
			// 带标签的头指针：8 字节指针 + 8 字节标签，16 字节 CAS。
			// 只有标签会随每次 push/pop 递增，从而消除 Treiber 栈的 ABA。
			struct alignas(16) tagged_head {
				log_sync_state* ptr{ nullptr };
				std::uint64_t tag{ 0 };
			};
			static_assert(sizeof(tagged_head) == 2 * sizeof(void*));
			static_assert(alignof(tagged_head) == 16);
			static_assert(std::is_trivially_copyable_v<tagged_head>);

#if defined(_MSC_VER) && defined(_M_X64)
			class head_atomic {
			public:
				[[nodiscard]] tagged_head load() const noexcept {
					long long comparand[2]{ 0, 0 };
					(void)::_InterlockedCompareExchange128(
						reinterpret_cast<volatile long long*>(
							const_cast<tagged_head*>(&value_)),
						0, 0, comparand);
					tagged_head snapshot{};
					std::memcpy(&snapshot, comparand, sizeof(snapshot));
					return snapshot;
				}

				bool compare_exchange_strong(tagged_head& expected, tagged_head desired) noexcept {
					long long comparand[2]{};
					long long exchange[2]{};
					std::memcpy(comparand, &expected, sizeof(comparand));
					std::memcpy(exchange, &desired, sizeof(exchange));
					const unsigned char exchanged = ::_InterlockedCompareExchange128(
						reinterpret_cast<volatile long long*>(&value_),
						exchange[1], exchange[0], comparand);
					if (exchanged != 0) return true;
					std::memcpy(&expected, comparand, sizeof(comparand));
					return false;
				}

			private:
				alignas(16) mutable tagged_head value_{};
			};
#else
			class head_atomic {
			public:
				[[nodiscard]] tagged_head load() const noexcept {
					return value_.load(std::memory_order_acquire);
				}

				bool compare_exchange_strong(tagged_head& expected, tagged_head desired) noexcept {
					return value_.compare_exchange_strong(
						expected, desired,
						std::memory_order_acq_rel, std::memory_order_acquire);
				}

			private:
				std::atomic<tagged_head> value_{};
			};
#endif

			head_atomic head_{};

		public:
			sync_state_pool() = default;
			~sync_state_pool() {
				tagged_head current = head_.load();
				while (current.ptr) {
					log_sync_state* next = current.ptr->next;
					delete current.ptr;
					current.ptr = next;
				}
			}

			sync_state_pool(const sync_state_pool&) = delete;
			sync_state_pool& operator=(const sync_state_pool&) = delete;

			log_sync_state* acquire() {
				tagged_head old = head_.load();
				for (;;) {
					if (old.ptr == nullptr) {
						auto* p = new log_sync_state();
						p->ref_count.store(1, std::memory_order_relaxed);
						return p;
					}
					tagged_head desired{ old.ptr->next, old.tag + 1 };
					if (head_.compare_exchange_strong(old, desired)) {
						log_sync_state* p = old.ptr;
						p->printed.store(false, std::memory_order_relaxed);
						p->caller_waiting.store(false, std::memory_order_relaxed);
						p->coro_handle.store(nullptr, std::memory_order_relaxed);
						p->pending_handle.store(nullptr, std::memory_order_relaxed);
						p->suspended.store(false, std::memory_order_relaxed);
						p->ref_count.store(1, std::memory_order_relaxed);
						p->next = nullptr;
						return p;
					}
				}
			}

			void release(log_sync_state* p) {
				tagged_head old = head_.load();
				for (;;) {
					p->next = old.ptr;
					tagged_head desired{ p, old.tag + 1 };
					if (head_.compare_exchange_strong(old, desired)) return;
				}
			}
		};

		static sync_state_pool& pool() {
			static sync_state_pool instance;
			return instance;
		}

		struct adopt_t {};
		explicit sync_state_ptr(log_sync_state* p, adopt_t) : m_ptr(p) {}

		log_sync_state* m_ptr = nullptr;

	public:
		sync_state_ptr() = default;
		explicit sync_state_ptr(log_sync_state* p) : m_ptr(p) {
			if (m_ptr) m_ptr->ref_count.fetch_add(1, std::memory_order_relaxed);
		}
		~sync_state_ptr() { reset(); }

		sync_state_ptr(const sync_state_ptr& other) : m_ptr(other.m_ptr) {
			if (m_ptr) m_ptr->ref_count.fetch_add(1, std::memory_order_relaxed);
		}

		sync_state_ptr(sync_state_ptr&& other) noexcept : m_ptr(other.m_ptr) {
			other.m_ptr = nullptr;
		}

		sync_state_ptr& operator=(const sync_state_ptr& other) {
			if (this != &other) {
				reset();
				m_ptr = other.m_ptr;
				if (m_ptr) m_ptr->ref_count.fetch_add(1, std::memory_order_relaxed);
			}
			return *this;
		}

		sync_state_ptr& operator=(sync_state_ptr&& other) noexcept {
			if (this != &other) {
				reset();
				m_ptr = other.m_ptr;
				other.m_ptr = nullptr;
			}
			return *this;
		}

		static sync_state_ptr acquire() {
			return sync_state_ptr(pool().acquire(), adopt_t{});
		}

		log_sync_state* get() const noexcept { return m_ptr; }
		log_sync_state& operator*() const noexcept { return *m_ptr; }
		log_sync_state* operator->() const noexcept { return m_ptr; }
		explicit operator bool() const noexcept { return m_ptr != nullptr; }

		void reset() {
			if (m_ptr) {
				if (m_ptr->ref_count.fetch_sub(1, std::memory_order_acq_rel) == 1) {
					pool().release(m_ptr);
				}
				m_ptr = nullptr;
			}
		}

		int use_count() const noexcept {
			return m_ptr ? m_ptr->ref_count.load(std::memory_order_acquire) : 0;
		}
	};

	// =================================================================
	// 物理实体定义：置于 mpmc_queue 之前，保障完整类型特征
	// =================================================================
	struct LogLocation {
		std::string file_name, function_name;
		std::uint32_t line = 0, column = 0;
	};

	struct LogRecord {
		std::uint64_t seq = 0;
		std::ostream* os = nullptr;
		LogLocation loc;
		std::string prefix, message;
		sync_state_ptr sync;
		std::size_t allocated_bytes = 0;
	};

	class lock_free_pid {
	private:
		std::atomic<std::int64_t> m_integral{ 0 }, m_last_error{ 0 }, m_last_time_us{ 0 };
		static constexpr double Kp = 32000.0, Ki = 1800.0, Kd = 6000.0, MAX_INTEGRAL = 10.0, MIN_INTEGRAL = -10.0;

	public:
		lock_free_pid() = default;

		std::int64_t update(std::int64_t current_bytes, std::int64_t target_bytes) {
			if (current_bytes <= target_bytes || target_bytes <= 0) {
				m_integral.store(
					static_cast<std::int64_t>(m_integral.load(std::memory_order_relaxed) * 0.90),
					std::memory_order_relaxed
				);
				m_last_error.store(0, std::memory_order_relaxed);
				return 0;
			}

			auto now_us = std::chrono::duration_cast<std::chrono::microseconds>(
				std::chrono::steady_clock::now().time_since_epoch()
			).count();
			std::int64_t last_time = m_last_time_us.exchange(now_us, std::memory_order_acq_rel);
			if (last_time == 0) return 0;

			double dt = static_cast<double>(now_us - last_time) / 1000000.0,
				error = static_cast<double>(current_bytes - target_bytes) / static_cast<double>(target_bytes);
			if (dt < 0.001) {
				double output_us = Kp * error;
				return static_cast<std::int64_t>(std::clamp(output_us, 0.0, 100000.0));
			}

			double p_out = Kp * error,
				old_integral = static_cast<double>(m_integral.load(std::memory_order_relaxed)) / 1000.0,
				new_integral = std::clamp(old_integral + error * dt, MIN_INTEGRAL, MAX_INTEGRAL);
			m_integral.store(static_cast<std::int64_t>(new_integral * 1000.0), std::memory_order_relaxed);

			double i_out = Ki * new_integral,
				old_error = static_cast<double>(
					m_last_error.exchange(
						static_cast<std::int64_t>(error * 1000.0),
						std::memory_order_acq_rel
					)
					) / 1000.0,
				derivative = (error - old_error) / dt,
				d_out = Kd * derivative,
				output_us = p_out + i_out + d_out;

			return static_cast<std::int64_t>(std::clamp(output_us, 0.0, 100000.0));
		}
	};

	// =================================================================
	//  utils::mpmc_queue —— 真无锁 MPMC 队列（内嵌实现，无独立队列文件）
	//
	//  基线：Williams《C++ 并发编程实战（第2版）》第 7 章 + 7 处修复：
	//    F1 counted_node_ptr 16 字节且 16 字节对齐（padding 必须在 ptr 之前）
	//    F2 head/tail 初始 external_count = 1
	//    F3 pop 空队列分支必须 release_ref()
	//    F4 / F5 节点构造函数与析构函数（含最后的占位节点）
	//    F6 ABA：EMPTY → WRITING → FILLED → CONSUMED 槽位状态机
	//    F7 计数回收协议用 seq_cst 建立 happens-before 链
	//
	//  对外能力：
	//    * push(U&&)：完美转发，元素在节点内就地构造，不产生临时 T；
	//    * pop()：std::unique_ptr<T>；push 认领槽位但未发布时返回 nullptr（假空）；
	//    * size() / empty()：近似规模，仅供水位线与动态批大小作启发式调节；
	//    * 批量取用由非成员 pop_chunk(queue, ...) / pop_all(queue, ...) 提供；
	//    * 节点回收统计与 push 注入点，供 aver::verify 测试使用。
	//
	//  MSVC x64 的 16 字节 CAS 不走 std::atomic，而是 #pragma intrinsic 强制的
	//  单条 lock cmpxchg16b；其它工具链仍用 std::atomic<counted_node_ptr>。
	// =================================================================
	namespace queue_detail {
		inline std::atomic<long> g_live_nodes{ 0 };
		inline std::atomic<long> g_created_nodes{ 0 };

		using push_hook = void (*)();
		// 仅在 push 读完 tail 之后插入，用于确定性复现 ABA；正常运行为 nullptr
		inline std::atomic<push_hook> g_push_hook{ nullptr };

		// 仅用于 TSan 实验：保留所有节点，排除“分配器地址复用”造成的报告噪声
#if defined(MPMC_KEEP_NODES)
		inline constexpr bool keep_nodes = true;
#else
		inline constexpr bool keep_nodes = false;
#endif

	}

	// 节点生命周期诊断（全局计数，验证用）
	export struct mpmc_stats {
		// 本平台是否走 MSVC 的 lock cmpxchg16b 内建指令通道
#if defined(_MSC_VER) && defined(_M_X64)
		static constexpr bool uses_cmpxchg16b_intrinsic = true;
#else
		static constexpr bool uses_cmpxchg16b_intrinsic = false;
#endif

		[[nodiscard]] static long live_nodes() noexcept {
			return queue_detail::g_live_nodes.load(std::memory_order_relaxed);
		}
		[[nodiscard]] static long created_nodes() noexcept {
			return queue_detail::g_created_nodes.load(std::memory_order_relaxed);
		}
	};

	// 在 push 读完 tail 之后插入一个回调（复现工具用）
	inline void mpmc_set_push_hook(queue_detail::push_hook fn) noexcept {
		queue_detail::g_push_hook.store(fn, std::memory_order_relaxed);
	}

	export template <typename T>
	class mpmc_queue {
	private:
		struct node;

		// F1：16 字节 + 16 字节对齐，才是真正的双字 CAS。
		// padding 必须夹在 int 和 ptr 之间；放最后会变成尾部填充，sizeof 变 24。
		struct alignas(16) counted_node_ptr {
			int external_count{ 0 };
			std::uint8_t padding[sizeof(void*) - sizeof(int)]{};
			node* ptr{ nullptr };
		};
		static_assert(sizeof(counted_node_ptr) == 2 * sizeof(void*));
		static_assert(alignof(counted_node_ptr) == 16);
		static_assert(std::is_trivially_copyable_v<counted_node_ptr>);

#if defined(_MSC_VER) && defined(_M_X64)
		// 事实校验：MSVC STL 的 16 字节 std::atomic 必须是自旋锁实现
		// （is_always_lock_free == false）。若哪天它变成 lock-free，
		// 这条断言会失败，提示可以删掉下面的内建指令分支。
		static_assert(!std::atomic<counted_node_ptr>::is_always_lock_free,
			"MSVC std::atomic<16B> 预期非 lock-free");

		// 16 字节原子节点指针：每次 load / CAS 都是单条 lock cmpxchg16b。
		class counted_node_ptr_atomic {
		public:
			static constexpr bool is_always_lock_free = true;

			[[nodiscard]] counted_node_ptr load(
				std::memory_order order = std::memory_order_seq_cst) const noexcept {
				(void)order;  // cmpxchg16b 自带全屏障，比任何单次 load 都强
				long long comparand[2]{ 0, 0 };
				// 当前值非 0 时把当前值写进 comparand；恰为 0 时把 0 写回
				// （内容不变）。两条路径都不改变内存内容，等价于一次原子读。
				(void)::_InterlockedCompareExchange128(
					reinterpret_cast<volatile long long*>(
						const_cast<counted_node_ptr*>(&value_)),
					0, 0, comparand);
				counted_node_ptr snapshot{};
				std::memcpy(&snapshot, comparand, sizeof(snapshot));
				return snapshot;
			}

			void store(counted_node_ptr desired,
				std::memory_order order = std::memory_order_seq_cst) noexcept {
				(void)order;
				counted_node_ptr expected = load(std::memory_order_relaxed);
				while (!compare_exchange_weak(expected, desired)) {
				}
			}

			bool compare_exchange_strong(
				counted_node_ptr& expected, counted_node_ptr desired,
				std::memory_order success = std::memory_order_seq_cst,
				std::memory_order failure = std::memory_order_seq_cst) noexcept {
				(void)success;
				(void)failure;
				long long comparand[2]{};
				long long exchange[2]{};
				std::memcpy(comparand, &expected, sizeof(comparand));
				std::memcpy(exchange, &desired, sizeof(exchange));
				const unsigned char exchanged = ::_InterlockedCompareExchange128(
					reinterpret_cast<volatile long long*>(&value_),
					exchange[1], exchange[0], comparand);
				if (exchanged != 0) return true;
				std::memcpy(&expected, comparand, sizeof(comparand));
				return false;
			}

			bool compare_exchange_weak(
				counted_node_ptr& expected, counted_node_ptr desired,
				std::memory_order success = std::memory_order_seq_cst,
				std::memory_order failure = std::memory_order_seq_cst) noexcept {
				return compare_exchange_strong(expected, desired, success, failure);
			}

		private:
			alignas(16) mutable counted_node_ptr value_{};
		};
#else
		class counted_node_ptr_atomic {
		public:
			static constexpr bool is_always_lock_free =
				std::atomic<counted_node_ptr>::is_always_lock_free;

			[[nodiscard]] counted_node_ptr load(
				std::memory_order order = std::memory_order_seq_cst) const noexcept {
				return value_.load(order);
			}

			void store(counted_node_ptr desired,
				std::memory_order order = std::memory_order_seq_cst) noexcept {
				value_.store(desired, order);
			}

			bool compare_exchange_strong(
				counted_node_ptr& expected, counted_node_ptr desired,
				std::memory_order success = std::memory_order_seq_cst,
				std::memory_order failure = std::memory_order_seq_cst) noexcept {
				return value_.compare_exchange_strong(expected, desired, success, failure);
			}

			bool compare_exchange_weak(
				counted_node_ptr& expected, counted_node_ptr desired,
				std::memory_order success = std::memory_order_seq_cst,
				std::memory_order failure = std::memory_order_seq_cst) noexcept {
				return value_.compare_exchange_weak(expected, desired, success, failure);
			}

		private:
			std::atomic<counted_node_ptr> value_{};
		};
#endif

		struct node_counter {
			unsigned internal_count : 30 { 0 };
			unsigned external_counters : 2 { 0 };
		};

		enum class slot_state : std::uint8_t {
			empty,     // 空槽，可被 push 认领
			writing,   // 已被 push 认领，数据尚未发布
			filled,    // 数据已发布，可被 pop 取走
			consumed   // 已被 pop 取走
		};

		struct node {
			std::atomic<T*> data{ nullptr };
			std::atomic<node_counter> count{ node_counter{0, 2} };
			counted_node_ptr_atomic next;
			std::atomic<slot_state> state{ slot_state::empty };  // F6

			// F4：书里改了结构体却漏了构造函数
			node() noexcept {
				queue_detail::g_live_nodes.fetch_add(1, std::memory_order_relaxed);
				queue_detail::g_created_nodes.fetch_add(1, std::memory_order_relaxed);
			}
			node(const node&) = delete;
			node& operator=(const node&) = delete;

			~node() {
				queue_detail::g_live_nodes.fetch_sub(1, std::memory_order_relaxed);
			}

			void release_ref() noexcept {
				node_counter old_counter = count.load(std::memory_order_relaxed);
				node_counter new_counter;
				do {
					new_counter = old_counter;
					--new_counter.internal_count;
				} while (!count.compare_exchange_strong(old_counter, new_counter,
					std::memory_order_seq_cst,
					std::memory_order_seq_cst));  // F7
				if (!new_counter.internal_count && !new_counter.external_counters) {
					if constexpr (!queue_detail::keep_nodes) delete this;
				}
			}
		};

		static void increase_external_count(counted_node_ptr_atomic& counter,
			counted_node_ptr& old_counter) noexcept {
			counted_node_ptr new_counter;
			do {
				new_counter = old_counter;
				++new_counter.external_count;
			} while (!counter.compare_exchange_strong(old_counter, new_counter,
				std::memory_order_seq_cst,
				std::memory_order_seq_cst));  // F7
			old_counter.external_count = new_counter.external_count;
		}

		// 某个“位置”不再引用该节点：结算该位置上的线程引用，并减少持有者计数
		static void free_external_counter(counted_node_ptr& old_node_ptr) noexcept {
			node* const ptr = old_node_ptr.ptr;
			int const count_increase = old_node_ptr.external_count - 2;
			node_counter old_counter = ptr->count.load(std::memory_order_relaxed);
			node_counter new_counter;
			do {
				new_counter = old_counter;
				--new_counter.external_counters;
				new_counter.internal_count += count_increase;
			} while (!ptr->count.compare_exchange_strong(old_counter, new_counter,
				std::memory_order_seq_cst,
				std::memory_order_seq_cst));  // F7
			if (!new_counter.internal_count && !new_counter.external_counters) {
				if constexpr (!queue_detail::keep_nodes) delete ptr;
			}
		}

		void set_new_tail(counted_node_ptr& old_tail,
			counted_node_ptr const& new_tail) noexcept {
			node* const current_tail_ptr = old_tail.ptr;
			while (!tail.compare_exchange_weak(old_tail, new_tail) &&
				old_tail.ptr == current_tail_ptr) {
			}
			if (old_tail.ptr == current_tail_ptr) {
				free_external_counter(old_tail);
			}
			else {
				current_tail_ptr->release_ref();
			}
		}

		counted_node_ptr_atomic head;
		counted_node_ptr_atomic tail;
		// 近似规模：入队发布后 +1、出队成功后 -1；只用于启发式调节
		std::atomic<std::int64_t> m_size{ 0 };

	public:
		mpmc_queue() {
			// F2：位置自身算 1 个引用，初值必须是 1
			counted_node_ptr p{ .external_count = 1, .padding = {}, .ptr = new node };
			head.store(p, std::memory_order_relaxed);
			tail.store(p, std::memory_order_relaxed);
		}

		mpmc_queue(const mpmc_queue&) = delete;
		mpmc_queue& operator=(const mpmc_queue&) = delete;

		// F5
		~mpmc_queue() {
			while (pop()) {
			}
			if constexpr (!queue_detail::keep_nodes) {
				delete head.load(std::memory_order_relaxed).ptr;
			}
		}

		// 完美转发：元素直接在节点的 unique_ptr 里构造，不产生临时 T。
		template <typename U>
			requires std::constructible_from<T, U&&>
		void push(U&& value) {
			std::unique_ptr<T> new_data = std::make_unique<T>(std::forward<U>(value));
			counted_node_ptr new_next{ .external_count = 1, .padding = {}, .ptr = new node };

			counted_node_ptr old_tail = tail.load(std::memory_order_relaxed);
			for (;;) {
				increase_external_count(tail, old_tail);
				if (auto hook = queue_detail::g_push_hook.load(std::memory_order_relaxed)) {
					hook();  // 复现 ABA 用的注入点
				}
				node* const ptr = old_tail.ptr;

				// F6：抢槽位，而不是抢 data 指针
				slot_state expected = slot_state::empty;
				if (ptr->state.compare_exchange_strong(expected, slot_state::writing,
					std::memory_order_acquire,
					std::memory_order_relaxed)) {
					ptr->data.store(new_data.get(), std::memory_order_relaxed);
					ptr->state.store(slot_state::filled, std::memory_order_release);  // 发布
					m_size.fetch_add(1, std::memory_order_relaxed);

					counted_node_ptr old_next{};
					if (!ptr->next.compare_exchange_strong(old_next, new_next)) {
						delete new_next.ptr;  // 别人已代为链接
						new_next = old_next;
					}
					set_new_tail(old_tail, new_next);
					new_data.release();
					return;
				}

				// 没抢到：协助链 next、推进 tail
				counted_node_ptr old_next{};
				if (ptr->next.compare_exchange_strong(old_next, new_next)) {
					old_next = new_next;
					new_next.ptr = new node;
				}
				set_new_tail(old_tail, old_next);
			}
		}

		[[nodiscard]] std::unique_ptr<T> pop() {
			counted_node_ptr old_head = head.load(std::memory_order_relaxed);
			for (;;) {
				increase_external_count(head, old_head);
				node* const ptr = old_head.ptr;

				if (ptr == tail.load(std::memory_order_acquire).ptr) {
					ptr->release_ref();  // F3：原书漏写
					return nullptr;
				}

				// 数据还没发布（push 认领后被换出）：不能出队
				if (ptr->state.load(std::memory_order_acquire) != slot_state::filled) {
					ptr->release_ref();
					return nullptr;
				}

				counted_node_ptr next = ptr->next.load(std::memory_order_acquire);
				if (head.compare_exchange_strong(old_head, next)) {
					ptr->state.store(slot_state::consumed, std::memory_order_release);
					T* const res = ptr->data.load(std::memory_order_relaxed);
					free_external_counter(old_head);
					m_size.fetch_sub(1, std::memory_order_relaxed);
					return std::unique_ptr<T>(res);
				}
				ptr->release_ref();
			}
		}

		// 近似规模：允许瞬时偏差，只供水位线 / 批大小启发式使用。
		[[nodiscard]] std::size_t size() const noexcept {
			const std::int64_t s = m_size.load(std::memory_order_relaxed);
			return s < 0 ? 0 : static_cast<std::size_t>(s);
		}

		[[nodiscard]] bool empty() const noexcept { return size() == 0; }
	};

	// 批量取用：非成员函数，队列本身只保留 push / pop / size / empty 语义。
	// 假空（push 已认领槽位但未发布）时提前返回，调用方下一轮再取即可。
	template <typename T>
	void pop_chunk(mpmc_queue<T>& queue, std::vector<T>& chunk, std::size_t chunk_size = 256) {
		for (std::size_t count = 0; count < chunk_size; ++count) {
			auto item = queue.pop();
			if (!item) break;
			chunk.push_back(std::move(*item));
		}
	}

	template <typename T>
	void pop_all(mpmc_queue<T>& queue, std::vector<T>& batch) {
		while (auto item = queue.pop()) batch.push_back(std::move(*item));
	}

	struct log_awaiter {
		sync_state_ptr state;

		bool await_ready() const noexcept {
			return state->printed.load(std::memory_order_acquire);
		}

		// 只登记“已挂起”，绝不在这里 resume：
		// 句柄由协程外的包装层在协程确实挂起之后再发布，恢复方据此 resume。
		bool await_suspend(std::coroutine_handle<> h) noexcept {
			if (state->printed.load(std::memory_order_acquire)) return false;
			state->pending_handle.store(h.address(), std::memory_order_release);
			state->suspended.store(true, std::memory_order_release);
			return true;
		}

		void await_resume() const noexcept {}
	};

	// =================================================================
	// 协程内部适配器
	// =================================================================
	template <typename Promise>
	struct promise_awaiter {
		Promise* promise = nullptr;
		bool await_ready() noexcept { return false; }
		bool await_suspend(std::coroutine_handle<Promise> h) noexcept {
			promise = &h.promise();
			return false;
		}
		Promise* await_resume() noexcept { return promise; }
	};

	export class log_future {
	public:
		struct promise_type {
			sync_state_ptr state = sync_state_ptr::acquire();

			void* operator new(std::size_t sz) {
				coro_frame_alloc_size() = sz;
				return ::operator new(sz);
			}

			void operator delete(void* ptr) noexcept { ::operator delete(ptr); }
			promise_type() { state->coro_frame_size = coro_frame_alloc_size(); }
			log_future get_return_object() { return log_future(state); }
			std::suspend_never initial_suspend() noexcept { return {}; }
			std::suspend_never final_suspend() noexcept { return {}; }
			void return_void() noexcept {
				state->printed.store(true, std::memory_order_release);
				state->printed.notify_all();
			}
			void unhandled_exception() { std::terminate(); }

		private:
			static std::size_t& coro_frame_alloc_size() {
				static thread_local std::size_t size = 0;
				return size;
			}
		};

		log_future() = default;
		explicit log_future(sync_state_ptr s) : m_state(std::move(s)) {}

		[[nodiscard]] const sync_state_ptr& state() const noexcept { return m_state; }

		void wait() const {
			if (m_state) {
				m_state->caller_waiting.store(true, std::memory_order_release);
				m_state->printed.wait(false, std::memory_order_acquire);
			}
		}

		bool is_active_wait() const noexcept { return m_state && m_state.use_count() > 1; }

	private:
		sync_state_ptr m_state;
	};

	// 内部访问桥（不导出）：导出的 console() 需要触达 async_print 的非公开成员。
	struct async_print_access;

	// =================================================================
	// 异步核心执行器：打印线程 + 落盘线程 + 回放线程
	// =================================================================
	export class async_print : public std::enable_shared_from_this<async_print> {
	private:
		inline static std::atomic<std::uint64_t> seq_counter{ 0 };
		friend struct async_print_access;

		static LogLocation decompose(const std::source_location& loc) {
			std::string_view full_path = loc.file_name();
			auto pos = full_path.find_last_of("\\/");
			std::string_view file_name = (pos == std::string_view::npos) ? full_path : full_path.substr(pos + 1);
			return { std::string(file_name), loc.function_name(), loc.line(), loc.column() };
		}

		static void append_to_buf(std::vector<char>& buf, const void* data, std::size_t sz) {
			const char* p = reinterpret_cast<const char*>(data);
			buf.insert(buf.end(), p, p + sz);
		}

		static void append_string_to_buf(std::vector<char>& buf, const std::string& s) {
			std::uint32_t len = static_cast<std::uint32_t>(s.size());
			append_to_buf(buf, &len, sizeof(len));
			if (len > 0) append_to_buf(buf, s.data(), len);
		}

		static void serialize_record_to_memory(std::vector<char>& buf, const LogRecord& r) {
			append_to_buf(buf, &r.seq, sizeof(r.seq));
			std::uint64_t stream_id = (r.os == &std::cout) ? 1 : ((r.os == &std::cerr) ? 2 : 0);
			append_to_buf(buf, &stream_id, sizeof(stream_id));
			append_to_buf(buf, &r.loc.line, sizeof(r.loc.line));
			append_to_buf(buf, &r.loc.column, sizeof(r.loc.column));
			append_string_to_buf(buf, r.loc.file_name);
			append_string_to_buf(buf, r.loc.function_name);
			append_string_to_buf(buf, r.prefix);
			append_string_to_buf(buf, r.message);
		}

		static std::string read_string(std::ifstream& in) {
			std::uint32_t len = 0;
			in.read(reinterpret_cast<char*>(&len), sizeof(len));
			if (len > 0) {
				std::string s(len, '\0');
				in.read(s.data(), len);
				return s;
			}
			return "";
		}

		static LogRecord deserialize_record(std::ifstream& in) {
			LogRecord r;
			in.read(reinterpret_cast<char*>(&r.seq), sizeof(r.seq));
			std::uint64_t stream_id = 0;
			in.read(reinterpret_cast<char*>(&stream_id), sizeof(stream_id));
			r.os = (stream_id == 1) ? &std::cout : ((stream_id == 2) ? &std::cerr : nullptr);
			in.read(reinterpret_cast<char*>(&r.loc.line), sizeof(r.loc.line));
			in.read(reinterpret_cast<char*>(&r.loc.column), sizeof(r.loc.column));
			r.loc.file_name = read_string(in);
			r.loc.function_name = read_string(in);
			r.prefix = read_string(in);
			r.message = read_string(in);
			r.sync.reset();
			r.allocated_bytes = 0;
			return r;
		}

		static std::size_t estimate_string_heap(const std::string& s) {
			const char* s_start = reinterpret_cast<const char*>(&s),
				* s_end = s_start + sizeof(std::string),
				* data_ptr = s.data();
			std::less<const char*> compare;
			if (compare(data_ptr, s_start) || !compare(data_ptr, s_end)) return s.capacity() + 1;
			return 0;
		}

		// utils::mpmc_queue 每个元素独占一个节点：
		//   data(T*) + 引用计数(4) + next(counted_node_ptr, 16B/16 对齐) + 槽位状态(1)
		// 按 16 字节对齐补齐后约 48 字节，作为水位数估算的固定开销。
		static constexpr std::size_t queue_node_overhead = sizeof(void*) * 2 + 16 + 16;

		static std::size_t calculate_record_footprint(const LogRecord& r, std::size_t coro_frame_sz) {
			std::size_t total = queue_node_overhead;
			total += estimate_string_heap(r.message) +
				estimate_string_heap(r.prefix) +
				estimate_string_heap(r.loc.file_name) +
				estimate_string_heap(r.loc.function_name) +
				coro_frame_sz;
			if (r.sync) total += sizeof(log_sync_state);
			return total;
		}

		async_print() {
			update_watermarks_from_budget(usage<mb>(128));
			std::remove(spill_filename.c_str());
			batch.reserve(1024);
		}

		// 去掉 ANSI 转义序列：
		//   CSI : ESC '[' 参数... 终止字节(0x40-0x7E)
		//   其它: ESC + 一个字符
		static void strip_ansi_sequences(std::string& text) {
			if (text.find('\033') == std::string::npos) {
				return;
			}
			std::string filtered;
			filtered.reserve(text.size());
			for (std::size_t i = 0; i < text.size();) {
				if (static_cast<unsigned char>(text[i]) != 0x1B) {
					filtered.push_back(text[i++]);
					continue;
				}
				std::size_t j = i + 1;
				if (j < text.size() && text[j] == '[') {
					++j;
					while (j < text.size()) {
						const auto ch = static_cast<unsigned char>(text[j]);
						++j;
						if (ch >= 0x40 && ch <= 0x7E) break;
					}
				}
				else if (j < text.size()) {
					++j;
				}
				i = j;
			}
			text.swap(filtered);
		}

		static void deleter(async_print* ptr) { delete ptr; }
		friend class std::shared_ptr<async_print>;
		friend struct std::default_delete<async_print>;

	public:
		async_print(const async_print&) = delete;
		async_print& operator=(const async_print&) = delete;

		using PrefixFunc = std::string(*)();
		using PostPrintFunc = void(*)();

		// =================================================================
		// 统一配置面：全部由 common::Property 管理（替代散落的 set_xxx/get_xxx）
		// getter/setter 直接操作原子存储，读写在多线程下安全。
		// =================================================================

		// 静态前缀，例如 "[bot] "。
		common::Property<std::string&> prefix{
			[this] {
				const auto sp = static_prefix_.load(std::memory_order_acquire);
				return sp ? *sp : std::string{};
			},
			[this](const std::string& v) {
				static_prefix_.store(std::make_shared<std::string>(v), std::memory_order_release);
			}
		};

		// 动态前缀回调，优先于 prefix。
		common::Property<PrefixFunc&> prefix_callback{
			[this] { return prefix_func_.load(std::memory_order_acquire); },
			[this](const PrefixFunc& v) { prefix_func_.store(v, std::memory_order_release); }
		};

		// std::cout 颜色（ANSI 转义），空串表示不着色。
		common::Property<std::string&> cout_color{
			[this] {
				const auto sp = cout_color_.load(std::memory_order_acquire);
				return sp ? *sp : std::string{};
			},
			[this](const std::string& v) {
				cout_color_.store(std::make_shared<std::string>(v), std::memory_order_release);
			}
		};

		// std::cerr 颜色（ANSI 转义）。
		common::Property<std::string&> cerr_color{
			[this] {
				const auto sp = cerr_color_.load(std::memory_order_acquire);
				return sp ? *sp : std::string{};
			},
			[this](const std::string& v) {
				cerr_color_.store(std::make_shared<std::string>(v), std::memory_order_release);
			}
		};

		// 是否在每条日志前打印 [文件:行:列 函数]。
		common::Property<bool&> source_location{
			[this] { return print_source_location_.load(std::memory_order_acquire); },
			[this](const bool& v) { print_source_location_.store(v, std::memory_order_release); }
		};

		// 每条消息落屏后的回调（可用于进度条等）。
		common::Property<PostPrintFunc&> post_print{
			[this] { return post_print_func_.load(std::memory_order_acquire); },
			[this](const PostPrintFunc& v) { post_print_func_.store(v, std::memory_order_release); }
		};

		// 异步打印的内存预算（字节），写入即重算水位线。
		common::Property<std::uint64_t&> memory_budget{
			[this] { return memory_budget_.load(std::memory_order_acquire); },
			[this](const std::uint64_t& v) { update_watermarks_from_budget(v); }
		};

		private:

		struct instance_holder {
			std::shared_ptr<async_print> ptr;
			~instance_holder() {
				if (ptr) {
					constexpr bool sync_exit = true;
					auto crew_ptr = ptr->crew_;
					ptr->stop_daemon();
					if (crew_ptr) {
						if constexpr (sync_exit) {
							crew_ptr->wait_for_exit();
						}
					}
				}
			}
		};

		public:

		static async_print& get() {
			static instance_holder holder = []() {
				auto p = std::shared_ptr<async_print>(new async_print(), &async_print::deleter);
				p->start_threads();
				return instance_holder{ p };
				}();
			return *(holder.ptr);
		}

		private:

		void stop_daemon() {
			stop_requested_.store(true, std::memory_order_release);
			if (crew_) {
				crew_->request_stop();
				crew_.reset();
			}
			spill_needed.store(1, std::memory_order_release);
			spill_needed.notify_all();
			replay_needed.store(1, std::memory_order_release);
			replay_needed.notify_all();
			work_available.store(1, std::memory_order_release);
			work_available.notify_all();
		}

		void start_threads() {
			auto self = shared_from_this();
			crew_ = last_puller::create({
				[self](const std::function<bool()>& stop) { self->print_loop(stop); },
				[self](const std::function<bool()>& stop) { self->spill_loop(stop); },
				[self](const std::function<bool()>& stop) { self->replay_loop(stop); }
				}, [self]() { self->on_thread_exit(); });
		}

		void on_thread_exit() {
			force_flush_remaining();
			std::remove(spill_filename.c_str());
		}

		bool is_stopped() const noexcept { return stop_requested_.load(std::memory_order_acquire); }

		void update_watermarks_from_budget(std::uint64_t budget_bytes) {
			std::uint64_t critical = budget_bytes,
				high = static_cast<std::uint64_t>(critical * 0.618),
				low = static_cast<std::uint64_t>(high * 0.382);
			if (low < 1024 * 1024) low = 1024 * 1024;
			if (high <= low) high = low + 2 * 1024 * 1024;
			if (critical <= high) critical = high + 4 * 1024 * 1024;

			memory_budget_.store(budget_bytes, std::memory_order_release);
			low_watermark.store(low, std::memory_order_release);
			high_watermark.store(high, std::memory_order_release);
			critical_watermark.store(critical, std::memory_order_release);
		}

		void enqueue_internal(std::ostream* os, std::string msg) {
			std::uint64_t seq = seq_counter.fetch_add(1, std::memory_order_relaxed);
			LogRecord record{ seq, os, LogLocation{}, "", std::move(msg), sync_state_ptr(), 0 };

			std::size_t footprint = calculate_record_footprint(record, 0);
			record.allocated_bytes = footprint;
			allocated_memory.fetch_add(footprint, std::memory_order_relaxed);
			hot_queue.push(std::move(record));

			int expected = 0;
			if (work_available.compare_exchange_strong(
				expected, 1, std::memory_order_release, std::memory_order_relaxed
			)) {
				work_available.notify_one();
			}
		}

		log_awaiter enqueue(
			std::ostream* os,
			std::source_location loc,
			std::string msg,
			sync_state_ptr sync_state
		) {
			std::string pfx;
			if (auto func = prefix_func_.load(std::memory_order_acquire)) pfx = func();
			else if (auto sp = static_prefix_.load(std::memory_order_acquire); sp && !sp->empty()) pfx = *sp;

			std::uint64_t seq = seq_counter.fetch_add(1, std::memory_order_relaxed);
			std::size_t coro_sz = sync_state ? sync_state->coro_frame_size : 0;
			LogRecord record{ seq, os, decompose(loc), std::move(pfx), std::move(msg), sync_state, 0 };

			std::size_t footprint = calculate_record_footprint(record, coro_sz),
				total_allocated = allocated_memory.fetch_add(footprint, std::memory_order_relaxed) + footprint;
			record.allocated_bytes = footprint;
			hot_queue.push(std::move(record));

			std::uint64_t current_high_wm = high_watermark.load(std::memory_order_acquire),
				current_critical_wm = critical_watermark.load(std::memory_order_acquire);

			if (total_allocated > current_high_wm) {
				int expected = 0;
				if (spill_needed.compare_exchange_strong(
					expected, 1, std::memory_order_release, std::memory_order_relaxed
				)) {
					spill_needed.notify_one();
				}
			}

			if ((total_allocated > current_critical_wm) || has_spilled_data()) {
				int expected = 0;
				if (spill_needed.compare_exchange_strong(
					expected, 1, std::memory_order_release, std::memory_order_relaxed
				)) {
					spill_needed.notify_one();
				}

				while (true) {
					auto cur_mem = allocated_memory.load(std::memory_order_acquire);
					bool spilled = has_spilled_data();
					std::uint64_t dynamic_critical_wm = critical_watermark.load(std::memory_order_acquire),
						dynamic_high_wm = high_watermark.load(std::memory_order_acquire);

					if (cur_mem <= dynamic_critical_wm && !spilled) break;

					std::int64_t effective_size = static_cast<std::int64_t>(cur_mem) + (spilled ? static_cast<std::int64_t>(dynamic_critical_wm) : 0),
						backoff_us = pid_controller.update(effective_size, static_cast<std::int64_t>(dynamic_high_wm));

					if (backoff_us > 0) std::this_thread::sleep_for(std::chrono::microseconds(backoff_us));
					else std::this_thread::yield();
				}
			}

			int expected = 0;
			if (work_available.compare_exchange_strong(
				expected, 1, std::memory_order_release, std::memory_order_relaxed
			)) {
				work_available.notify_one();
			}
			return log_awaiter{ sync_state };
		}

	private:
		bool has_spilled_data() const { return file_read_pos.load(std::memory_order_acquire) < committed_write_pos.load(std::memory_order_acquire); }
		bool has_printable_work() const { return !replay_queue.empty() || (!hot_queue.empty() && !has_spilled_data() && !is_spilling.load(std::memory_order_acquire)); }

		void print_loop(const std::function<bool()>& stop) {
			while (!stop()) {
				work_available.wait(0, std::memory_order_acquire);
				if (stop()) break;

				while (true) {
					if (stop()) break;
					bool printed = drain_and_print(stop);

					if (allocated_memory.load(std::memory_order_acquire) < low_watermark.load(std::memory_order_acquire)) {
						int expected = 0;
						if (replay_needed.compare_exchange_strong(
							expected, 1, std::memory_order_release, std::memory_order_relaxed
						)) {
							replay_needed.notify_one();
						}
					}

					if (!printed) {
						work_available.store(0, std::memory_order_release);
						if (!has_printable_work()) break;
						work_available.store(1, std::memory_order_release);
					}
				}
			}
		}

		void spill_loop(const std::function<bool()>& stop) {
			while (!stop()) {
				spill_needed.wait(0, std::memory_order_acquire);
				if (stop()) break;

				while (hot_queue.size() > 0 && allocated_memory.load(std::memory_order_acquire) > high_watermark.load(std::memory_order_acquire)) {
					if (stop()) break;
					spill_batch();
				}
				spill_needed.store(0, std::memory_order_release);
			}
		}

		void replay_loop(const std::function<bool()>& stop) {
			while (!stop()) {
				replay_needed.wait(0, std::memory_order_acquire);
				if (stop()) break;

				while (has_spilled_data() && !stop()) {
					if (replay_queue.size() > 0 && allocated_memory.load(std::memory_order_acquire) > high_watermark.load(std::memory_order_acquire)) {
						std::this_thread::sleep_for(std::chrono::milliseconds(5));
						continue;
					}
					if (!replay_next_batch()) break;
				}
				replay_needed.store(0, std::memory_order_release);
			}
		}

		std::size_t calculate_dynamic_chunk_size() const {
			std::uint64_t current_mem = allocated_memory.load(std::memory_order_relaxed),
				hi_wm = high_watermark.load(std::memory_order_relaxed),
				cri_wm = critical_watermark.load(std::memory_order_relaxed);
			std::size_t backlog = hot_queue.size(), chunk_size = 64;

			if (current_mem > hi_wm) {
				double severity = static_cast<double>(current_mem - hi_wm) / static_cast<double>((std::max)(std::uint64_t(1), cri_wm - hi_wm));
				chunk_size += static_cast<std::size_t>(severity * 2048);
			}
			return std::clamp(chunk_size + backlog / 200, std::size_t(64), std::size_t(4096));
		}

		void spill_batch() {
			is_spilling.store(true, std::memory_order_release);
			std::size_t dynamic_chunk_size = calculate_dynamic_chunk_size();

			std::vector<LogRecord> popped_batch, disk_batch;
			pop_chunk(hot_queue, popped_batch, dynamic_chunk_size);

			if (popped_batch.empty()) {
				is_spilling.store(false, std::memory_order_release);
				return;
			}
			disk_batch.reserve(popped_batch.size());

			for (auto& r : popped_batch) {
				if (r.sync && r.sync->caller_waiting.load(std::memory_order_acquire)) {
					replay_queue.push(std::move(r));
				}
				else {
					if (r.sync) {
						r.sync->printed.store(true, std::memory_order_release);
						void* addr = r.sync->coro_handle.exchange(nullptr, std::memory_order_acq_rel);
						if (addr) std::coroutine_handle<>::from_address(addr).resume();
					}
					allocated_memory.fetch_sub(r.allocated_bytes, std::memory_order_relaxed);
					r.sync.reset();
					disk_batch.push_back(std::move(r));
				}
			}

			if (!disk_batch.empty()) {
				// 1. 内存内预序列化：无锁高速组包
				std::vector<char> ram_buf;
				ram_buf.reserve(65536);
				std::uint32_t count = static_cast<std::uint32_t>(disk_batch.size());
				append_to_buf(ram_buf, &count, sizeof(count));
				for (const auto& r : disk_batch) serialize_record_to_memory(ram_buf, r);

				// 2. 标记活跃写计数，避开文件重置窗口
				active_writers.fetch_add(1, std::memory_order_acq_rel);
				while (reset_in_progress.load(std::memory_order_acquire)) {
					std::this_thread::yield();
				}

				// 3. 原子预留绝对文件偏移
				std::uint64_t payload_size = ram_buf.size();
				std::uint64_t my_offset = file_write_pos.fetch_add(payload_size, std::memory_order_acq_rel);

				// 4. 打开独立物理流并直接 seek 写入，不阻塞回放线程
				std::fstream out(spill_filename, std::ios::in | std::ios::out | std::ios::binary);
				if (!out) {
					std::ofstream create_file(spill_filename, std::ios::binary | std::ios::out);
					create_file.close();
					out.open(spill_filename, std::ios::in | std::ios::out | std::ios::binary);
				}

				if (out) {
					out.seekp(my_offset);
					out.write(ram_buf.data(), ram_buf.size());
					out.flush();
					out.close();
				}

				// 5. 单调递增提交写位置
				while (committed_write_pos.load(std::memory_order_acquire) != my_offset) {
					std::this_thread::yield();
				}
				committed_write_pos.store(my_offset + payload_size, std::memory_order_release);
				active_writers.fetch_sub(1, std::memory_order_release);

				enqueue_internal(
					&std::cout,
					std::format(">>> [Spill Worker C1] Spilled {} logs concurrently to single file.\n", count)
				);
			}

			is_spilling.store(false, std::memory_order_release);
			int expected = 0;
			if (work_available.compare_exchange_strong(
				expected, 1, std::memory_order_release, std::memory_order_relaxed
			)) {
				work_available.notify_one();
			}
		}

		bool replay_next_batch() {
			std::uint64_t cur_read = file_read_pos.load(std::memory_order_acquire);
			std::uint64_t cur_committed = committed_write_pos.load(std::memory_order_acquire);

			if (cur_read >= cur_committed) {
				try_recycle_spill_file();
				return false;
			}

			// 无锁独立读流，只读取已提交区间
			std::ifstream in(spill_filename, std::ios::binary);
			if (!in) return false;

			in.seekg(cur_read);
			std::uint32_t count = 0;
			in.read(reinterpret_cast<char*>(&count), sizeof(count));
			if (!in || count == 0) return false;

			std::vector<LogRecord> replayed;
			replayed.reserve(count);
			for (std::uint32_t i = 0; i < count; ++i) {
				replayed.push_back(deserialize_record(in));
			}

			std::uint64_t new_read_pos = in.tellg();
			in.close();

			file_read_pos.store(new_read_pos, std::memory_order_release);

			for (auto& item : replayed) {
				std::size_t footprint = calculate_record_footprint(item, 0);
				item.allocated_bytes = footprint;
				allocated_memory.fetch_add(footprint, std::memory_order_relaxed);
				replay_queue.push(std::move(item));
			}

			enqueue_internal(
				&std::cout,
				std::format(">>> [Replay Worker C2] Replayed {} logs concurrently from single file.\n", replayed.size())
			);

			int expected = 0;
			if (work_available.compare_exchange_strong(
				expected, 1, std::memory_order_release, std::memory_order_relaxed
			)) {
				work_available.notify_one();
			}

			try_recycle_spill_file();
			return true;
		}

		// 安全清理并重置单文件空间
		void try_recycle_spill_file() {
			if (file_read_pos.load(std::memory_order_acquire) >= committed_write_pos.load(std::memory_order_acquire)
				&& file_write_pos.load(std::memory_order_acquire) == committed_write_pos.load(std::memory_order_acquire)
				&& active_writers.load(std::memory_order_acquire) == 0) {

				bool expected = false;
				if (reset_in_progress.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
					if (active_writers.load(std::memory_order_acquire) == 0 &&
						file_read_pos.load(std::memory_order_acquire) >= file_write_pos.load(std::memory_order_acquire)) {

						std::ofstream trunc_file(spill_filename, std::ios::binary | std::ios::trunc);
						trunc_file.close();

						file_read_pos.store(0, std::memory_order_release);
						committed_write_pos.store(0, std::memory_order_release);
						file_write_pos.store(0, std::memory_order_release);
					}
					reset_in_progress.store(false, std::memory_order_release);
				}
			}
		}

		void output_records(std::vector<LogRecord>& ordered_batch) {
			auto cached_cout = cout_color_.load(std::memory_order_acquire),
				cached_cerr = cerr_color_.load(std::memory_order_acquire);
			std::string cached_cout_color = cached_cout ? *cached_cout : "",
				cached_cerr_color = cached_cerr ? *cached_cerr : "";

			bool flush_cout = false,
				flush_cerr = false,
				p_loc = print_source_location_.load(std::memory_order_relaxed);
			const char* reset = "\033[0m";
			PostPrintFunc post_print_callback = post_print_func_.load(std::memory_order_relaxed);

			static thread_local std::string print_buffer;
			auto& buf = print_buffer;

			for (auto& item : ordered_batch) {
				std::size_t bytes_to_free = item.allocated_bytes;
				bool is_internal = item.loc.file_name.empty();
				std::ostream* target_os = item.os;

				if (target_os) {
					buf.clear();
					const std::string& current_color = (target_os == &std::cout)
						? cached_cout_color
						: ((target_os == &std::cerr) ? cached_cerr_color : "");
					bool use_color = !current_color.empty();

					if (use_color) buf.append(current_color);
					if (!is_internal && !item.prefix.empty()) buf.append(item.prefix);
					if (!is_internal && p_loc) {
						std::format_to(
							std::back_inserter(buf),
							"[{}:{}:{} {}] ",
							item.loc.file_name, item.loc.line, item.loc.column, item.loc.function_name
						);
					}
					buf.append(item.message);
					if (use_color) buf.append(reset);
					// 非控制台流（文件 / 字符串流）默认过滤 ANSI，避免日志文件里充满转义码。
					if constexpr (strip_ansi_for_file_stream) {
						const bool is_console_stream = (target_os == &std::cout) || (target_os == &std::cerr);
						if (!is_console_stream) {
							strip_ansi_sequences(buf);
						}
					}

					target_os->write(buf.data(), buf.size());

					if (item.sync) target_os->flush();
					else {
						if (target_os == &std::cout) flush_cout = true;
						else if (target_os == &std::cerr) flush_cerr = true;
						else target_os->flush();
					}
				}

				if (post_print_callback && !is_internal) post_print_callback();

				if (item.sync) {
					item.sync->printed.store(true, std::memory_order_release);
					item.sync->printed.notify_all();

					void* addr = item.sync->coro_handle.exchange(nullptr, std::memory_order_acq_rel);
					if (addr) std::coroutine_handle<>::from_address(addr).resume();
				}
				allocated_memory.fetch_sub(bytes_to_free, std::memory_order_relaxed);
			}
			if (flush_cout) std::cout.flush();
			if (flush_cerr) std::cerr.flush();
		}

		void reorder_and_output(std::vector<LogRecord>& records) {
			for (auto& r : records) {
				std::uint64_t seq = r.seq;
				std::int64_t diff = static_cast<std::int64_t>(seq - next_print_seq);
				if (diff >= 0) {
					std::size_t offset = static_cast<std::size_t>(diff);
					if (offset >= reorder_deque.size()) {
						reorder_deque.resize(offset + 1);
					}
					reorder_deque[offset] = std::move(r);
				}
			}
			records.clear();

			std::vector<LogRecord> ordered_batch;
			while (!reorder_deque.empty() && reorder_deque.front().has_value()) {
				ordered_batch.push_back(std::move(*(reorder_deque.front())));
				reorder_deque.pop_front();
				next_print_seq++;
			}

			if (!ordered_batch.empty()) output_records(ordered_batch);
		}

		bool drain_and_print([[maybe_unused]] const std::function<bool()>& stop) {
			std::size_t consumer_chunk_size = 256, total_backlog = hot_queue.size() + replay_queue.size();
			if (total_backlog > 2000) {
				consumer_chunk_size = std::clamp(total_backlog / 8, std::size_t(256), std::size_t(1024));
			}

			if (!replay_queue.empty()) {
				pop_chunk(replay_queue, batch, consumer_chunk_size);
			}
			else if (has_spilled_data() || is_spilling.load(std::memory_order_acquire)) {
				if (has_spilled_data()) {
					int expected = 0;
					if (replay_needed.compare_exchange_strong(
						expected, 1, std::memory_order_release, std::memory_order_relaxed
					)) {
						replay_needed.notify_one();
					}
				}
				return false;
			}
			else {
				pop_chunk(hot_queue, batch, consumer_chunk_size);
			}

			if (batch.empty()) return false;
			reorder_and_output(batch);
			return true;
		}

		void force_flush_remaining() {
			while (replay_next_batch());
			std::vector<LogRecord> remaining;
			pop_all(replay_queue, remaining);
			pop_all(hot_queue, remaining);
			reorder_and_output(remaining);
		}

		utils::mpmc_queue<LogRecord> hot_queue, replay_queue;
		utils::lock_free_pid pid_controller;
		std::atomic<int> work_available{ 0 }, spill_needed{ 0 }, replay_needed{ 0 };
		std::shared_ptr<last_puller> crew_;
		std::vector<LogRecord> batch;

		// 文件读写物理双工控制协议原子量
		std::atomic<std::uint64_t> file_write_pos{ 0 }, committed_write_pos{ 0 }, file_read_pos{ 0 };
		std::atomic<int> active_writers{ 0 };
		std::atomic<bool> reset_in_progress{ false };

		const std::string spill_filename = "spill_buffer.bin";
		std::atomic<std::uint64_t> allocated_memory{ 0 }, memory_budget_{ 0 }, low_watermark{ 0 }, high_watermark{ 0 }, critical_watermark{ 0 };

		std::atomic<std::shared_ptr<std::string>>
			cout_color_{ std::make_shared<std::string>("\033[93m") },
			cerr_color_{ std::make_shared<std::string>("\033[91m") },
			static_prefix_{ std::make_shared<std::string>("") };

		std::atomic<PrefixFunc> prefix_func_{ nullptr };
		std::atomic<PostPrintFunc> post_print_func_{ nullptr };
		std::atomic<bool> print_source_location_{ false }, stop_requested_{ false }, is_spilling{ false };
		std::deque<std::optional<LogRecord>> reorder_deque;
		std::uint64_t next_print_seq{ 0 };
	};

	// 内部访问桥：不导出，仅供模块内的 console() 使用。
	struct async_print_access {
		static log_awaiter enqueue(async_print& self, std::ostream* os, std::source_location loc,
			std::string msg, sync_state_ptr sync_state) {
			return self.enqueue(os, loc, std::move(msg), std::move(sync_state));
		}
	};

	// 全局唯一控制台实例；配置通过 Property 访问。
	export inline async_print& log() { return async_print::get(); }

	// 把“只有 operator<< 的类型”包一层，供 std::format 使用。
	export template <class T>
	struct AsStream {
		const T& v;
	};

	// 有 std::formatter 的值原样交给 std::format；只有 operator<< 的值包成
	// AsStream（其 formatter 特化见文件末尾），从而也能用 std::format 输出。
	template <class T>
	decltype(auto) wrap(const T& arg) {
		if constexpr (requires { std::formatter<std::remove_cvref_t<T>, char>(); }) return arg;
		else return AsStream<T>{arg};
	}

	template <class... Args>
	using mapped_string = std::basic_format_string<char, decltype(wrap(std::declval<Args>()))...>;

	export struct log_format {
		std::string_view fmt;
		std::source_location loc;

		template <class S>
			requires std::constructible_from<std::string_view, const S&>
		consteval log_format(
			const S& s,
			std::source_location l = std::source_location::current()
		) : fmt(s), loc(l) {
		}
	};

	template<class... Args>
	auto format_to(mapped_string<Args...> fmt, Args&&... args) { return std::format(fmt, wrap(args)...); }

	template<class... Args>
	auto vformat_to(std::string_view fmt, Args&&... args) {
		return [](std::string_view f, auto&&... wargs) {
			return std::vformat(f, std::make_format_args(wargs...));
			}(fmt, wrap(args)...);
	}

	// 在协程返回（即已挂起）之后发布句柄；发布后若打印已完成，则本线程安全 resume。
	inline void publish_suspension(log_future& future);

	// 空消息版本（只带 source_location）。
	inline log_future log_coro_empty(std::ostream* os, std::source_location loc) {
		auto* promise = co_await promise_awaiter<log_future::promise_type>{};
		(void)async_print_access::enqueue(
			async_print::get(), os, loc, "",
			sync_state_ptr(promise->state));
		co_await log_awaiter{ sync_state_ptr(promise->state) };
	}

	// 包装层：调用协程本体，拿到 future 后再发布挂起句柄。
	template <typename... Args>
	log_future log_coro(std::ostream* os, log_format fl, Args&&... args) {
		auto* promise = co_await promise_awaiter<log_future::promise_type>{};
		(void)async_print_access::enqueue(
			async_print::get(), os, fl.loc,
			vformat_to(fl.fmt, std::forward<Args>(args)...),
			sync_state_ptr(promise->state));
		co_await log_awaiter{ sync_state_ptr(promise->state) };
	}

	export template <typename... Args>
	log_future console(std::ostream& os, log_format fl, Args&&... args) {
		log_future future = log_coro(&os, fl, std::forward<Args>(args)...);
		publish_suspension(future);
		return future;
	}

	export template <class... Args>
	log_future console(log_format fl, Args&&... args) {
		log_future future = log_coro(&std::cout, fl, std::forward<Args>(args)...);
		publish_suspension(future);
		return future;
	}

	export inline log_future console(std::source_location loc = std::source_location::current()) {
		log_future future = log_coro_empty(&std::cout, loc);
		publish_suspension(future);
		return future;
	}

	export inline log_future console(std::ostream& os, std::source_location loc = std::source_location::current()) {
		log_future future = log_coro_empty(&os, loc);
		publish_suspension(future);
		return future;
	}

	inline void publish_suspension(log_future& future) {
		const sync_state_ptr& state = future.state();
		if (!state) return;
		if (!state->suspended.load(std::memory_order_acquire)) return;

		void* handle = state->pending_handle.exchange(nullptr, std::memory_order_acq_rel);
		if (handle == nullptr) return;

		state->coro_handle.store(handle, std::memory_order_release);
		if (state->printed.load(std::memory_order_acquire)) {
			if (state->coro_handle.exchange(nullptr, std::memory_order_acq_rel) == handle) {
				std::coroutine_handle<>::from_address(handle).resume();
			}
		}
	}

	// -----------------------------------------------------------------------
	//  控制台流重定向（R0/R57：stdout/stdin/stderr 在 CRT 里是宏，模块不导出宏）
	//
	//  AllocConsole/AttachConsole 之后，CRT 的 stdout 仍指着启动时那个无效句柄，
	//  于是 std::cout 什么也打不出来。原本的写法是 freopen_s(&s, "CONOUT$", "w", stdout)，
	//  但 stdout 是宏、freopen_s 是 CRT 全局名，模块世界里都拿不到；
	//  这里改走 iostream 自己的缓冲区重定向——utils::console 的输出去向就是
	//  std::cout / std::cerr，重定向后照常可见。
	//  析构时先还原 rdbuf 再析构缓冲区，退出期 std::cout 不会持有悬垂指针。
	// -----------------------------------------------------------------------
	export inline bool attach_console_streams() {
		struct Redirect {
			std::filebuf out;
			std::filebuf err;
			std::streambuf* prev_out = nullptr;
			std::streambuf* prev_err = nullptr;

			Redirect() {
				if (out.open("CONOUT$", std::ios::out) != nullptr) {
					prev_out = std::cout.rdbuf(&out);
				}
				if (err.open("CONOUT$", std::ios::out) != nullptr) {
					prev_err = std::cerr.rdbuf(&err);
				}
			}
			~Redirect() {
				if (prev_out != nullptr) {
					std::cout.rdbuf(prev_out);
				}
				if (prev_err != nullptr) {
					std::cerr.rdbuf(prev_err);
				}
			}
		};
		// 函数内静态：构造晚于 std::cout、析构早于 std::cout（CRT 静态）。
		static Redirect redirect;
		return redirect.prev_out != nullptr || redirect.prev_err != nullptr;
	}
}

namespace std {
	template <class T>
	struct formatter<utils::AsStream<T>, char> {
		constexpr auto parse(auto& ctx) { return ctx.begin(); }
		auto format(const utils::AsStream<T>& s, auto& ctx) const {
			static thread_local std::ostringstream format_stream;
			auto& os = format_stream;
			os.str("");
			os.clear();
			os << s.v;
			return ranges::copy(os.str(), ctx.out()).out;
		}
	};
}
