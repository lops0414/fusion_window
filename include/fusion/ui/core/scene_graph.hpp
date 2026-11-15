#ifndef FUSION_UI_CORE_SCENE_GRAPH_HPP
#define FUSION_UI_CORE_SCENE_GRAPH_HPP

// 场景图层：四叉树命中索引 + 三条 lane（左卡片 / 右卡片 / 浮动）的组件图。

#include "ui/components/primitives/knob.hpp"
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
#include <utility>
#include <vector>

namespace fusion::ui {

	// ==================== QuadtreeHitIndex（读写并行，hit/2 = 路径复制）====================
	// 计划见 docs/HIT_TEST_QUADTREE.md §9 阶段 B。
	//   - 写者（场景/渲染线程，唯一）维护 staging 树（Rebuild/Upsert 改它），并把它发布成
	//     **不可变快照**：Publish() 只从根复制到脏节点，未触及的子树指针复用（路径复制）。
	//   - 快照节点/条目/快照对象都追加在「当前发布槽位」的 pmr 缓冲里；同一槽位跨代际共享
	//     未脏子树，因此路径复制不需要为每代再开一块 arena。
	//   - 槽位 = 一块固定 std::byte 缓冲（4MB）+ std::pmr::monotonic_buffer_resource
	//     （上游 null_memory_resource：缓冲耗尽只失败、不向系统无限要内存）+ 该 resource 上
	//     的 std::pmr::vector（nodes/entries/snapshots，容量在 ResetSlotStorage 里一次性
	//     reserve，后续 push_back 不再分配、指针稳定）。K=4 个槽位，freeArenas 计数信号量
	//     管归属：正常路径复制不需要新槽位；只有容量不足时才整块 compaction 迁移到新槽位。
	//   - 槽位复用协议：写者独占期把槽位 epoch 置奇数 → 析构 pmr 容器 → 重建 resource →
	//     重新 reserve → 全量构建 → epoch 置偶数 → 换根 → 退休旧槽位。读者 pin 前/后各校验
	//     一次 epoch + published_ 指针，任何交叉都只会让读者重试（staleDropped++）。
	//   - 无 atomic<shared_ptr>、无引用计数、无 GC/RCU、无自研 arena；compaction 是整块重置。
	//   - 槽位/容量拿不到时跳过本次发布（asyncSkipped++ / bufferExhausted++），当帧继续用
	//     旧快照（R15 由 host 在下一次 Publish 兜底；正常场景路径复制不会失败）。
	// ==================== QuadtreeHitIndex 结束 ====================

	class QuadtreeHitIndex {
	public:
		static constexpr int kArenaCount = 4;
		static constexpr int kNoZ = (std::numeric_limits<int>::min)();
		// 每个槽位的固定 pmr 缓冲（4MB；节点/条目/快照对象都从这里追加）。
		static constexpr std::size_t kArenaBufferBytes = 4 * 1024 * 1024;

		struct Config {
			int maxItems = 8;
			int maxDepth = 6;
			float minCellExtent = 24.0f;
		};

		// 快照里的可命中条目：组件 + 入索引的 AABB（R15：VisualBounds）+ z。
		struct Entry {
			UIComponent* component = nullptr;
			D2D1_RECT_F bounds{ D2D1::RectF() };
			int zIndex = 0;
		};

		// 不可变快照节点（发布后不再改写）。children/itemBegin/itemCount 都是同一槽位
		// nodes/entries 数组的下标，未触及的子树跨代际共享。
		struct Node {
			D2D1_RECT_F bounds{ D2D1::RectF() };
			D2D1_RECT_F subtreeBounds{ D2D1::RectF() };
			std::array<int, 4> children{ -1, -1, -1, -1 };
			int itemBegin = 0;
			int itemCount = 0;
			int depth = 0;
			int subtreeCount = 0;
			int subtreeMaxZ = kNoZ;
			int subtreeNodes = 0;
			int subtreeEntries = 0;
		};

		// 只做计数/转发的 memory_resource 包装（不是自研 arena）：真正的分配器是 std::pmr
		// 的 monotonic_buffer_resource，这里只记录已用字节，供 arenaBytes 诊断使用。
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

		// 已发布快照：全部只读；nodes/entries 指向所属槽位的 pmr 数组，root 是 nodes 下标。
		struct HitSnapshot {
			const Node* nodes = nullptr;
			const Entry* entries = nullptr;
			int root = -1;
			int nodeCount = 0;
			int entryCount = 0;
			// 槽位数组的实际大小（含历史代际的节点/条目；仅供 PublishFromSnapshot 整段拷贝）。
			int nodeArraySize = 0;
			int entryArraySize = 0;
			D2D1_RECT_F rootBounds{ D2D1::RectF() };
			Config config{};
			std::uint64_t gen = 0;
			std::pmr::memory_resource* arena = nullptr;
			// 固定池槽位号：发布时写一次，之后永不改写；读者在 epoch 校验前就要读它。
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
			// 路径复制诊断：最近一次发布的「新复制节点数 / 整树节点数」与累计发布方式。
			std::uint64_t lastCopiedNodes = 0;
			std::uint64_t lastTotalNodes = 0;
			std::uint64_t lastCopiedEntries = 0;
			std::uint64_t lastTotalEntries = 0;
			std::uint64_t pathCopyPublishes = 0;
			std::uint64_t fullCopyPublishes = 0;
			// 固定池现场（仅诊断）。
			int permits = 0;
			int freeSlots = 0;
			int retiredSlots = 0;
			int buildingSlots = 0;
			int activeReaders = 0;
		};

