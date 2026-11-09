#pragma once

// 场景图层：四叉树命中索引 + 三条 lane（左卡片 / 右卡片 / 浮动）的组件图。

#include "ui/components/knob.hpp"
#include "utils/aver.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <memory_resource>
#include <new>
#include <optional>
#include <semaphore>
#include <thread>
#include <unordered_map>
#include <vector>

namespace fusion::ui {

	// ==================== QuadtreeHitIndex（读写并行 MVP）====================
	// 计划见 docs/HIT_TEST_QUADTREE.md §9 阶段 B。当前是 MVP：
	//   - 写者（场景/渲染线程，唯一）维护 staging 树（Rebuild/Upsert 改它）；
	//   - Publish() 把 staging 树**深拷贝**进固定池里的一个槽位（该槽位的 pmr 容器），
	//     构造不可变 HitSnapshot，然后 published_.store(release) 原子换根；gen++。
	//     深拷贝是 MVP 的 TODO 点，下一提交换成「不可变节点 + 路径复制」。
	//   - 读者（任意线程）AcquireSnapshot() 拿到 pinned 快照，查询完 ReleaseSnapshot()
	//     归还；查询期间写者动不了这个槽位，读写真并行。
	//   - 内存：K=4 个槽位，每个槽位一块固定 std::byte 缓冲（4MB）+ std::pmr::
	//     monotonic_buffer_resource（上游 null_memory_resource，耗尽即失败，不向系统
	//     无限要内存）+ 该 resource 上的 std::pmr::vector。freeArenas 计数信号量管槽位
	//     归属（写者一个发布周期取一个 token，槽位退休且最后一个读者退出时归还）；
	//     不做 GC/RCU/epoch 回收、不用 atomic<shared_ptr>、不做逐对象引用计数。
	//   - 槽位复用协议：写者独占期把槽位 epoch 置奇数 → 整块重置 pmr 缓冲 → 深拷贝 →
	//     epoch 置偶数 → 换根 → 退休旧槽位。读者 pin 前/后各校验一次 epoch + published_
	//     指针，任何交叉都只会让读者重试（staleDropped++），不会读到半成品。
	//   - 读端拿不到快照（极端竞争，读者应等待下一轮）时不会阻塞写者；写者拿不到槽位
	//     token 时跳过本次发布（asyncSkipped++），当帧继续用旧快照。
	// ==================== QuadtreeHitIndex 结束 ====================

	class QuadtreeHitIndex {
	public:
		// 固定槽位环大小：K 个快照，每个槽位一块固定 pmr 缓冲（不含正在构建的那个）。
		static constexpr int kArenaCount = 4;
		static constexpr int kNoZ = (std::numeric_limits<int>::min)();

		struct Config {
			int maxItems = 8;
			int maxDepth = 6;
			float minCellExtent = 24.0f;
		};

		// 快照里的可命中条目：组件 + 入索引的 AABB（R15：VisualBounds）+ z。
		// 按节点分段存放，段内 z 降序（与旧版节点 items 的顺序一致）。
		struct Entry {
			UIComponent* component = nullptr;
			D2D1_RECT_F bounds{ D2D1::RectF() };
			int zIndex = 0;
		};

		// 快照节点：发布后不可变。children 是 nodes 数组下标（-1 = 无），
		// itemBegin/itemCount 指向 entries 数组里属于本节点的那一段。
		struct Node {
			D2D1_RECT_F bounds{ D2D1::RectF() };
			D2D1_RECT_F subtreeBounds{ D2D1::RectF() };
			std::array<int, 4> children{ -1, -1, -1, -1 };
			int itemBegin = 0;
			int itemCount = 0;
			int depth = 0;
			int subtreeCount = 0;
			int subtreeMaxZ = kNoZ;
		};

		// 每个快照槽的固定内存预算：std::pmr::monotonic_buffer_resource 绑定这块缓冲，
		// 上游用 null_memory_resource —— 缓冲耗尽时分配失败（bad_alloc）→ Publish 跳过本帧，
		// 绝不向系统无限要内存。
		static constexpr std::size_t kArenaBufferBytes = 4 * 1024 * 1024;

		// 只做计数/转发的 memory_resource 包装（不是自研 arena）：真正的分配器是 std::pmr
		// 的 monotonic_buffer_resource，这里只记录高水位字节，供 arenaBytes 诊断使用。
		class CountingResource final : public std::pmr::memory_resource {
		public:
			explicit CountingResource(std::pmr::memory_resource* upstream) : upstream_(upstream) {}

			[[nodiscard]] std::size_t Used() const {
				return used_;
			}

			void ResetUsed() {
				used_ = 0;
			}

		private:
			void* do_allocate(std::size_t bytes, std::size_t alignment) override {
				void* pointer = upstream_->allocate(bytes, alignment);
				used_ += bytes;
				return pointer;
			}

			void do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) override {
				upstream_->deallocate(pointer, bytes, alignment);
			}

			[[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
				return this == &other;
			}

			std::pmr::memory_resource* upstream_ = nullptr;
			std::size_t used_ = 0;
		};

		// 已发布快照：读者拿到的全部是只读字段（除固定池的 arena/slot 归属信息）。
		struct HitSnapshot {
			const Node* nodes = nullptr;
			const Entry* entries = nullptr;
			int nodeCount = 0;
			int entryCount = 0;
			D2D1_RECT_F rootBounds{ D2D1::RectF() };
			Config config{};
			std::uint64_t gen = 0;
			// 该快照的存储来自哪个槽位的 pmr resource（诊断/验收用）。
			std::pmr::memory_resource* arena = nullptr;
			// 固定池槽位号：在池构造时写一次，之后永不改写。读者必须在 epoch 校验前
			// 读它，所以它不能和快照内容一起被复用改写。
			int slot = -1;
		};

		struct Stats {
			std::uint64_t publishCount = 0;
			std::uint64_t arenaBytes = 0;
			std::uint64_t arenaCapacity = 0;
			std::uint64_t compactions = 0;
			std::uint64_t asyncSkipped = 0;
			std::uint64_t staleDropped = 0;
			std::uint64_t bufferExhausted = 0;
			std::uint64_t gen = 0;
			// 诊断：固定池现场（读者线程读的是原子状态，仅用于验收/日志）。
			int permits = 0;
			int freeSlots = 0;
			int retiredSlots = 0;
			int buildingSlots = 0;
			int activeReaders = 0;
		};

