#ifndef FUSION_UI_CORE_HIT_INDEX_ASYNC_HPP
#define FUSION_UI_CORE_HIT_INDEX_ASYNC_HPP

// 命中索引异步发布（hit/4）：1 个 worker 线程（std::jthread）+ counting_semaphore 唤醒。
//
// 线程模型 / 分级（R15）：
//   - 小改动（动画/布局帧：脏条目 ≤ asyncDirtyThreshold，默认 256）→ 场景线程**同步**脏路径
//     复制 + 当帧原子换根（命中不落后一帧）；
//   - 结构大改（Rebuild 且控件数 > kStructuralAsyncThreshold，默认 512）或批量移动
//     （脏条目 > 阈值）→ 投递给 worker 异步构建；场景线程本帧不构建、只做 try_acquire/投递。
//   - worker 用自己私有的 QuadtreeHitIndex（独立 pmr 槽位）构建完整快照，再通过
//     QuadtreeHitIndex::PublishFromSnapshot 整段拷贝进主索引的空闲 pmr 槽并原子换根；
//     仅当主索引 gen 仍等于投递时的 baseGen 才发布，被同步发布抢先则丢弃并重试。
//   - 槽位不足（freeArenas.try_acquire 失败）→ 跳过本次 worker 发布并计 asyncSkipped。
//   - FUSION_HITINDEX_SYNC=1 强制全同步（A/B 对比用，不建 worker 线程）。
//   - Quiesce()：request_stop + 唤醒 + join（<2s），随后清空两个索引。

#include "fusion/ui/core/scene_graph.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <semaphore>
#include <thread>
#include <vector>

namespace fusion::ui {

	class HitIndexAsync {
	public:
		struct AsyncStats {
			std::uint64_t submitted = 0;
			std::uint64_t completed = 0;
			std::uint64_t stale = 0;
			std::uint64_t skipped = 0;
			std::uint64_t workerBuilds = 0;
			double lastWorkerBuildMs = 0.0;
			double maxWorkerBuildMs = 0.0;
			int inFlight = 0;
		};

		explicit HitIndexAsync(std::size_t arenaBufferBytes = QuadtreeHitIndex::kArenaBufferBytes,
			int asyncDirtyThreshold = 256, bool forceSync = false)
			: index_(arenaBufferBytes),
			  threshold_(asyncDirtyThreshold),
			  forceSync_(forceSync || EnvSync()) {
			if (!forceSync_) {
				workerIndex_ = std::make_unique<QuadtreeHitIndex>(arenaBufferBytes);
				worker_ = std::jthread([this](std::stop_token stopToken) { WorkerLoop(stopToken); });
			}
		}

		~HitIndexAsync() {
			Quiesce();
		}

		HitIndexAsync(const HitIndexAsync&) = delete;
		HitIndexAsync& operator=(const HitIndexAsync&) = delete;
		HitIndexAsync(HitIndexAsync&&) = delete;
		HitIndexAsync& operator=(HitIndexAsync&&) = delete;

		// 场景线程：小场景/结构未超阈值 → 同步 Rebuild（随后的 Publish 同步发布）；
		// 大场景 → 异步投递，本帧不构建。
		void Rebuild(const std::vector<UIComponent*>& components, const D2D1_RECT_F& viewport) {
			if (components.data() != lastComponentsData_ || components.size() != lastComponentsSize_) {
				components_ = components;
				lastComponentsData_ = components.data();
				lastComponentsSize_ = components.size();
			}
			viewport_ = viewport;
			if (forceSync_ || static_cast<int>(components.size()) <= kStructuralAsyncThreshold) {
				index_.Rebuild(components_, viewport_);
				stagingBaseGen_ = index_.CurrentGen();
				pendingAsync_ = false;
				return;
			}
			pendingAsync_ = true;
			if (!jobQueued_.load(std::memory_order_acquire) && SubmitJob(components_, viewport_)) {
				jobQueued_ = true;
			} else if (!jobQueued_.load(std::memory_order_acquire)) {
				// worker 队列满：本帧不构建（不阻塞帧），下一帧 Publish 再试。
				asyncStats_.skipped.fetch_add(1, std::memory_order_relaxed);
			}
		}

		// 强制同步重建（初始化/测试用，绕过异步阈值）。
		void RebuildSync(const std::vector<UIComponent*>& components, const D2D1_RECT_F& viewport) {
			components_ = components;
			viewport_ = viewport;
			index_.Rebuild(components_, viewport_);
			index_.Publish();
			stagingBaseGen_ = index_.CurrentGen();
			pendingAsync_ = false;
		}

		void Upsert(UIComponent* component) {
			if (!component) {
				return;
			}
			index_.Upsert(component);
			++dirtyCount_;
		}

