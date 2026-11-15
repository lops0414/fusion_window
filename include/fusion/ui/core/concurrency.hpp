#ifndef FUSION_UI_CORE_CONCURRENCY_HPP
#define FUSION_UI_CORE_CONCURRENCY_HPP

// 跨线程原语：PMR 双向回收无锁队列 + 混合自旋 futex。
//
// 这两样是 UI 线程与渲染线程之间的**唯一**通路（见 docs/FRAME_SCHEDULING.md §1/§4）：
//   - PmrRecyclingSPSCQueue<Cmd>  UI 线程 push，渲染线程 pop；节点在两边循环复用。
//   - FutexEvent                  双向唤醒，避免空转也避免调度延迟。
//
// 为什么放在 ui/core：窗口层（platform/ui_window.hpp）与各个宿主都要用同一套，
// 复制一份就必然分叉——demo 与画廊的线程模型对不上，读数也就不可比。

#include <windows.h>
#include <timeapi.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <intrin.h>
#include <memory_resource>
#include <new>
#include <utility>

// WaitOnAddress / WakeByAddressSingle 在 Synchronization.lib（Win8+）。
#pragma comment(lib, "synchronization.lib")
// timeBeginPeriod/timeEndPeriod 在 winmm.lib（渲染线程帧节拍需要 1ms 定时器分辨率）。
#pragma comment(lib, "winmm.lib")

namespace fusion::core {

	// =========================================================
	// 帧节拍用的高分辨率定时器作用域
	// =========================================================
	//
	// 渲染线程用 `HybridWait(..., 16ms)` 控制动画节拍。Windows 默认的等待超时按系统
	// tick（15.625ms）**上取整**：16ms 会被凑成 31.25ms → 动画只有 ~32fps（实测
	// frame interval 30–32ms，loop 只占 0.6ms，其余全睡在 WaitOnAddress 里）。
	// timeBeginPeriod(1) 把超时精度降到 1ms 后，(16ms) ≈ 16.8ms → ~60fps。
	// 作用域覆盖渲染线程生命周期，析构时成对 timeEndPeriod。
	class ScopedTimerResolution {
	public:
		ScopedTimerResolution() {
			active_ = timeBeginPeriod(1) == TIMERR_NOERROR;
		}

		~ScopedTimerResolution() {
			if (active_) {
				timeEndPeriod(1);
			}
		}

		ScopedTimerResolution(const ScopedTimerResolution&) = delete;
		ScopedTimerResolution& operator=(const ScopedTimerResolution&) = delete;

		[[nodiscard]] bool Active() const {
			return active_;
		}

	private:
		bool active_ = false;
	};

	// =========================================================
	// PMR 双向回收无锁队列（单生产者 / 单消费者）
	// =========================================================
	//
	// 两条单向链表：
	//   数据链  ：生产者 push → 消费者 pop
	//   回收链  ：消费者归还 → 生产者再取用
	// 节点在两个线程之间循环使用，稳态**零分配、零释放**；节点内存来自
	// unsynchronized_pool_resource（按节点大小分块，不带锁——它只被单个线程碰）。
	//
	// 纪律：**只能有一个线程 push、一个线程 pop**。多生产者会静默损坏队列。
	template<typename T>
	class PmrRecyclingSPSCQueue {
	private:
		struct Node { T data; std::atomic<Node*> next{ nullptr }; };
		alignas(64) std::atomic<Node*> head; alignas(64) std::atomic<Node*> tail;
		alignas(64) std::atomic<Node*> recycle_head; alignas(64) std::atomic<Node*> recycle_tail;
		std::pmr::unsynchronized_pool_resource pool;

		static std::pmr::pool_options make_pmr_opts() {
			std::pmr::pool_options opts{};
			opts.max_blocks_per_chunk = 32;
			opts.largest_required_pool_block = sizeof(Node);
			return opts;
		}