		explicit QuadtreeHitIndex(std::size_t arenaBufferBytes = kArenaBufferBytes) {
			for (int i = 0; i < kArenaCount; ++i) {
				slots_[i] = std::make_unique<Slot>((std::max)(arenaBufferBytes, std::size_t{ 64 * 1024 }));
				slots_[i]->snapshot.slot = i;
			}
		}

		// ---- 写端（只允许场景线程；staging 树不是线程安全的）----

		void Clear() {
			for (auto& node : buildNodes_) {
				node.items.clear();
			}
			buildNodes_.clear();
			buildEntries_.clear();
			buildRootBounds_ = D2D1::RectF();
			buildConfig_ = Config{};
			stagingDirty_ = true;
		}

		void Rebuild(const std::vector<UIComponent*>& components, const D2D1_RECT_F& viewport) {
			Clear();
			std::vector<UIComponent*> active;
			active.reserve(components.size());
			for (auto* component : components) {
				if (component && IsHittable(component)) {
					active.push_back(component);
				}
			}
			if (active.empty()) {
				return;
			}

			buildRootBounds_ = ComputeRootBounds(active, viewport);
			buildConfig_ = ComputeConfig(active, buildRootBounds_);
			buildNodes_.reserve((std::max)(static_cast<std::size_t>(1), active.size() * 2));
			buildNodes_.push_back(MakeBuildNode(buildRootBounds_, -1, 0, 0));
			for (auto* component : active) {
				Insert(component, MakeBuildEntry(component));
			}
		}

		void Upsert(UIComponent* component) {
			if (!component) {
				return;
			}
			const BuildEntry latest = MakeBuildEntry(component);
			auto existing = buildEntries_.find(component);
			if (!latest.active) {
				if (existing != buildEntries_.end() && existing->second.active) {
					Remove(component);
				}
				buildEntries_[component] = latest;
				stagingDirty_ = true;
				return;
			}
			if (buildNodes_.empty()) {
				return;
			}
			if (existing == buildEntries_.end() || !existing->second.active) {
				Insert(component, latest);
				return;
			}
			if (SameEntry(existing->second, latest)) {
				return;
			}
			Remove(component);
			Insert(component, latest);
		}

		// 把 staging 树深拷贝进 arena 并原子换根。返回 false = 本帧跳过（没有 arena token）。
		// 唯一写 published_ 的地方。gen 只在发布成功时 +1。
		bool Publish() {
			if (!stagingDirty_) {
				return false;
			}
			bool acquired = freeArenas_.try_acquire();
			for (int attempt = 0; !acquired && attempt < kPublishSpinAttempts; ++attempt) {
				std::this_thread::yield();
				acquired = freeArenas_.try_acquire();
			}
			if (!acquired) {
				asyncSkipped_.fetch_add(1, std::memory_order_relaxed);
				return false;
			}
			permitMirror_.fetch_sub(1, std::memory_order_relaxed);

			int slotIndex = -1;
			// 先找 Free；没有再回收「已退休且没有读者 pin」的槽位（读者与写者的交接可能
			// 互相错过一次检查，写者自己回收可以保证 token 不被永久卡住）。
			for (int pass = 0; pass < 2 && slotIndex < 0; ++pass) {
				for (int i = 0; i < kArenaCount; ++i) {
					if (i == publishedSlot_) {
						continue;
					}
					if (pass == 1 && slots_[i]->readers.load(std::memory_order_acquire) != 0) {
						continue;
					}
					int expected = (pass == 0) ? kSlotFree : kSlotRetired;
					if (slots_[i]->state.compare_exchange_strong(expected, kSlotBuilding, std::memory_order_acq_rel)) {
						slotIndex = i;
						break;
					}
				}
			}
			aver::verify(slotIndex >= 0, "QuadtreeHitIndex::Publish：拿到 arena token 却找不到空闲槽位（token 账不平）");
			if (slotIndex < 0) {
				ReleasePermit();
				asyncSkipped_.fetch_add(1, std::memory_order_relaxed);
				return false;
			}

			Slot& slot = *slots_[slotIndex];
			// 奇数 epoch = 写者独占期：任何持有旧指针的读者都会在校验时失败并重试。
			slot.epoch.fetch_add(1, std::memory_order_acq_rel);
			if (slot.resource.Used() > 0) {
				compactions_.fetch_add(1, std::memory_order_relaxed);
			}
			// 整块重置（不是逐对象回收）：先断掉 pmr 容器对旧块的引用，再 release 缓冲。
			ResetSlotStorage(slot);
			try {
				FillSnapshot(slot);
			} catch (const std::bad_alloc&) {
				// 固定缓冲耗尽：本帧跳过发布，继续用旧快照（不向系统要更多内存）。
				bufferExhausted_.fetch_add(1, std::memory_order_relaxed);
				ResetSlotStorage(slot);
				slot.epoch.fetch_add(1, std::memory_order_acq_rel);
				slot.state.store(kSlotFree, std::memory_order_release);
				ReleasePermit();
				asyncSkipped_.fetch_add(1, std::memory_order_relaxed);
				return false;
			}
			slot.epoch.fetch_add(1, std::memory_order_acq_rel);

			const int previous = publishedSlot_;
			published_.store(&slot.snapshot, std::memory_order_release);
			publishedSlot_ = slotIndex;
			slot.state.store(kSlotPublished, std::memory_order_release);
			publishCount_.fetch_add(1, std::memory_order_relaxed);
			gen_.store(slot.snapshot.gen, std::memory_order_release);
			if (previous >= 0) {
				RetireSlot(previous);
			}
			arenaBytes_.store(TotalArenaBytes(), std::memory_order_release);
			arenaCapacity_.store(TotalArenaCapacity(), std::memory_order_release);
			stagingDirty_ = false;
			return true;
		}