		explicit QuadtreeHitIndex(std::size_t arenaBufferBytes = kArenaBufferBytes) {
			const std::size_t bufferBytes = (std::max)(arenaBufferBytes, std::size_t{ 64 * 1024 });
			for (int i = 0; i < kArenaCount; ++i) {
				slots_[i] = std::make_unique<Slot>(bufferBytes);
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
			activeEntryCount_ = 0;
			needsFullPublish_ = true;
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
			buildNodes_.push_back(MakeBuildNode(buildRootBounds_, -1, 0));
			for (auto* component : active) {
				Insert(component, MakeBuildEntry(component));
			}
			needsFullPublish_ = true;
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

		// 把 staging 的脏路径复制成新快照并原子换根。返回 false = 本帧跳过（容量/槽位不足）。
		bool Publish() {
			if (!stagingDirty_ && !needsFullPublish_) {
				return false;
			}
			if (!published_.load(std::memory_order_acquire)) {
				if (PublishFullToNewSlot()) {
					return true;
				}
				bufferExhausted_.fetch_add(1, std::memory_order_relaxed);
				asyncSkipped_.fetch_add(1, std::memory_order_relaxed);
				return false;
			}
			Slot& current = *slots_[publishedSlot_];
			if (needsFullPublish_) {
				if (TryFullIntoSlot(current, publishedSlot_)) {
					return true;
				}
				bufferExhausted_.fetch_add(1, std::memory_order_relaxed);
				if (PublishFullToNewSlot()) {
					return true;
				}
				asyncSkipped_.fetch_add(1, std::memory_order_relaxed);
				return false;
			}
			if (TryPathCopyIntoSlot(current, publishedSlot_)) {
				return true;
			}
			bufferExhausted_.fetch_add(1, std::memory_order_relaxed);
			if (PublishFullToNewSlot()) {
				return true;
			}
			asyncSkipped_.fetch_add(1, std::memory_order_relaxed);
			return false;
		}

		// 强制整块迁移到新槽位（全量复制）。测试/诊断用；正常路径不需要。
		bool CompactNow() {
			if (!published_.load(std::memory_order_acquire)) {
				return PublishFullToNewSlot();
			}
			return PublishFullToNewSlot();
		}

		// 异步 worker 用：把另一个索引（worker 私有）构建好的快照整段拷贝进本索引的 pmr 槽位，
		// 仅当 gen 仍是 baseGen 时原子发布（否则丢弃，说明期间有同步发布抢先，结果已过期）。
		// 不读写 staging 树，因此可以与场景线程的 Upsert/Publish 并发；构建/拷贝在 publishGate_
		// 之外，帧线程只在最后极短的换根段被串行化。成功后 staging 元数据失效，下次同步发布
		// 由调用方（HitIndexAsync）先重建 staging。
		bool PublishFromSnapshot(const HitSnapshot& source, std::uint64_t baseGen) {
			if (!source.nodes || source.nodeArraySize <= 0) {
				return false;
			}
			int slotIndex = -1;
			bool permitHeld = freeArenas_.try_acquire();
			if (permitHeld) {
				permitMirror_.fetch_sub(1, std::memory_order_relaxed);
				for (int i = 0; i < kArenaCount; ++i) {
					if (i == publishedSlot_) {
						continue;
					}
					int expected = kSlotFree;
					if (slots_[i]->state.compare_exchange_strong(expected, kSlotBuilding, std::memory_order_acq_rel)) {
						slotIndex = i;
						break;
					}
				}
			}
			if (slotIndex < 0) {
				if (permitHeld) {
					ReleasePermit();
				}
				return false;
			}
			Slot& slot = *slots_[slotIndex];
			slot.epoch.fetch_add(1, std::memory_order_acq_rel);
			ResetSlotStorage(slot);
			if (!CanFit(slot, source.nodeArraySize, source.entryArraySize, 1)) {
				slot.epoch.fetch_add(1, std::memory_order_acq_rel);
				slot.state.store(permitHeld ? kSlotFree : kSlotRetired, std::memory_order_release);
				if (permitHeld) {
					ReleasePermit();
				}
				return false;
			}
			slot.nodes->insert(slot.nodes->end(), source.nodes, source.nodes + source.nodeArraySize);
			slot.entries->insert(slot.entries->end(), source.entries, source.entries + source.entryArraySize);
			HitSnapshot& snapshot = slot.snapshots->emplace_back();
			snapshot.nodes = slot.nodes->data();
			snapshot.entries = slot.entries->data();
			snapshot.root = source.root;
			snapshot.nodeCount = source.nodeCount;
			snapshot.entryCount = source.entryCount;
			snapshot.nodeArraySize = source.nodeArraySize;
			snapshot.entryArraySize = source.entryArraySize;
			snapshot.rootBounds = source.rootBounds;
			snapshot.config = source.config;
			snapshot.arena = &slot.resource;
			snapshot.slot = slotIndex;
			slot.epoch.fetch_add(1, std::memory_order_acq_rel);

			publishGate_.acquire();
			if (gen_.load(std::memory_order_relaxed) != baseGen) {
				// 期间场景线程已同步发布更新的一代：异步结果过期，丢弃并归还槽位。
				publishGate_.release();
				slot.state.store(permitHeld ? kSlotFree : kSlotRetired, std::memory_order_release);
				if (permitHeld) {
					ReleasePermit();
				}
				staleDropped_.fetch_add(1, std::memory_order_relaxed);
				return false;
			}
			const std::uint64_t nextGen = baseGen + 1;
			snapshot.gen = nextGen;
			const int previous = publishedSlot_;
			published_.store(&snapshot, std::memory_order_release);
			publishedSlot_ = slotIndex;
			slot.state.store(kSlotPublished, std::memory_order_release);
			publishCount_.fetch_add(1, std::memory_order_relaxed);
			gen_.store(nextGen, std::memory_order_release);
			lastCopiedNodes_.store(static_cast<std::uint64_t>(source.nodeCount), std::memory_order_release);
			lastTotalNodes_.store(static_cast<std::uint64_t>(source.nodeCount), std::memory_order_release);
			lastCopiedEntries_.store(static_cast<std::uint64_t>(source.entryCount), std::memory_order_release);
			lastTotalEntries_.store(static_cast<std::uint64_t>(source.entryCount), std::memory_order_release);
			fullCopyPublishes_.fetch_add(1, std::memory_order_relaxed);
			if (previous >= 0 && previous != slotIndex) {
				RetireSlot(previous);
			}
			arenaBytes_.store(TotalArenaBytes(), std::memory_order_release);
			arenaCapacity_.store(TotalArenaCapacity(), std::memory_order_release);
			// 异步快照不是从 staging 树发布来的：staging 的 publishedIndex 元数据失效，
			// 下一次同步发布必须先重建 staging（HitIndexAsync 负责）。
			needsFullPublish_ = true;
			stagingDirty_ = true;
			for (auto& node : buildNodes_) {
				node.publishedIndex = -1;
				node.publishedSlot = -1;
				node.dirty = true;
			}
			publishGate_.release();
			return true;
		}

		// 只在确定没有并发读者时调用（宿主销毁/场景清空）。拿满 K 个 token 证明无读者。
		void Quiesce() {
			published_.store(nullptr, std::memory_order_release);
			publishedSlot_ = -1;
			for (auto& slotPointer : slots_) {
				Slot& slot = *slotPointer;
				slot.epoch.fetch_add(1, std::memory_order_acq_rel);
				ResetSlotStorage(slot);
				slot.state.store(kSlotFree, std::memory_order_release);
				slot.epoch.fetch_add(1, std::memory_order_acq_rel);
			}
			const int current = permitMirror_.load(std::memory_order_relaxed);
			for (int i = current; i < kArenaCount; ++i) {
				ReleasePermit();
			}
			arenaBytes_.store(0, std::memory_order_release);
			arenaCapacity_.store(TotalArenaCapacity(), std::memory_order_release);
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
					staleDropped_.fetch_add(1, std::memory_order_relaxed);
					continue;
				}
				slots_[slotIndex]->readers.fetch_add(1, std::memory_order_acq_rel);
				if (slots_[slotIndex]->epoch.load(std::memory_order_acquire) == epoch
					&& published_.load(std::memory_order_acquire) == snapshot) {
					return snapshot;
				}
				ReleaseReaderPin(slotIndex);
				staleDropped_.fetch_add(1, std::memory_order_relaxed);
			}
		}