		Node* allocate_node() {
			void* mem = pool.allocate(sizeof(Node), alignof(Node));
			return new (mem) Node{};
		}

		void recycle_push(Node* node) {
			node->next.store(nullptr, std::memory_order_relaxed);
			Node* curr_rtail = recycle_tail.load(std::memory_order_relaxed);
			curr_rtail->next.store(node, std::memory_order_release);
			recycle_tail.store(node, std::memory_order_release);
		}

		Node* recycle_pop() {
			Node* curr_rhead = recycle_head.load(std::memory_order_relaxed);
			Node* next_rnode = curr_rhead->next.load(std::memory_order_acquire);
			if (!next_rnode) return nullptr;
			recycle_head.store(next_rnode, std::memory_order_release);
			return curr_rhead;
		}

	public:
		PmrRecyclingSPSCQueue() : pool(make_pmr_opts()) {
			Node* d1 = allocate_node(); head.store(d1); tail.store(d1);
			Node* d2 = allocate_node(); recycle_head.store(d2); recycle_tail.store(d2);
		}

		~PmrRecyclingSPSCQueue() {
			auto clear_queue = [](std::atomic<Node*>& q_head) {
				while (Node* curr = q_head.load()) {
					q_head.store(curr->next.load());
					curr->~Node();
				}
			};
			clear_queue(head); clear_queue(recycle_head);
		}

		PmrRecyclingSPSCQueue(const PmrRecyclingSPSCQueue&) = delete;
		PmrRecyclingSPSCQueue& operator=(const PmrRecyclingSPSCQueue&) = delete;

		void push(T item) {
			Node* new_node = recycle_pop();
			if (!new_node) new_node = allocate_node();
			new_node->data = std::move(item);
			new_node->next.store(nullptr, std::memory_order_relaxed);
			Node* current_tail = tail.load(std::memory_order_relaxed);
			current_tail->next.store(new_node, std::memory_order_release);
			tail.store(new_node, std::memory_order_release);
		}

		bool pop(T& item) {
			Node* current_head = head.load(std::memory_order_relaxed);
			Node* next_node = current_head->next.load(std::memory_order_acquire);
			if (!next_node) return false;
			item = std::move(next_node->data);
			head.store(next_node, std::memory_order_release);
			recycle_push(current_head);
			return true;
		}

		bool is_empty() const {
			return head.load(std::memory_order_relaxed) == tail.load(std::memory_order_acquire);
		}
	};

	// =========================================================
	// 混合自旋 Futex
	// =========================================================
	//
	// 自旋 spin_us 微秒（默认 1.5ms）后仍未变化才进内核等待。
	// 纯阻塞：唤醒延迟落在 16ms 帧预算里很显眼；纯自旋：没活时白烧一个核。
	// 用法必须是 "Capture() 拿序号 → 干活 → 用旧序号 HybridWait()"，
	// 这样干活期间到来的通知不会丢。
	class FutexEvent {
		volatile LONG m_signal = 0;

	public:
		void Notify() {
			InterlockedIncrement(&m_signal);
			WakeByAddressSingle(PVOID(&m_signal));
		}

		void Wait(LONG expected) {
			WaitOnAddress(PVOID(&m_signal), &expected, sizeof(LONG), INFINITE);
		}

		bool HybridWait(LONG expected, int spin_us = 1500, DWORD timeout_ms = INFINITE) {
			auto start = std::chrono::steady_clock::now();
			while (m_signal == expected) {
				auto now = std::chrono::steady_clock::now();
				if (std::chrono::duration_cast<std::chrono::microseconds>(now - start).count() < spin_us) {
					_mm_pause();
				}
				else {
					return WaitOnAddress(PVOID(&m_signal), &expected, sizeof(LONG), timeout_ms);
				}
			}
			return true;
		}

		LONG Capture() const {
			return m_signal;
		}
	};

} // namespace fusion::core

#endif  // FUSION_UI_CORE_CONCURRENCY_HPP