		// 只在确定没有并发读者时调用（宿主销毁/场景清空）。拿满 K 个 token 证明无读者。
		void Quiesce() {
			int acquired = 0;
			for (; acquired < kArenaCount; ++acquired) {
				bool got = freeArenas_.try_acquire();
				for (int attempt = 0; !got && attempt < kPublishSpinAttempts; ++attempt) {
					std::this_thread::yield();
					got = freeArenas_.try_acquire();
				}
				if (!got) {
					break;
				}
			}
			if (acquired == kArenaCount) {
				permitMirror_.store(0, std::memory_order_relaxed);
				published_.store(nullptr, std::memory_order_release);
				publishedSlot_ = -1;
				for (auto& slotPointer : slots_) {
					Slot& slot = *slotPointer;
					slot.epoch.fetch_add(1, std::memory_order_acq_rel);
					ResetSlotStorage(slot);
					slot.snapshot.nodes = nullptr;
					slot.snapshot.entries = nullptr;
					slot.snapshot.nodeCount = 0;
					slot.snapshot.entryCount = 0;
					slot.snapshot.gen = 0;
					slot.state.store(kSlotFree, std::memory_order_release);
					slot.epoch.fetch_add(1, std::memory_order_acq_rel);
				}
				arenaBytes_.store(TotalArenaBytes(), std::memory_order_release);
				arenaCapacity_.store(TotalArenaCapacity(), std::memory_order_release);
				for (int i = 0; i < kArenaCount; ++i) {
					ReleasePermit();
				}
			} else {
				for (int i = 0; i < acquired; ++i) {
					ReleasePermit();
				}
			}
			Clear();
		}

		// ---- 读端（任意线程；查询只读 pinned 快照，零分配）----

		[[nodiscard]] const HitSnapshot* AcquireSnapshot() const {
			for (;;) {
				const HitSnapshot* snapshot = published_.load(std::memory_order_acquire);
				if (!snapshot) {
					return nullptr;
				}
				const int slotIndex = snapshot->slot;
				if (slotIndex < 0 || slotIndex >= kArenaCount) {
					return nullptr;
				}
				const std::uint64_t epoch = slots_[slotIndex]->epoch.load(std::memory_order_acquire);
				if ((epoch & 1ULL) != 0) {
					// 写者正在该槽位构建（只可能是我们手里这个指针已经过期的短暂窗口）。
					staleDropped_.fetch_add(1, std::memory_order_relaxed);
					continue;
				}
				slots_[slotIndex]->readers.fetch_add(1, std::memory_order_acq_rel);
				// pin 之后重新校验：epoch 没动 + published_ 还是同一个快照，才允许读内容。
				if (slots_[slotIndex]->epoch.load(std::memory_order_acquire) == epoch
					&& published_.load(std::memory_order_acquire) == snapshot) {
					return snapshot;
				}
				ReleaseReaderPin(slotIndex);
				staleDropped_.fetch_add(1, std::memory_order_relaxed);
			}
		}

		// 归还一次 pin：最后一个读者退出且槽位已退休时把 arena token 还回环里。
		// 取得/校验失败与正常 ReleaseSnapshot 都必须走这里，否则退休槽位会永久卡住。
		void ReleaseReaderPin(int slotIndex) const {
			if (slots_[slotIndex]->readers.fetch_sub(1, std::memory_order_acq_rel) != 1) {
				return;
			}
			int expected = kSlotRetired;
			if (slots_[slotIndex]->state.compare_exchange_strong(expected, kSlotFree, std::memory_order_acq_rel)) {
				ReleasePermit();
			}
		}

		void ReleaseSnapshot(const HitSnapshot* snapshot) const {
			if (!snapshot) {
				return;
			}
			const int slotIndex = snapshot->slot;
			if (slotIndex < 0 || slotIndex >= kArenaCount) {
				return;
			}
			ReleaseReaderPin(slotIndex);
		}

		bool ContainsBounds(const D2D1_RECT_F& bounds) const {
			const HitSnapshot* snapshot = AcquireSnapshot();
			bool contained = false;
			if (snapshot && snapshot->nodes != nullptr && RectValid(bounds)) {
				contained = bounds.left >= snapshot->rootBounds.left
					&& bounds.top >= snapshot->rootBounds.top
					&& bounds.right <= snapshot->rootBounds.right
					&& bounds.bottom <= snapshot->rootBounds.bottom;
			}
			ReleaseSnapshot(snapshot);
			return contained;
		}

		UIComponent* QueryTopHit(D2D1_POINT_2F point, ID2D1Factory1* factory) const {
			const HitSnapshot* snapshot = AcquireSnapshot();
			UIComponent* best = QueryTopHitIn(snapshot, point, factory);
			ReleaseSnapshot(snapshot);
			return best;
		}

		// 只读查询一个已 pin 的快照（诊断/验收用；调用方必须保证查询发生在 pin 期间，
		// 且随后 ReleaseSnapshot）。用于验证「读者持 token 时写者发布/compaction 不改其快照」。
		static UIComponent* QuerySnapshot(const HitSnapshot* snapshot, D2D1_POINT_2F point, ID2D1Factory1* factory = nullptr) {
			return QueryTopHitIn(snapshot, point, factory);
		}

