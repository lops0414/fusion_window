#ifndef FUSION_UI_CORE_WIDGET_CELL_HPP
#define FUSION_UI_CORE_WIDGET_CELL_HPP

// ui::WidgetCell<T> —— 跨线程属性 inbox（AGENTS.md R27 / docs/API_DESIGN.md §3）。
//
// 写：任意线程 -> WidgetCell::Store（无锁，不碰 GUI 对象，不重排/不重建）
// 提交：场景线程帧首 -> WidgetCell::Commit（把 inbox 里的值写进现有 Property<T>）
// 读：渲染线程读 Property<T>（普通引用，每帧零原子读）
//
// 三条硬要求（第 4 步验收）：
//   1) T 是 ≤8 字节 POD：std::atomic<T>；
//   2) 其余：seqlock 双槽 + **写者令牌 CAS**（两个写者不能同时进奇数区）；
//   3) 读者有界重试 3 次，失败回落到"上一次成功提交的快照"，绝不无界自旋。
//
// 写后不在这里叫醒渲染线程：调用方（facade）负责 requestRedraw，语义与第 1 步一致。
// 文本控件（TextInput）不经过 WidgetCell：R23 规定文档文本只有一份，必须直写
// TsfSetState；WidgetCell 只用于非文档文本与颜色/枚举类属性。
//
// 线程契约（R27）：
//   | 操作            | 允许线程 | 同步机制                       | 最坏阻塞 |
//   | Store           | 任意     | atomic store / seqlock 写令牌  | 一次 CAS + 一次赋值 |
//   | Commit          | 场景线程 | atomic exchange / seqlock 读   | ≤3 次读重试 |
//   | LastRetries     | 提交线程 | 普通成员（仅 Commit 线程写）   | 0 |
//   | LastCommitted   | 提交线程 | 普通成员（仅 Commit 线程写）   | 0 |

#include <atomic>
#include <cstdint>
#include <functional>
#include <type_traits>
#include <utility>

namespace ui {

	namespace detail {

		// ≤8B、trivially copyable：单原子值。
		template <typename T>
		struct AtomicCellStorage {
			void Store(const T& value) {
				value_.store(value, std::memory_order_relaxed);
			}

			T Load(unsigned& retries) const {
				retries = 0;
				return value_.load(std::memory_order_relaxed);
			}

			std::atomic<T> value_{ T{} };
		};

		// 其余类型：seqlock 双槽 + 写者令牌 CAS + 读者有界重试。
		template <typename T>
		struct SeqCellStorage {
			void Store(const T& value) {
				// 写者令牌：seq 偶数 = 无写者；奇数 = 正在写。CAS 抢令牌，
				// 抢不到就等当前写者离开（两个写者同时进奇数区是禁止的）。
				std::uint64_t seq = seq_.load(std::memory_order_relaxed);
				while (true) {
					if ((seq & 1u) == 0) {
						if (seq_.compare_exchange_weak(seq, seq + 1,
							std::memory_order_acquire, std::memory_order_relaxed)) {
							break;
						}
					}
					else {
						seq = seq_.load(std::memory_order_relaxed);
					}
				}
				slots_[((seq >> 1) + 1) & 1u] = value;
				seq_.store(seq + 2, std::memory_order_release);
			}

			T Load(unsigned& retries, const T& fallback, bool& success) const {
				for (unsigned attempt = 0; attempt < 3; ++attempt) {
					const std::uint64_t before = seq_.load(std::memory_order_acquire);
					if ((before & 1u) != 0) {
						retries = attempt + 1;
						continue;
					}
					const T copy = slots_[(before >> 1) & 1u];
					if (seq_.load(std::memory_order_acquire) == before) {
						retries = attempt;
						success = true;
						return copy;
					}
					retries = attempt + 1;
				}
				// 三次仍撞上写者：回落到上一次成功提交的快照（有界重试）。
				// success=false：调用方**不能**推进已提交版本，下一帧再试，避免丢更新。
				retries = 3;
				success = false;
				return fallback;
			}

			std::atomic<std::uint64_t> seq_{ 0 };
			T slots_[2]{};
		};

		template <typename T>
		inline constexpr bool kAtomicCell = sizeof(T) <= 8
			&& std::is_trivially_copyable_v<T>
			&& std::is_copy_assignable_v<T>;

	} // namespace detail

	template <typename T>
	class WidgetCell {
	public:
		using CommitFn = std::function<void(const T&)>;
		using Storage = std::conditional_t<detail::kAtomicCell<T>,
			detail::AtomicCellStorage<T>, detail::SeqCellStorage<T>>;

		WidgetCell() = default;
		explicit WidgetCell(CommitFn commit)
			: commit_(std::move(commit)) {
			static_assert(std::is_default_constructible_v<T>,
				"WidgetCell<T> 需要 T 可默认构造：seqlock 双槽要预分配，读不到值时回落默认快照");
		}

		WidgetCell(const WidgetCell&) = delete;
		WidgetCell& operator=(const WidgetCell&) = delete;
		WidgetCell(WidgetCell&&) = delete;
		WidgetCell& operator=(WidgetCell&&) = delete;

		// 任意线程：只写 inbox + 发布版本号，不做任何 GUI 工作。
		void Store(const T& value) {
			storage_.Store(value);
			version_.fetch_add(1, std::memory_order_release);
		}

		// 场景线程帧首：把最新值提交进目标 Property。返回是否真的提交了。
		bool Commit() {
			const std::uint64_t version = version_.load(std::memory_order_acquire);
			if (version == committedVersion_) {
				return false;
			}
			T value{};
			if constexpr (detail::kAtomicCell<T>) {
				value = storage_.Load(lastRetries_);
			}
			else {
				bool success = false;
				value = storage_.Load(lastRetries_, lastCommitted_, success);
				if (!success) {
					// 读到一半连续撞写者：这一帧沿用旧快照，但**不推进版本**，
					// 下一帧还会再提交（否则会把这次写丢掉）。
					return false;
				}
			}
			lastCommitted_ = value;
			committedVersion_ = version;
			if (commit_) {
				commit_(value);
			}
			return true;
		}

		// 提交线程可读的统计（第 4 步验收用）。
		[[nodiscard]] unsigned LastRetries() const {
			return lastRetries_;
		}

		[[nodiscard]] const T& LastCommitted() const {
			return lastCommitted_;
		}

	private:
		CommitFn commit_;
		std::atomic<std::uint64_t> version_{ 0 };
		Storage storage_{};

		// 仅提交线程读写。
		T lastCommitted_{};
		std::uint64_t committedVersion_ = 0;
		unsigned lastRetries_ = 0;
	};

} // namespace ui

#endif  // FUSION_UI_CORE_WIDGET_CELL_HPP