		// 归还一次 pin：最后一个读者退出且槽位已退休时把槽位 token 还回环里。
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
			if (snapshot && snapshot->root >= 0 && RectValid(bounds)) {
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

		// 只读查询一个已 pin 的快照（诊断/验收用；必须在 pin 期间调用并随后 ReleaseSnapshot）。
		static UIComponent* QuerySnapshot(const HitSnapshot* snapshot, D2D1_POINT_2F point, ID2D1Factory1* factory = nullptr) {
			return QueryTopHitIn(snapshot, point, factory);
		}

		void GatherCandidates(D2D1_POINT_2F point, std::vector<UIComponent*>& out) const {
			out.clear();
			const HitSnapshot* snapshot = AcquireSnapshot();
			if (!snapshot || !snapshot->nodes || snapshot->root < 0
				|| !UIComponent::PointInRect(snapshot->rootBounds, point)) {
				ReleaseSnapshot(snapshot);
				return;
			}
			std::array<int, kTraversalStack> stack{};
			int stackSize = 0;
			int visited = 0;
			stack[stackSize++] = snapshot->root;
			while (stackSize > 0) {
				if (++visited > kMaxNodeVisits) {
					out.clear();
					CollectAllHits(snapshot, point, out);
					ReleaseSnapshot(snapshot);
					return;
				}
				const Node& node = snapshot->nodes[stack[--stackSize]];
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
					if (childIndex < 0) {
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
			stats.lastCopiedNodes = lastCopiedNodes_.load(std::memory_order_acquire);
			stats.lastTotalNodes = lastTotalNodes_.load(std::memory_order_acquire);
			stats.lastCopiedEntries = lastCopiedEntries_.load(std::memory_order_acquire);
			stats.lastTotalEntries = lastTotalEntries_.load(std::memory_order_acquire);
			stats.pathCopyPublishes = pathCopyPublishes_.load(std::memory_order_acquire);
			stats.fullCopyPublishes = fullCopyPublishes_.load(std::memory_order_acquire);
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

		// 读端 DFS 的栈深/访问上限：常规点 O(depth)，精确落在分界线上的病态点退回全树扫描。
		static constexpr int kTraversalStack = 256;
		static constexpr int kMaxNodeVisits = 2048;

		// 固定池槽位：固定 std::byte 缓冲 + std::pmr::monotonic_buffer_resource（上游
		// null_memory_resource）+ 该 resource 上的三个 pmr 容器。
		// 重置顺序必须是「先析构容器（含 MSVC 的 _Container_proxy），再重建 resource，
		// 最后重新构造容器」——否则旧容器会握着旧 resource 代理指针。
		struct Slot {
			explicit Slot(std::size_t bufferBytes)
				: buffer(bufferBytes),
				  monotonic(buffer.data(), buffer.size(), std::pmr::null_memory_resource()),
				  resource(&monotonic) {}

			std::vector<std::byte> buffer;
			std::pmr::monotonic_buffer_resource monotonic;
			CountingResource resource;
			std::optional<std::pmr::vector<Node>> nodes;
			std::optional<std::pmr::vector<Entry>> entries;
			std::optional<std::pmr::vector<HitSnapshot>> snapshots;
			std::atomic<int> state{ kSlotFree };
			std::atomic<std::uint32_t> readers{ 0 };
			std::atomic<std::uint64_t> epoch{ 0 };
		};

		// 按组件查 staging 状态（删除/下发用；条目几何另有 BuildItem 缓存，发布时不再查它）。
		struct BuildEntry {
			D2D1_RECT_F bounds{ D2D1::RectF() };
			int zIndex = 0;
			int nodeIndex = -1;
			bool active = false;
		};

		// staging 条目：把 bounds/z 直接缓存进节点，发布时不再为每条做 buildEntries_ 哈希查找
		// （hit/2 的 10 万控件批量发布瓶颈就在这里）。
		struct BuildItem {
			UIComponent* component = nullptr;
			D2D1_RECT_F bounds{ D2D1::RectF() };
			int zIndex = 0;
		};

		struct BuildNode {
			D2D1_RECT_F bounds{ D2D1::RectF() };
			D2D1_RECT_F subtreeBounds{ D2D1::RectF() };
			std::array<int, 4> children{ -1, -1, -1, -1 };
			std::vector<BuildItem> items;
			int parent = -1;
			int depth = 0;
			int subtreeMaxZ = kNoZ;
			int subtreeCount = 0;
			int publishedIndex = -1;
			int publishedSlot = -1;
			bool dirty = true;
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

		// freeArenas_ 的镜像计数（仅诊断 + Quiesce 复位，验证 token 账不丢）。
		void ReleasePermit() const {
			permitMirror_.fetch_add(1, std::memory_order_relaxed);
			freeArenas_.release();
		}

		// 槽位独占期的整块 compaction：析构 pmr 容器与 resource 代理，重建 resource，再按
		// 固定比例 reserve（nodes 50% / entries 25% / snapshots 10%，余量给代理/对齐）。
		static void ResetSlotStorage(Slot& slot) {
			slot.nodes.reset();
			slot.entries.reset();
			slot.snapshots.reset();
			slot.monotonic.~monotonic_buffer_resource();
			::new (static_cast<void*>(&slot.monotonic)) std::pmr::monotonic_buffer_resource(
				slot.buffer.data(), slot.buffer.size(), std::pmr::null_memory_resource());
			slot.resource.ResetUsed();
			const std::size_t bytes = slot.buffer.size();
			slot.nodes.emplace(&slot.resource);
			slot.entries.emplace(&slot.resource);
			slot.snapshots.emplace(&slot.resource);
			slot.nodes->reserve((bytes * 50 / 100) / sizeof(Node));
			slot.entries->reserve((bytes * 25 / 100) / sizeof(Entry));
			slot.snapshots->reserve((bytes * 10 / 100) / sizeof(HitSnapshot));
		}

		[[nodiscard]] static bool CanFit(const Slot& slot, int extraNodes, int extraEntries, int extraSnapshots) {
			return extraNodes >= 0 && extraEntries >= 0 && extraSnapshots >= 0
				&& static_cast<std::size_t>(extraNodes) <= slot.nodes->capacity() - slot.nodes->size()
				&& static_cast<std::size_t>(extraEntries) <= slot.entries->capacity() - slot.entries->size()
				&& static_cast<std::size_t>(extraSnapshots) <= slot.snapshots->capacity() - slot.snapshots->size();
		}

		// 完整构建 staging 树到指定槽位（compaction / needsFullPublish 用）。
		// 返回根节点下标；调用方要先保证 CanFit。
		int BuildAllIntoSlot(Slot& slot, int slotIndex) {
			const std::size_t count = buildNodes_.size();
			buildIndexScratch_.assign(count, -1);
			std::vector<int>& index = buildIndexScratch_;
			// children 下标恒大于父节点，倒序构建可保证子节点先于父节点落位（根最后落位）。
			for (std::size_t r = count; r-- > 0;) {
				BuildNode& source = buildNodes_[r];
				Node node;
				node.bounds = source.bounds;
				node.depth = source.depth;
				node.itemBegin = static_cast<int>(slot.entries->size());
				for (const BuildItem& item : source.items) {
					slot.entries->push_back(Entry{ item.component, item.bounds, item.zIndex });
				}
				node.itemCount = static_cast<int>(slot.entries->size()) - node.itemBegin;
				for (int childSlot = 0; childSlot < 4; ++childSlot) {
					const int child = source.children[childSlot];
					node.children[childSlot] = (child >= 0 && static_cast<std::size_t>(child) < count) ? index[static_cast<std::size_t>(child)] : -1;
				}
				ComputeSubtree(node, slot);
				index[r] = static_cast<int>(slot.nodes->size());
				slot.nodes->push_back(node);
			}
			const int root = count > 0 ? index[0] : -1;
			for (std::size_t r = 0; r < count; ++r) {
				buildNodes_[r].publishedIndex = index[r];
				buildNodes_[r].publishedSlot = slotIndex;
				buildNodes_[r].dirty = false;
			}
			return root;
		}

		// 路径复制：只复制脏节点；干净子树直接复用 publishedIndex（同一槽位内）。
		// 新下标先写到 pendingScratch_，整次构建成功后才提交到 staging 元数据（失败可安全放弃）。
		int BuildDirtyIntoSlot(int buildIndex, Slot& slot) {
			BuildNode& source = buildNodes_[static_cast<std::size_t>(buildIndex)];
			if (!source.dirty && source.publishedIndex >= 0 && source.publishedSlot == publishedSlot_) {
				return source.publishedIndex;
			}
			Node node;
			node.bounds = source.bounds;
			node.depth = source.depth;
			node.itemBegin = static_cast<int>(slot.entries->size());
			for (const BuildItem& item : source.items) {
				slot.entries->push_back(Entry{ item.component, item.bounds, item.zIndex });
			}
			node.itemCount = static_cast<int>(slot.entries->size()) - node.itemBegin;
			for (int childSlot = 0; childSlot < 4; ++childSlot) {
				const int child = source.children[childSlot];
				node.children[childSlot] = child < 0 ? -1 : BuildDirtyIntoSlot(child, slot);
			}
			ComputeSubtree(node, slot);
			const int index = static_cast<int>(slot.nodes->size());
			slot.nodes->push_back(node);
			pendingScratch_.emplace_back(buildIndex, index);
			return index;
		}

		// 用条目区段 + 已落位子节点重算 subtree*（只依赖不可变快照节点，结果永远自洽）。
		static void ComputeSubtree(Node& node, const Slot& slot) {
			D2D1_RECT_F merged = EmptyRect();
			int maxZ = kNoZ;
			int subtreeCount = node.itemCount;
			int subtreeNodes = 1;
			int subtreeEntries = node.itemCount;
			for (int k = 0; k < node.itemCount; ++k) {
				const Entry& entry = (*slot.entries)[static_cast<std::size_t>(node.itemBegin + k)];
				merged = MergeRect(merged, entry.bounds);
				maxZ = (std::max)(maxZ, entry.zIndex);
			}
			for (int childIndex : node.children) {
				if (childIndex < 0) {
					continue;
				}
				const Node& child = (*slot.nodes)[static_cast<std::size_t>(childIndex)];
				// 空子节点（EnsureChildren 预建、还没条目）也占节点预算，指标要算进去。
				subtreeNodes += child.subtreeNodes > 0 ? child.subtreeNodes : 1;
				subtreeEntries += child.subtreeEntries;
				if (child.subtreeCount <= 0) {
					continue;
				}
				merged = MergeRect(merged, child.subtreeBounds);
				maxZ = (std::max)(maxZ, child.subtreeMaxZ);
				subtreeCount += child.subtreeCount;
			}
			node.subtreeBounds = merged;
			node.subtreeMaxZ = maxZ;
			node.subtreeCount = subtreeCount;
			node.subtreeNodes = subtreeNodes;
			node.subtreeEntries = subtreeEntries;
		}

		// 统计脏子树要新复制多少节点/条目（干净且属于当前槽位的子树 = 共享，不计数）。
		// node.items 里只留 active 条目（Remove 会 erase），所以条目数直接用 size，
		// 不再为计数做一遍 buildEntries_ 哈希查找。
		void CountDirty(int buildIndex, int& nodes, int& entries) const {
			const BuildNode& source = buildNodes_[static_cast<std::size_t>(buildIndex)];
			if (!source.dirty && source.publishedIndex >= 0 && source.publishedSlot == publishedSlot_) {
				return;
			}
			++nodes;
			entries += static_cast<int>(source.items.size());
			for (int child : source.children) {
				if (child >= 0) {
					CountDirty(child, nodes, entries);
				}
			}
		}

		// 填充新快照对象并发布（快照对象追加在槽位 pmr 容器里，永不改写，避免复用竞争）。
		void PublishSnapshot(Slot& slot, int slotIndex, int root, std::uint64_t copiedNodes, std::uint64_t copiedEntries, bool pathCopy) {
			HitSnapshot& snapshot = slot.snapshots->emplace_back();
			snapshot.nodes = slot.nodes->data();
			snapshot.entries = slot.entries->data();
			snapshot.root = root;
			int rootNodes = 0;
			int rootEntries = 0;
			if (root >= 0) {
				const Node& rootNode = (*slot.nodes)[static_cast<std::size_t>(root)];
				rootNodes = rootNode.subtreeNodes;
				rootEntries = rootNode.subtreeEntries;
			}
			snapshot.nodeCount = rootNodes;
			snapshot.entryCount = rootEntries;
			snapshot.nodeArraySize = static_cast<int>(slot.nodes->size());
			snapshot.entryArraySize = static_cast<int>(slot.entries->size());
			snapshot.rootBounds = buildRootBounds_;
			snapshot.config = buildConfig_;
			snapshot.gen = gen_.load(std::memory_order_relaxed) + 1;
			snapshot.arena = &slot.resource;
			snapshot.slot = slotIndex;

			const int previous = publishedSlot_;
			// 同步写者与异步 worker 都可能在发布；只在这一小段串行（semaphore，R4 允许）；
			// 构建/拷贝都在 gate 之外完成，帧线程不会被 worker 的 O(n) 构建挡住。
			publishGate_.acquire();
			const std::uint64_t nextGen = gen_.load(std::memory_order_relaxed) + 1;
			snapshot.gen = nextGen;
			published_.store(&snapshot, std::memory_order_release);
			publishedSlot_ = slotIndex;
			slot.state.store(kSlotPublished, std::memory_order_release);
			publishCount_.fetch_add(1, std::memory_order_relaxed);
			gen_.store(nextGen, std::memory_order_release);
			lastCopiedNodes_.store(copiedNodes, std::memory_order_release);
			lastTotalNodes_.store(static_cast<std::uint64_t>(snapshot.nodeCount), std::memory_order_release);
			lastCopiedEntries_.store(copiedEntries, std::memory_order_release);
			lastTotalEntries_.store(static_cast<std::uint64_t>(snapshot.entryCount), std::memory_order_release);
			if (pathCopy) {
				pathCopyPublishes_.fetch_add(1, std::memory_order_relaxed);
			} else {
				fullCopyPublishes_.fetch_add(1, std::memory_order_relaxed);
			}
			if (previous >= 0 && previous != slotIndex) {
				RetireSlot(previous);
			}
			arenaBytes_.store(TotalArenaBytes(), std::memory_order_release);
			arenaCapacity_.store(TotalArenaCapacity(), std::memory_order_release);
			needsFullPublish_ = false;
			stagingDirty_ = false;
			publishGate_.release();
		}

		bool TryFullIntoSlot(Slot& slot, int slotIndex) {			const int nodeCount = static_cast<int>(buildNodes_.size());
			const int entryCount = activeEntryCount_;
			if (!CanFit(slot, nodeCount, entryCount, 1)) {
				return false;
			}
			const int root = BuildAllIntoSlot(slot, slotIndex);
			PublishSnapshot(slot, slotIndex, root, static_cast<std::uint64_t>(nodeCount), static_cast<std::uint64_t>(entryCount), false);
			return true;
		}

		bool TryPathCopyIntoSlot(Slot& slot, int slotIndex) {
			if (buildNodes_.empty() || buildNodes_[0].publishedSlot != slotIndex) {
				return false;
			}
			int dirtyNodes = 0;
			int dirtyEntries = 0;
			CountDirty(0, dirtyNodes, dirtyEntries);
			if (dirtyNodes <= 0) {
				return false;
			}
			if (!CanFit(slot, dirtyNodes, dirtyEntries, 1)) {
				return false;
			}
			pendingScratch_.clear();
			pendingScratch_.reserve(static_cast<std::size_t>(dirtyNodes));
			const int root = BuildDirtyIntoSlot(0, slot);
			if (root < 0) {
				return false;
			}
			for (const auto& [buildIndex, index] : pendingScratch_) {
				BuildNode& node = buildNodes_[static_cast<std::size_t>(buildIndex)];
				node.publishedIndex = index;
				node.publishedSlot = slotIndex;
				node.dirty = false;
			}
			PublishSnapshot(slot, slotIndex, root,
				static_cast<std::uint64_t>(dirtyNodes), static_cast<std::uint64_t>(dirtyEntries), true);
			return true;
		}

		// 换一块槽位做全量构建（compaction）。优先拿 Free token；token 不足时回收
		// 「已退休且无读者」的槽位（读者与写者交接可能互相错过一次检查）。
		bool PublishFullToNewSlot() {
			int slotIndex = -1;
			// 非阻塞：拿不到 token 就立刻尝试回收退休槽位，再不行直接跳过本帧（不等读者）。
			bool permitHeld = freeArenas_.try_acquire();
			if (permitHeld) {
				permitMirror_.fetch_sub(1, std::memory_order_relaxed);
				for (int i = 0; i < kArenaCount; ++i) {
					if (i == publishedSlot_) {
						continue;
					}
					int expected = kSlotFree;
					if (slots_[i]->state.compare_exchange_strong(expected, kSlotBuilding, std::memory_order_acq_rel)) {
						slotIndex = i;
						break;
					}
				}
			} else {
				for (int i = 0; i < kArenaCount; ++i) {
					if (i == publishedSlot_ || slots_[i]->readers.load(std::memory_order_acquire) != 0) {
						continue;
					}
					int expected = kSlotRetired;
					if (slots_[i]->state.compare_exchange_strong(expected, kSlotBuilding, std::memory_order_acq_rel)) {
						slotIndex = i;
						break;
					}
				}
			}
			if (slotIndex < 0) {
				if (permitHeld) {
					ReleasePermit();
				}
				return false;
			}

			Slot& slot = *slots_[slotIndex];
			slot.epoch.fetch_add(1, std::memory_order_acq_rel);
			ResetSlotStorage(slot);
			const int nodeCount = static_cast<int>(buildNodes_.size());
			const int entryCount = activeEntryCount_;
			if (!CanFit(slot, nodeCount, entryCount, 1)) {
				// 固定缓冲装不下整棵树：保持旧快照，把槽位还回去（不向系统要更多内存）。
				slot.epoch.fetch_add(1, std::memory_order_acq_rel);
				if (permitHeld) {
					slot.state.store(kSlotFree, std::memory_order_release);
					ReleasePermit();
				} else {
					slot.state.store(kSlotRetired, std::memory_order_release);
				}
				return false;
			}
			const int previous = publishedSlot_;
			const int root = BuildAllIntoSlot(slot, slotIndex);
			PublishSnapshot(slot, slotIndex, root, static_cast<std::uint64_t>(nodeCount), static_cast<std::uint64_t>(entryCount), false);
			if (previous >= 0 && previous != slotIndex) {
				compactions_.fetch_add(1, std::memory_order_relaxed);
			}
			slot.epoch.fetch_add(1, std::memory_order_acq_rel);
			return true;
		}

		std::uint64_t TotalArenaBytes() const {
			std::uint64_t total = 0;
			for (const auto& slot : slots_) {
				if (slot->nodes) {
					total += static_cast<std::uint64_t>(slot->nodes->size() * sizeof(Node));
				}
				if (slot->entries) {
					total += static_cast<std::uint64_t>(slot->entries->size() * sizeof(Entry));
				}
				if (slot->snapshots) {
					total += static_cast<std::uint64_t>(slot->snapshots->size() * sizeof(HitSnapshot));
				}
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

		// 快照查询：按几何包含关系 DFS，subtreeMaxZ/bestZ 剪枝，条目段内 z 降序。
		static UIComponent* QueryTopHitIn(const HitSnapshot* snapshot, D2D1_POINT_2F point, ID2D1Factory1* factory) {
			if (!snapshot || !snapshot->nodes || snapshot->root < 0
				|| !UIComponent::PointInRect(snapshot->rootBounds, point)) {
				return nullptr;
			}
			int bestZ = kNoZ;
			UIComponent* best = nullptr;
			std::array<int, kTraversalStack> stack{};
			int stackSize = 0;
			int visited = 0;
			stack[stackSize++] = snapshot->root;
			while (stackSize > 0) {
				if (++visited > kMaxNodeVisits) {
					return ScanAllNodes(snapshot, point, factory);
				}
				const Node& node = snapshot->nodes[stack[--stackSize]];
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
					if (childIndex < 0) {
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

		// 病态分界点（访问上限）时的兜底：全树扫描，保证结果与暴力遍历一致。
		static UIComponent* ScanAllNodes(const HitSnapshot* snapshot, D2D1_POINT_2F point, ID2D1Factory1* factory) {
			int bestZ = kNoZ;
			UIComponent* best = nullptr;
			std::array<int, 4096> stack{};
			int stackSize = 0;
			stack[stackSize++] = snapshot->root;
			while (stackSize > 0) {
				const Node& node = snapshot->nodes[stack[--stackSize]];
				for (int k = 0; k < node.itemCount; ++k) {
					const Entry& entry = snapshot->entries[node.itemBegin + k];
					if (entry.zIndex <= bestZ || !entry.component || !UIComponent::PointInRect(entry.bounds, point)) {
						continue;
					}
					if (entry.component->HitTest(factory, point)) {
						best = entry.component;
						bestZ = entry.zIndex;
					}
				}
				for (int childIndex : node.children) {
					if (childIndex >= 0 && stackSize < static_cast<int>(stack.size())) {
						stack[stackSize++] = childIndex;
					}
				}
			}
			return best;
		}

		static void CollectAllHits(const HitSnapshot* snapshot, D2D1_POINT_2F point, std::vector<UIComponent*>& out) {
			std::array<int, 4096> stack{};
			int stackSize = 0;
			stack[stackSize++] = snapshot->root;
			while (stackSize > 0) {
				const Node& node = snapshot->nodes[stack[--stackSize]];
				for (int k = 0; k < node.itemCount; ++k) {
					const Entry& entry = snapshot->entries[node.itemBegin + k];
					if (entry.component && UIComponent::PointInRect(entry.bounds, point)) {
						out.push_back(entry.component);
					}
				}
				for (int childIndex : node.children) {
					if (childIndex >= 0 && stackSize < static_cast<int>(stack.size())) {
						stack[stackSize++] = childIndex;
					}
				}
			}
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

		BuildNode MakeBuildNode(const D2D1_RECT_F& bounds, int parent, int depth) const {
			BuildNode node;
			node.bounds = bounds;
			node.parent = parent;
			node.depth = depth;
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
				buildNodes_.push_back(MakeBuildNode(ChildBounds(node.bounds, slot), nodeIndex, node.depth + 1));
			}
			MarkDirty(nodeIndex);
		}

		void InsertItemSorted(std::vector<BuildItem>& items, const BuildItem& item) {
			auto position = items.begin();
			for (; position != items.end(); ++position) {
				if (position->zIndex < item.zIndex) {
					break;
				}
			}
			items.insert(position, item);
		}

		void MarkDirty(int nodeIndex) {
			int current = nodeIndex;
			while (current >= 0) {
				BuildNode& node = buildNodes_[static_cast<std::size_t>(current)];
				if (node.dirty) {
					return;   // 祖先链已经脏了，不再往上爬
				}
				node.dirty = true;
				current = node.parent;
			}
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
			++activeEntryCount_;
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
				InsertItemSorted(node.items, BuildItem{ component, entry.bounds, entry.zIndex });
				buildEntries_[component].nodeIndex = nodeIndex;
				MarkDirty(nodeIndex);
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
			std::vector<BuildItem> retained;
			retained.reserve(node.items.size());
			for (const BuildItem& item : node.items) {
				auto entry = buildEntries_.find(item.component);
				if (entry == buildEntries_.end() || !entry->second.active) {
					continue;
				}
				const int childSlot = ChildSlotForBounds(node.bounds, item.bounds);
				if (childSlot < 0) {
					retained.push_back(item);
					continue;
				}
				const int childIndex = node.children[childSlot];
				InsertItemSorted(buildNodes_[childIndex].items, item);
				buildEntries_[item.component].nodeIndex = childIndex;
				AccumulateNodeOnly(childIndex, item.bounds, item.zIndex);
				MarkDirty(childIndex);
			}
			node.items.swap(retained);
			RecomputePath(nodeIndex);
			MarkDirty(nodeIndex);
		}

		void Remove(UIComponent* component) {
			auto entry = buildEntries_.find(component);
			if (entry == buildEntries_.end() || !entry->second.active || entry->second.nodeIndex < 0) {
				return;
			}
			const int nodeIndex = entry->second.nodeIndex;
			auto& items = buildNodes_[nodeIndex].items;
			items.erase(std::remove_if(items.begin(), items.end(), [component](const BuildItem& item) {
				return item.component == component;
			}), items.end());
			--activeEntryCount_;
			int updateIndex = nodeIndex;
			while (updateIndex >= 0) {
				buildNodes_[updateIndex].subtreeCount = (std::max)(0, buildNodes_[updateIndex].subtreeCount - 1);
				updateIndex = buildNodes_[updateIndex].parent;
			}
			entry->second.nodeIndex = -1;
			entry->second.active = false;
			RecomputePath(nodeIndex);
			MarkDirty(nodeIndex);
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
			for (const BuildItem& item : node.items) {
				merged = MergeRect(merged, item.bounds);
				maxZ = (std::max)(maxZ, item.zIndex);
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
		int activeEntryCount_ = 0;
		bool needsFullPublish_ = true;
		bool stagingDirty_ = true;
		// 写者私有 scratch：发布路径不再每次 new/delete 临时 vector（Debug 下固定开销明显）。
		std::vector<std::pair<int, int>> pendingScratch_;
		std::vector<int> buildIndexScratch_;

		// 固定槽位池 + 读端可见的原子根
		mutable std::array<std::unique_ptr<Slot>, kArenaCount> slots_{};
		mutable std::counting_semaphore<kArenaCount> freeArenas_{ kArenaCount };
		mutable std::atomic<int> permitMirror_{ kArenaCount };
		// 同步/异步两个写者的发布临界区（只在换根+退休这一段，构建在锁外）。
		mutable std::binary_semaphore publishGate_{ 1 };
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
		std::atomic<std::uint64_t> lastCopiedNodes_{ 0 };
		std::atomic<std::uint64_t> lastTotalNodes_{ 0 };
		std::atomic<std::uint64_t> lastCopiedEntries_{ 0 };
		std::atomic<std::uint64_t> lastTotalEntries_{ 0 };
		std::atomic<std::uint64_t> pathCopyPublishes_{ 0 };
		std::atomic<std::uint64_t> fullCopyPublishes_{ 0 };
		mutable std::atomic<std::uint64_t> staleDropped_{ 0 };
	};

	class SceneGraph {
	public:
		// 终稿 §二·法则 5：三条 Lane 是**绘制分层**，不是树外成员。
		//   Default  —— 参与容器树布局与裁剪（绝大多数控件）
		//   Floating —— 顶层绝对定位：不参与容器布局、不被裁（诊断/Toast/拖拽幽灵）
		//   Popup    —— 独立绘制 pass：按打开序号排序、模态捕获（菜单/下拉/对话框）
		enum class Lane {
			Default,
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
			defaultLane_.clear();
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
			case Lane::Floating:
				return floatingLane_;
			case Lane::Popup:
				return popupLane_;
			case Lane::Default:
			default:
				return defaultLane_;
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
			case Lane::Floating:
				return floatingLane_;
			case Lane::Popup:
				return popupLane_;
			case Lane::Default:
			default:
				return defaultLane_;
			}
		}

		std::unordered_map<UIComponent*, Node> nodes_;
		std::unordered_map<std::string, UIComponent*> idLookup_;
		std::vector<UIComponent*> defaultLane_;
		std::vector<UIComponent*> floatingLane_;
		std::vector<UIComponent*> popupLane_;
		std::vector<UIComponent*> focusOrder_;
	};


} // namespace fusion::ui

#endif  // FUSION_UI_CORE_SCENE_GRAPH_HPP