		void GatherCandidates(D2D1_POINT_2F point, std::vector<UIComponent*>& out) const {
			out.clear();
			const HitSnapshot* snapshot = AcquireSnapshot();
			if (!snapshot || snapshot->nodes == nullptr || snapshot->nodeCount <= 0
				|| !UIComponent::PointInRect(snapshot->rootBounds, point)) {
				ReleaseSnapshot(snapshot);
				return;
			}
			// 按几何包含关系下探（不再用 morton 量化）：点正好落在象限分界线上时，
			// 两个子节点都包含该点，两个都要看；否则只看唯一包含它的那个。
			// subtreeBounds/subtreeCount 剪枝保证常规划访问量仍是 O(depth)。
			std::array<int, kTraversalStack> stack{};
			int stackSize = 0;
			int visited = 0;
			stack[stackSize++] = 0;
			while (stackSize > 0) {
				if (++visited > kMaxNodeVisits) {
					// 病态点（每一层都精确落在分界线上）才可能走到这里：退回线性扫描保证不漏。
					out.clear();
					if (snapshot->entries) {
						for (int i = 0; i < snapshot->entryCount; ++i) {
							const Entry& entry = snapshot->entries[i];
							if (entry.component && UIComponent::PointInRect(entry.bounds, point)) {
								out.push_back(entry.component);
							}
						}
					}
					ReleaseSnapshot(snapshot);
					return;
				}
				const int nodeIndex = stack[--stackSize];
				const Node& node = snapshot->nodes[nodeIndex];
				if (node.subtreeCount <= 0 || !RectContains(node.subtreeBounds, point)) {
					continue;
				}
				for (int k = 0; k < node.itemCount; ++k) {
					const Entry& entry = snapshot->entries[node.itemBegin + k];
					if (entry.component && UIComponent::PointInRect(entry.bounds, point)) {
						out.push_back(entry.component);
					}
				}
				if (node.depth >= snapshot->config.maxDepth) {
					continue;
				}
				for (int slot = 3; slot >= 0; --slot) {
					const int childIndex = node.children[slot];
					if (childIndex < 0 || childIndex >= snapshot->nodeCount) {
						continue;
					}
					const Node& child = snapshot->nodes[childIndex];
					if (child.subtreeCount <= 0
						|| !UIComponent::PointInRect(child.bounds, point)
						|| !RectContains(child.subtreeBounds, point)) {
						continue;
					}
					if (stackSize < kTraversalStack) {
						stack[stackSize++] = childIndex;
					}
				}
			}
			ReleaseSnapshot(snapshot);
		}

		[[nodiscard]] Stats HitIndexStats() const {
			Stats stats;
			stats.publishCount = publishCount_.load(std::memory_order_acquire);
			stats.arenaBytes = arenaBytes_.load(std::memory_order_acquire);
			stats.arenaCapacity = arenaCapacity_.load(std::memory_order_acquire);
			stats.compactions = compactions_.load(std::memory_order_acquire);
			stats.asyncSkipped = asyncSkipped_.load(std::memory_order_acquire);
			stats.staleDropped = staleDropped_.load(std::memory_order_acquire);
			stats.bufferExhausted = bufferExhausted_.load(std::memory_order_acquire);
			stats.gen = gen_.load(std::memory_order_acquire);
			stats.permits = permitMirror_.load(std::memory_order_relaxed);
			for (const auto& slot : slots_) {
				switch (slot->state.load(std::memory_order_acquire)) {
				case kSlotFree:
					++stats.freeSlots;
					break;
				case kSlotBuilding:
					++stats.buildingSlots;
					break;
				case kSlotRetired:
					++stats.retiredSlots;
					break;
				default:
					break;
				}
				stats.activeReaders += static_cast<int>(slot->readers.load(std::memory_order_relaxed));
			}
			return stats;
		}

		[[nodiscard]] std::uint64_t CurrentGen() const {
			return gen_.load(std::memory_order_acquire);
		}

	private:
		enum : int {
			kSlotFree = 0,
			kSlotBuilding = 1,
			kSlotPublished = 2,
			kSlotRetired = 3,
		};

		// 写者短自旋：K=4 的环在 8 个持续读者下，单个瞬间三个候选槽位可能都被 pin；
		// 自旋几次（µs 级）等读者退出即可，拿不到才跳过本帧（R1 帧预算优先）。
		static constexpr int kPublishSpinAttempts = 64;
		// 读端 DFS 的栈深/访问上限：常规点 O(depth)，精确落在分界线上的病态点退回线性扫描。
		static constexpr int kTraversalStack = 64;
		static constexpr int kMaxNodeVisits = 2048;

		// 固定池槽位：一块固定 std::byte 缓冲 + std::pmr::monotonic_buffer_resource
		// （上游 null_memory_resource，耗尽即失败）+ 该 resource 上的 pmr 容器。
		// 写者独占期间整块重置后重建（compaction），不逐对象回收。
		//
		// 容器用 optional 包住：重置顺序必须是「先析构容器（含 MSVC 的 _Container_proxy），
		// 再重建 resource，最后重新构造容器」——否则旧容器会握着旧 resource 代理指针，
		// 与重建后的缓冲重叠（Debug 迭代器校验会直接崩）。
		struct Slot {
			explicit Slot(std::size_t bufferBytes)
				: buffer(bufferBytes),
				  monotonic(buffer.data(), buffer.size(), std::pmr::null_memory_resource()),
				  resource(&monotonic) {
				snapshot.arena = &resource;
				nodes.emplace(&resource);
				entries.emplace(&resource);
			}

			std::vector<std::byte> buffer;
			std::pmr::monotonic_buffer_resource monotonic;
			CountingResource resource;
			std::optional<std::pmr::vector<Node>> nodes;
			std::optional<std::pmr::vector<Entry>> entries;
			HitSnapshot snapshot;
			std::atomic<int> state{ kSlotFree };
			std::atomic<std::uint32_t> readers{ 0 };
			std::atomic<std::uint64_t> epoch{ 0 };
		};

		// staging 树（写者私有）：节点里用 vector 存条目，发布时才压平成快照数组。
		struct BuildEntry {
			D2D1_RECT_F bounds{ D2D1::RectF() };
			int zIndex = 0;
			int nodeIndex = -1;
			bool active = false;
		};

		struct BuildNode {
			D2D1_RECT_F bounds{ D2D1::RectF() };
			D2D1_RECT_F subtreeBounds{ D2D1::RectF() };
			std::array<int, 4> children{ -1, -1, -1, -1 };
			std::vector<UIComponent*> items;
			int parent = -1;
			int depth = 0;
			int subtreeMaxZ = kNoZ;
			int subtreeCount = 0;
			std::uint64_t mortonPrefix = 0;
		};

		void RetireSlot(int slotIndex) {
			Slot& slot = *slots_[slotIndex];
			slot.state.store(kSlotRetired, std::memory_order_release);
			if (slot.readers.load(std::memory_order_acquire) == 0) {
				int expected = kSlotRetired;
				if (slot.state.compare_exchange_strong(expected, kSlotFree, std::memory_order_acq_rel)) {
					ReleasePermit();
				}
			}
		}

		// freeArenas_ 的镜像计数（仅诊断，验证 token 账不丢）。
		void ReleasePermit() const {
			permitMirror_.fetch_add(1, std::memory_order_relaxed);
			freeArenas_.release();
		}