		// 返回 true = 本帧确实发布了同步快照；false = 已投递异步 / 无改动 / 被跳过。
		bool Publish() {
			if (!forceSync_ && (pendingAsync_ || dirtyCount_ > threshold_)) {
				pendingAsync_ = true;
				if (!jobQueued_.load(std::memory_order_acquire)) {
					if (SubmitJob(components_, viewport_)) {
						jobQueued_ = true;
					} else {
						asyncStats_.skipped.fetch_add(1, std::memory_order_relaxed);
					}
				}
				dirtyCount_ = 0;
				return false;
			}
			if (stagingBaseGen_ != index_.CurrentGen()) {
				// 异步快照已抢先发布：staging 元数据失效，先按当前组件集合恢复 staging。
				index_.Rebuild(components_, viewport_);
				stagingBaseGen_ = index_.CurrentGen();
			}
			const bool published = index_.Publish();
			dirtyCount_ = 0;
			if (published) {
				stagingBaseGen_ = index_.CurrentGen();
			}
			return published;
		}

		// 等待 worker 空闲（测试/受控关闭用），最多 timeoutMs；返回是否已空闲。
		bool WaitIdle(int timeoutMs = 5000) {
			const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
			while (std::chrono::steady_clock::now() < deadline) {
				if (inFlight_.load(std::memory_order_acquire) == 0 && !HasReadyJob()) {
					return true;
				}
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			return inFlight_.load(std::memory_order_acquire) == 0 && !HasReadyJob();
		}

		// 关闭：停 worker（jthread request_stop + 唤醒 + join），然后清空索引。目标 <2s。
		void Quiesce() {
			if (worker_.joinable()) {
				worker_.request_stop();
				wake_.release();
				worker_.join();
			}
			for (auto& job : jobs_) {
				job.state.store(kJobFree, std::memory_order_release);
			}
			inFlight_.store(0, std::memory_order_release);
			index_.Quiesce();
			if (workerIndex_) {
				workerIndex_->Quiesce();
			}
		}

		// ---- 读端委托（任意线程）----
		[[nodiscard]] const QuadtreeHitIndex::HitSnapshot* AcquireSnapshot() const {
			return index_.AcquireSnapshot();
		}
		void ReleaseSnapshot(const QuadtreeHitIndex::HitSnapshot* snapshot) const {
			index_.ReleaseSnapshot(snapshot);
		}
		UIComponent* QueryTopHit(D2D1_POINT_2F point, ID2D1Factory1* factory) const {
			return index_.QueryTopHit(point, factory);
		}
		void GatherCandidates(D2D1_POINT_2F point, std::vector<UIComponent*>& out) const {
			index_.GatherCandidates(point, out);
		}
		bool ContainsBounds(const D2D1_RECT_F& bounds) const {
			return index_.ContainsBounds(bounds);
		}
		[[nodiscard]] std::uint64_t CurrentGen() const {
			return index_.CurrentGen();
		}
		[[nodiscard]] QuadtreeHitIndex::Stats HitIndexStats() const {
			return index_.HitIndexStats();
		}
		[[nodiscard]] bool ForceSync() const {
			return forceSync_;
		}
		// Quiesce 之后 worker 线程已 join（无残留线程）。
		[[nodiscard]] bool WorkerStopped() const {
			return !worker_.joinable();
		}
		[[nodiscard]] AsyncStats GetAsyncStats() const {
			AsyncStats stats;
			stats.submitted = asyncStats_.submitted.load(std::memory_order_acquire);
			stats.completed = asyncStats_.completed.load(std::memory_order_acquire);
			stats.stale = asyncStats_.stale.load(std::memory_order_acquire);
			stats.skipped = asyncStats_.skipped.load(std::memory_order_acquire);
			stats.workerBuilds = asyncStats_.workerBuilds.load(std::memory_order_acquire);
			stats.lastWorkerBuildMs = lastWorkerBuildMs_.load(std::memory_order_acquire);
			stats.maxWorkerBuildMs = maxWorkerBuildMs_.load(std::memory_order_acquire);
			stats.inFlight = inFlight_.load(std::memory_order_acquire);
			return stats;
		}

	private:
		enum : int {
			kJobFree = 0,
			kJobWriting = 1,
			kJobReady = 2,
			kJobBuilding = 3,
		};

		static constexpr int kStructuralAsyncThreshold = 512;

		struct Job {
			std::vector<UIComponent*> components;
			D2D1_RECT_F viewport{ D2D1::RectF() };
			std::uint64_t baseGen = 0;
			int retries = 0;
			std::atomic<int> state{ kJobFree };
		};

		static bool EnvSync() {
			const char* value = std::getenv("FUSION_HITINDEX_SYNC");
			return value != nullptr && value[0] == '1';
		}

		bool HasReadyJob() const {
			for (const auto& job : jobs_) {
				if (job.state.load(std::memory_order_acquire) == kJobReady) {
					return true;
				}
			}
			return false;
		}

		bool SubmitJob(const std::vector<UIComponent*>& components, const D2D1_RECT_F& viewport) {
			for (auto& job : jobs_) {
				int expected = kJobFree;
				if (!job.state.compare_exchange_strong(expected, kJobWriting, std::memory_order_acq_rel)) {
					continue;
				}
				job.components = components;
				job.viewport = viewport;
				job.baseGen = index_.CurrentGen();
				job.retries = 0;
				job.state.store(kJobReady, std::memory_order_release);
				inFlight_.fetch_add(1, std::memory_order_acq_rel);
				asyncStats_.submitted.fetch_add(1, std::memory_order_relaxed);
				wake_.release();
				return true;
			}
			return false;
		}

		void WorkerLoop(std::stop_token stopToken) {
			// worker 降一级优先级：大构建不与场景线程抢 CPU（帧 p99 证据）。
			SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
			while (!stopToken.stop_requested()) {
				wake_.acquire();
				if (stopToken.stop_requested()) {
					break;
				}
				for (auto& job : jobs_) {
					int expected = kJobReady;
					if (!job.state.compare_exchange_strong(expected, kJobBuilding, std::memory_order_acq_rel)) {
						continue;
					}
					const auto started = std::chrono::steady_clock::now();
					workerIndex_->Rebuild(job.components, job.viewport);
					const bool built = workerIndex_->Publish();
					const double buildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
					lastWorkerBuildMs_.store(buildMs, std::memory_order_release);
					double previousMax = maxWorkerBuildMs_.load(std::memory_order_relaxed);
					while (buildMs > previousMax && !maxWorkerBuildMs_.compare_exchange_weak(previousMax, buildMs)) {
					}
					asyncStats_.workerBuilds.fetch_add(1, std::memory_order_relaxed);

					bool accepted = false;
					if (built) {
						const auto* snapshot = workerIndex_->AcquireSnapshot();
						if (snapshot != nullptr) {
							accepted = index_.PublishFromSnapshot(*snapshot, job.baseGen);
							workerIndex_->ReleaseSnapshot(snapshot);
						}
					}
					job.state.store(kJobFree, std::memory_order_release);
					inFlight_.fetch_sub(1, std::memory_order_acq_rel);

					if (accepted) {
						asyncStats_.completed.fetch_add(1, std::memory_order_relaxed);
						jobQueued_ = false;
						pendingAsync_ = false;
					} else {
						asyncStats_.stale.fetch_add(1, std::memory_order_relaxed);
						// 期间有同步发布抢先：以新 gen 重投一次（最多 3 次），避免无限重试。
						if (!stopToken.stop_requested() && job.retries < 3) {
							++job.retries;
							int expectedFree = kJobFree;
							if (job.state.compare_exchange_strong(expectedFree, kJobWriting, std::memory_order_acq_rel)) {
								job.baseGen = index_.CurrentGen();
								job.state.store(kJobReady, std::memory_order_release);
								inFlight_.fetch_add(1, std::memory_order_acq_rel);
								wake_.release();
							}
						} else {
							jobQueued_ = false;
							pendingAsync_ = false;
						}
					}
					break;
				}
			}
		}

		QuadtreeHitIndex index_;
		std::unique_ptr<QuadtreeHitIndex> workerIndex_;
		int threshold_ = 256;
		bool forceSync_ = false;

		std::vector<UIComponent*> components_;
		const void* lastComponentsData_ = nullptr;
		std::size_t lastComponentsSize_ = 0;
		D2D1_RECT_F viewport_{ D2D1::RectF() };
		int dirtyCount_ = 0;
		std::uint64_t stagingBaseGen_ = 0;
		std::atomic<bool> pendingAsync_{ false };
		std::atomic<bool> jobQueued_{ false };

		std::array<Job, 2> jobs_{};
		std::counting_semaphore<2> wake_{ 0 };
		std::jthread worker_;
		std::atomic<int> inFlight_{ 0 };

		struct AsyncCounters {
			std::atomic<std::uint64_t> submitted{ 0 };
			std::atomic<std::uint64_t> completed{ 0 };
			std::atomic<std::uint64_t> stale{ 0 };
			std::atomic<std::uint64_t> skipped{ 0 };
			std::atomic<std::uint64_t> workerBuilds{ 0 };
		} asyncStats_;
		std::atomic<double> lastWorkerBuildMs_{ 0.0 };
		std::atomic<double> maxWorkerBuildMs_{ 0.0 };
	};

} // namespace fusion::ui

#endif  // FUSION_UI_CORE_HIT_INDEX_ASYNC_HPP