		// 槽位独占期的整块 compaction：先析构 pmr 容器（连同 MSVC 的容器代理），再重建
		// monotonic_buffer_resource（实测 release() 只回收上游块、不回卷外部初始缓冲，
		// 所以用「析构 + placement new」回到构造后状态），最后重新构造空容器并清计数。
		static void ResetSlotStorage(Slot& slot) {
			slot.nodes.reset();
			slot.entries.reset();
			slot.monotonic.~monotonic_buffer_resource();
			::new (static_cast<void*>(&slot.monotonic)) std::pmr::monotonic_buffer_resource(
				slot.buffer.data(), slot.buffer.size(), std::pmr::null_memory_resource());
			slot.resource.ResetUsed();
			slot.nodes.emplace(&slot.resource);
			slot.entries.emplace(&slot.resource);
		}

		std::uint64_t TotalArenaBytes() const {
			std::uint64_t total = 0;
			for (const auto& slot : slots_) {
				total += static_cast<std::uint64_t>(slot->resource.Used());
			}
			return total;
		}

		std::uint64_t TotalArenaCapacity() const {
			std::uint64_t total = 0;
			for (const auto& slot : slots_) {
				total += static_cast<std::uint64_t>(slot->buffer.size());
			}
			return total;
		}

		// 把 staging 树深拷贝进槽位的 pmr 容器（resource 已在 Publish 里 release 过）。
		// TODO（下一提交）：改成不可变节点 + 路径复制，只复制脏路径，O(depth × 脏路径数)。
		void FillSnapshot(Slot& slot) {
			HitSnapshot& snapshot = slot.snapshot;
			const int nodeCount = static_cast<int>(buildNodes_.size());
			int entryCount = 0;
			for (const auto& node : buildNodes_) {
				for (auto* component : node.items) {
					auto entry = buildEntries_.find(component);
					if (entry != buildEntries_.end() && entry->second.active) {
						++entryCount;
					}
				}
			}

			snapshot.nodes = nullptr;
			snapshot.entries = nullptr;
			snapshot.nodeCount = 0;
			snapshot.entryCount = 0;
			snapshot.rootBounds = buildRootBounds_;
			snapshot.config = buildConfig_;
			snapshot.gen = gen_.load(std::memory_order_relaxed) + 1;
			if (nodeCount <= 0) {
				return;
			}

			slot.nodes->reserve(static_cast<std::size_t>(nodeCount));
			slot.entries->reserve(static_cast<std::size_t>(entryCount));
			for (int i = 0; i < nodeCount; ++i) {
				const BuildNode& source = buildNodes_[static_cast<std::size_t>(i)];
				Node target;
				target.bounds = source.bounds;
				target.children = source.children;
				target.depth = source.depth;
				target.itemBegin = static_cast<int>(slot.entries->size());
				for (auto* component : source.items) {
					auto entry = buildEntries_.find(component);
					if (entry == buildEntries_.end() || !entry->second.active) {
						continue;
					}
					slot.entries->push_back(Entry{ component, entry->second.bounds, entry->second.zIndex });
				}
				target.itemCount = static_cast<int>(slot.entries->size()) - target.itemBegin;
				slot.nodes->push_back(target);
			}
			// 子节点下标恒大于父节点（EnsureChildren 后 push），倒序一次就能自底向上重算
			// subtree*。不信任 staging 的「只扩不缩」缓存，快照里永远是最紧凑的值。
			for (int i = nodeCount - 1; i >= 0; --i) {
				Node& target = (*slot.nodes)[static_cast<std::size_t>(i)];
				D2D1_RECT_F merged = EmptyRect();
				int maxZ = kNoZ;
				int subtreeCount = target.itemCount;
				for (int k = 0; k < target.itemCount; ++k) {
					const Entry& entry = (*slot.entries)[static_cast<std::size_t>(target.itemBegin + k)];
					merged = MergeRect(merged, entry.bounds);
					maxZ = (std::max)(maxZ, entry.zIndex);
				}
				for (int childIndex : target.children) {
					if (childIndex < 0 || childIndex >= nodeCount) {
						continue;
					}
					const Node& child = (*slot.nodes)[static_cast<std::size_t>(childIndex)];
					if (child.subtreeCount <= 0) {
						continue;
					}
					merged = MergeRect(merged, child.subtreeBounds);
					maxZ = (std::max)(maxZ, child.subtreeMaxZ);
					subtreeCount += child.subtreeCount;
				}
				target.subtreeBounds = merged;
				target.subtreeMaxZ = maxZ;
				target.subtreeCount = subtreeCount;
			}
			snapshot.nodes = slot.nodes->data();
			snapshot.entries = slot.entries->data();
			snapshot.nodeCount = nodeCount;
			snapshot.entryCount = static_cast<int>(slot.entries->size());
		}

		// 快照查询：按几何包含关系 DFS（见 GatherCandidates 的说明），按 subtreeMaxZ/bestZ
		// 剪枝，条目段内 z 降序。点落在分界线时两个子节点都要看，所以不用 morton 单路径。
		static UIComponent* QueryTopHitIn(const HitSnapshot* snapshot, D2D1_POINT_2F point, ID2D1Factory1* factory) {
			if (!snapshot || !snapshot->nodes || snapshot->nodeCount <= 0
				|| !UIComponent::PointInRect(snapshot->rootBounds, point)) {
				return nullptr;
			}
			int bestZ = kNoZ;
			UIComponent* best = nullptr;
			std::array<int, kTraversalStack> stack{};
			int stackSize = 0;
			int visited = 0;
			stack[stackSize++] = 0;
			while (stackSize > 0) {
				if (++visited > kMaxNodeVisits) {
					return LinearScan(snapshot, point, factory);
				}
				const int nodeIndex = stack[--stackSize];
				const Node& node = snapshot->nodes[nodeIndex];
				if (node.subtreeCount <= 0 || node.subtreeMaxZ <= bestZ) {
					continue;
				}
				if (!UIComponent::PointInRect(node.bounds, point) || !RectContains(node.subtreeBounds, point)) {
					continue;
				}
				for (int k = 0; k < node.itemCount; ++k) {
					const Entry& entry = snapshot->entries[node.itemBegin + k];
					if (entry.zIndex <= bestZ) {
						break;
					}
					if (!entry.component || !UIComponent::PointInRect(entry.bounds, point)) {
						continue;
					}
					if (entry.component->HitTest(factory, point)) {
						best = entry.component;
						bestZ = entry.zIndex;
						break;
					}
				}
				if (node.depth >= snapshot->config.maxDepth) {
					continue;
				}
				for (int slot = 3; slot >= 0; --slot) {
					const int childIndex = node.children[slot];
					if (childIndex < 0 || childIndex >= snapshot->nodeCount) {
						continue;
					}
					const Node& child = snapshot->nodes[childIndex];
					if (child.subtreeCount <= 0 || child.subtreeMaxZ <= bestZ
						|| !UIComponent::PointInRect(child.bounds, point)
						|| !RectContains(child.subtreeBounds, point)) {
						continue;
					}
					if (stackSize < kTraversalStack) {
						stack[stackSize++] = childIndex;
					}
				}
			}
			return best;
		}

		// 病态分界点（访问上限）时的兜底：直接扫全部条目，保证结果与暴力遍历一致。
		static UIComponent* LinearScan(const HitSnapshot* snapshot, D2D1_POINT_2F point, ID2D1Factory1* factory) {
			int bestZ = kNoZ;
			UIComponent* best = nullptr;
			for (int i = 0; i < snapshot->entryCount; ++i) {
				const Entry& entry = snapshot->entries[i];
				if (entry.zIndex <= bestZ || !entry.component || !UIComponent::PointInRect(entry.bounds, point)) {
					continue;
				}
				if (entry.component->HitTest(factory, point)) {
					best = entry.component;
					bestZ = entry.zIndex;
				}
			}
			return best;
		}

		static bool IsHittable(const UIComponent* component) {
			return component && component->Visible() && component->Enabled() && component->ZIndex() > 0 && RectValid(component->Bounds());
		}

		static bool RectValid(const D2D1_RECT_F& rect) {
			return rect.right > rect.left && rect.bottom > rect.top;
		}

		static bool RectContains(const D2D1_RECT_F& rect, D2D1_POINT_2F point) {
			return RectValid(rect) && UIComponent::PointInRect(rect, point);
		}

		static bool SameEntry(const BuildEntry& lhs, const BuildEntry& rhs) {
			return lhs.active == rhs.active
				&& lhs.zIndex == rhs.zIndex
				&& lhs.bounds.left == rhs.bounds.left
				&& lhs.bounds.top == rhs.bounds.top
				&& lhs.bounds.right == rhs.bounds.right
				&& lhs.bounds.bottom == rhs.bounds.bottom;
		}

		static D2D1_RECT_F EmptyRect() {
			return D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
		}

		static D2D1_RECT_F MergeRect(const D2D1_RECT_F& lhs, const D2D1_RECT_F& rhs) {
			if (!RectValid(lhs)) {
				return rhs;
			}
			if (!RectValid(rhs)) {
				return lhs;
			}
			return detail::UnionRect(lhs, rhs);
		}

		static BuildEntry MakeBuildEntry(const UIComponent* component) {
			BuildEntry entry;
			// R15：用视觉变换后的 AABB 入索引（HitTest 再做精确逆变换判定）。
			entry.bounds = component->VisualBounds();
			entry.zIndex = component->ZIndex();
			entry.active = IsHittable(component);
			return entry;
		}

		BuildNode MakeBuildNode(const D2D1_RECT_F& bounds, int parent, int depth, std::uint64_t mortonPrefix) const {
			BuildNode node;
			node.bounds = bounds;
			node.parent = parent;
			node.depth = depth;
			node.mortonPrefix = mortonPrefix;
			return node;
		}

		D2D1_RECT_F ComputeRootBounds(const std::vector<UIComponent*>& components, const D2D1_RECT_F& viewport) const {
			D2D1_RECT_F merged = RectValid(viewport) ? viewport : EmptyRect();
			for (auto* component : components) {
				merged = MergeRect(merged, component->Bounds());
			}
			const float width = (std::max)(1.0f, merged.right - merged.left);
			const float height = (std::max)(1.0f, merged.bottom - merged.top);
			const float extent = (std::max)(width, height);
			const float padding = (std::max)(96.0f, extent * 0.35f);
			const float paddedExtent = extent + padding * 2.0f;
			const float centerX = (merged.left + merged.right) * 0.5f;
			const float centerY = (merged.top + merged.bottom) * 0.5f;
			return D2D1::RectF(centerX - paddedExtent * 0.5f, centerY - paddedExtent * 0.5f, centerX + paddedExtent * 0.5f, centerY + paddedExtent * 0.5f);
		}

		Config ComputeConfig(const std::vector<UIComponent*>& components, const D2D1_RECT_F& rootBounds) const {
			Config config;
			const float width = (std::max)(1.0f, rootBounds.right - rootBounds.left);
			const float height = (std::max)(1.0f, rootBounds.bottom - rootBounds.top);
			const float area = width * height;
			float minExtent = (std::max)(18.0f, (std::min)(width, height));
			for (auto* component : components) {
				const auto bounds = component->Bounds();
				const float componentExtent = (std::max)(6.0f, (std::min)(bounds.right - bounds.left, bounds.bottom - bounds.top));
				minExtent = (std::min)(minExtent, componentExtent);
			}
			config.minCellExtent = (std::clamp)(minExtent, 18.0f, (std::max)(width, height));
			config.maxItems = (std::clamp)(static_cast<int>(std::sqrt(static_cast<double>((std::max)(std::size_t{ 1 }, components.size())))) + 4, 6, 16);
			const double leafAreaTarget = area / static_cast<double>((std::max)(std::size_t{ 1 }, components.size()));
			const float targetExtent = static_cast<float>(std::sqrt((std::max)(1.0, leafAreaTarget)));
			int depthBySize = 0;
			for (float cellExtent = (std::max)(width, height); cellExtent > (std::max)(config.minCellExtent, targetExtent); cellExtent *= 0.5f) {
				++depthBySize;
				if (depthBySize >= 10) {
					break;
				}
			}
			int depthByCount = 0;
			std::size_t capacity = static_cast<std::size_t>(config.maxItems);
			while (capacity < components.size() && depthByCount < 10) {
				capacity *= 4;
				++depthByCount;
			}
			config.maxDepth = (std::clamp)((std::max)(2, (std::min)(depthByCount + 1, depthBySize + 1)), 2, 10);
			return config;
		}

		static int ChildSlotForBounds(const D2D1_RECT_F& nodeBounds, const D2D1_RECT_F& itemBounds) {
			const float midX = (nodeBounds.left + nodeBounds.right) * 0.5f;
			const float midY = (nodeBounds.top + nodeBounds.bottom) * 0.5f;
			const bool fitsLeft = itemBounds.right <= midX;
			const bool fitsRight = itemBounds.left >= midX;
			const bool fitsTop = itemBounds.bottom <= midY;
			const bool fitsBottom = itemBounds.top >= midY;
			if (fitsLeft) {
				if (fitsTop) {
					return 0;
				}
				if (fitsBottom) {
					return 2;
				}
			}
			if (fitsRight) {
				if (fitsTop) {
					return 1;
				}
				if (fitsBottom) {
					return 3;
				}
			}
			return -1;
		}

		D2D1_RECT_F ChildBounds(const D2D1_RECT_F& bounds, int slot) const {
			const float midX = (bounds.left + bounds.right) * 0.5f;
			const float midY = (bounds.top + bounds.bottom) * 0.5f;
			switch (slot) {
			case 0:
				return D2D1::RectF(bounds.left, bounds.top, midX, midY);
			case 1:
				return D2D1::RectF(midX, bounds.top, bounds.right, midY);
			case 2:
				return D2D1::RectF(bounds.left, midY, midX, bounds.bottom);
			default:
				return D2D1::RectF(midX, midY, bounds.right, bounds.bottom);
			}
		}

		void EnsureChildren(int nodeIndex) {
			auto& node = buildNodes_[nodeIndex];
			if (node.children[0] >= 0) {
				return;
			}
			for (int slot = 0; slot < 4; ++slot) {
				node.children[slot] = static_cast<int>(buildNodes_.size());
				buildNodes_.push_back(MakeBuildNode(ChildBounds(node.bounds, slot), nodeIndex, node.depth + 1, (node.mortonPrefix << 2) | static_cast<std::uint64_t>(slot)));
			}
		}

		void InsertItemSorted(std::vector<UIComponent*>& items, UIComponent* component, int zIndex) {
			auto position = items.begin();
			for (; position != items.end(); ++position) {
				auto entry = buildEntries_.find(*position);
				if (entry == buildEntries_.end() || entry->second.zIndex < zIndex) {
					break;
				}
			}
			items.insert(position, component);
		}

		void AccumulateNodeOnly(int nodeIndex, const D2D1_RECT_F& bounds, int zIndex) {
			auto& node = buildNodes_[nodeIndex];
			node.subtreeCount += 1;
			node.subtreeMaxZ = (std::max)(node.subtreeMaxZ, zIndex);
			node.subtreeBounds = MergeRect(node.subtreeBounds, bounds);
		}

		void Insert(UIComponent* component, const BuildEntry& entry) {
			stagingDirty_ = true;
			buildEntries_[component] = entry;
			int nodeIndex = 0;
			while (true) {
				auto& node = buildNodes_[nodeIndex];
				if (node.depth < buildConfig_.maxDepth) {
					const int childSlot = ChildSlotForBounds(node.bounds, entry.bounds);
					if (childSlot >= 0) {
						if (node.children[childSlot] < 0 && static_cast<int>(node.items.size()) >= buildConfig_.maxItems) {
							EnsureChildren(nodeIndex);
							Redistribute(nodeIndex);
						}
						if (node.children[childSlot] >= 0) {
							nodeIndex = node.children[childSlot];
							continue;
						}
					}
				}
				InsertItemSorted(node.items, component, entry.zIndex);
				buildEntries_[component].nodeIndex = nodeIndex;
				int updateIndex = nodeIndex;
				while (updateIndex >= 0) {
					AccumulateNodeOnly(updateIndex, entry.bounds, entry.zIndex);
					updateIndex = buildNodes_[updateIndex].parent;
				}
				return;
			}
		}

		void Redistribute(int nodeIndex) {
			auto& node = buildNodes_[nodeIndex];
			if (node.children[0] < 0 || node.items.empty()) {
				return;
			}
			std::vector<UIComponent*> retained;
			retained.reserve(node.items.size());
			for (auto* component : node.items) {
				auto entry = buildEntries_.find(component);
				if (entry == buildEntries_.end() || !entry->second.active) {
					continue;
				}
				const int childSlot = ChildSlotForBounds(node.bounds, entry->second.bounds);
				if (childSlot < 0) {
					retained.push_back(component);
					continue;
				}
				const int childIndex = node.children[childSlot];
				InsertItemSorted(buildNodes_[childIndex].items, component, entry->second.zIndex);
				buildEntries_[component].nodeIndex = childIndex;
				AccumulateNodeOnly(childIndex, entry->second.bounds, entry->second.zIndex);
			}
			node.items.swap(retained);
			RecomputePath(nodeIndex);
		}

		void Remove(UIComponent* component) {
			auto entry = buildEntries_.find(component);
			if (entry == buildEntries_.end() || !entry->second.active || entry->second.nodeIndex < 0) {
				return;
			}
			const int nodeIndex = entry->second.nodeIndex;
			auto& items = buildNodes_[nodeIndex].items;
			items.erase(std::remove(items.begin(), items.end(), component), items.end());
			int updateIndex = nodeIndex;
			while (updateIndex >= 0) {
				buildNodes_[updateIndex].subtreeCount = (std::max)(0, buildNodes_[updateIndex].subtreeCount - 1);
				updateIndex = buildNodes_[updateIndex].parent;
			}
			entry->second.nodeIndex = -1;
			entry->second.active = false;
			RecomputePath(nodeIndex);
			stagingDirty_ = true;
		}

		void RecomputePath(int nodeIndex) {
			int current = nodeIndex;
			while (current >= 0) {
				RecomputeNode(current);
				current = buildNodes_[current].parent;
			}
		}

		void RecomputeNode(int nodeIndex) {
			auto& node = buildNodes_[nodeIndex];
			if (node.subtreeCount <= 0) {
				node.subtreeBounds = EmptyRect();
				node.subtreeMaxZ = kNoZ;
				return;
			}
			D2D1_RECT_F merged = EmptyRect();
			int maxZ = kNoZ;
			for (auto* component : node.items) {
				auto entry = buildEntries_.find(component);
				if (entry == buildEntries_.end() || !entry->second.active) {
					continue;
				}
				merged = MergeRect(merged, entry->second.bounds);
				maxZ = (std::max)(maxZ, entry->second.zIndex);
			}
			for (int childIndex : node.children) {
				if (childIndex < 0) {
					continue;
				}
				const auto& child = buildNodes_[childIndex];
				if (child.subtreeCount <= 0) {
					continue;
				}
				merged = MergeRect(merged, child.subtreeBounds);
				maxZ = (std::max)(maxZ, child.subtreeMaxZ);
			}
			node.subtreeBounds = merged;
			node.subtreeMaxZ = maxZ;
		}

		// 写者私有 staging 树
		std::vector<BuildNode> buildNodes_;
		std::unordered_map<UIComponent*, BuildEntry> buildEntries_;
		D2D1_RECT_F buildRootBounds_{ D2D1::RectF() };
		Config buildConfig_{};
		bool stagingDirty_ = true;

		// 固定快照池 + 读端可见的原子根（Slot 用 unique_ptr 保证地址稳定且可配置缓冲大小）
		mutable std::array<std::unique_ptr<Slot>, kArenaCount> slots_{};
		mutable std::counting_semaphore<kArenaCount> freeArenas_{ kArenaCount };
		mutable std::atomic<int> permitMirror_{ kArenaCount };
		std::atomic<const HitSnapshot*> published_{ nullptr };
		int publishedSlot_ = -1;   // 写者私有
		std::atomic<std::uint64_t> gen_{ 0 };

		// 诊断计数（多线程读，写者/读者各自 fetch_add）
		std::atomic<std::uint64_t> publishCount_{ 0 };
		std::atomic<std::uint64_t> arenaBytes_{ 0 };
		std::atomic<std::uint64_t> arenaCapacity_{ 0 };
		std::atomic<std::uint64_t> compactions_{ 0 };
		std::atomic<std::uint64_t> asyncSkipped_{ 0 };
		std::atomic<std::uint64_t> bufferExhausted_{ 0 };
		mutable std::atomic<std::uint64_t> staleDropped_{ 0 };
	};

	class SceneGraph {
	public:
		enum class Lane {
			LeftCard,
			RightCard,
			Floating,
			Popup,   // R36：菜单弹层，最高 z（在诊断浮层之上）
		};

		struct Node {
			std::string id;
			UIComponent* component = nullptr;
			UIComponent* parent = nullptr;
			Lane lane = Lane::Floating;
			bool focusable = false;
		};

		void Clear() {
			nodes_.clear();
			idLookup_.clear();
			leftLane_.clear();
			rightLane_.clear();
			floatingLane_.clear();
			popupLane_.clear();
			focusOrder_.clear();
		}

		void AddNode(std::string id, UIComponent* component, UIComponent* parent, Lane lane, bool focusable) {
			if (!component) {
				return;
			}
			idLookup_[id] = component;
			nodes_[component] = Node{ std::move(id), component, parent, lane, focusable };
			LaneOrderRef(lane).push_back(component);
			if (focusable) {
				focusOrder_.push_back(component);
			}
		}

		bool MoveNode(UIComponent* component, Lane lane) {
			auto it = nodes_.find(component);
			if (it == nodes_.end() || !component) {
				return false;
			}
			if (it->second.lane == lane) {
				return true;
			}
			EraseFromLane(it->second.lane, component);
			it->second.lane = lane;
			LaneOrderRef(lane).push_back(component);
			return true;
		}

		bool RemoveById(const std::string& id) {
			auto found = idLookup_.find(id);
			if (found == idLookup_.end()) {
				return false;
			}
			return RemoveByComponent(found->second);
		}

		bool RemoveByComponent(UIComponent* component) {
			auto it = nodes_.find(component);
			if (it == nodes_.end()) {
				return false;
			}
			EraseFromLane(it->second.lane, component);
			EraseFromVector(focusOrder_, component);
			idLookup_.erase(it->second.id);
			nodes_.erase(it);
			return true;
		}

		UIComponent* FindById(const std::string& id) const {
			auto found = idLookup_.find(id);
			return found == idLookup_.end() ? nullptr : found->second;
		}

		const std::vector<UIComponent*>& LaneOrder(Lane lane) const {
			switch (lane) {
			case Lane::LeftCard:
				return leftLane_;
			case Lane::RightCard:
				return rightLane_;
			case Lane::Floating:
			default:
				return floatingLane_;
			case Lane::Popup:
				return popupLane_;
			}
		}

		const std::vector<UIComponent*>& FocusOrder() const {
			return focusOrder_;
		}

	private:
		static void EraseFromVector(std::vector<UIComponent*>& items, UIComponent* component) {
			items.erase(std::remove(items.begin(), items.end(), component), items.end());
		}

		void EraseFromLane(Lane lane, UIComponent* component) {
			EraseFromVector(LaneOrderRef(lane), component);
		}

		std::vector<UIComponent*>& LaneOrderRef(Lane lane) {
			switch (lane) {
			case Lane::LeftCard:
				return leftLane_;
			case Lane::RightCard:
				return rightLane_;
			case Lane::Floating:
			default:
				return floatingLane_;
			case Lane::Popup:
				return popupLane_;
			}
		}

		std::unordered_map<UIComponent*, Node> nodes_;
		std::unordered_map<std::string, UIComponent*> idLookup_;
		std::vector<UIComponent*> leftLane_;
		std::vector<UIComponent*> rightLane_;
		std::vector<UIComponent*> floatingLane_;
		std::vector<UIComponent*> popupLane_;
		std::vector<UIComponent*> focusOrder_;
	};


} // namespace fusion::ui
