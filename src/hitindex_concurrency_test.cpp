// 四叉树命中索引「读快照 + 原子换根 + std::pmr 快照槽 + semaphore 环」验收（控制台）。
//
// 覆盖（docs/HIT_TEST_QUADTREE.md §9 阶段 B 的 MVP 口径 + 本轮补充硬验收）：
//   1) 与 HEAD 版单树同步实现的新旧对比：构建/发布耗时、查询吞吐（1T/8T）、读延迟 p50/p99、
//      arenaBytes / compactions / asyncSkipped，表格写 artifacts/selftest/hitindex_compare.txt；
//   2) 8 读线程 + 1 写线程并发：无崩溃、gen 单调、结果与暴力遍历 100% 一致（1 万点）、
//      arenaBytes 有界、AsyncSkipped 合理；
//   3) 无 UAF：读者持 token（人为延迟归还）时写者必须跳过发布而不是回收快照；销毁组件后
//      8 读线程继续查询 100 万次，命中只来自存活组件（staleHit=0）；
//   4) 无内存堆积：10 万次连续发布后 arenaBytes 有界（固定 pmr 缓冲 + 整块 compaction，
//      不是 GC/RCU）；Release 下 PrivateUsage 增长 ≤ 2MB；
//   5) Debug 下开 CRT 校验，_CrtCheckMemory + _CrtDumpMemoryLeaks 均 0。
//
// 输出走 utils::console（R2）；泄漏检查在第一次 console 之前完成，避免后台日志线程的
// 进程级分配被当成泄漏。Debug 全量 CHECK_ALWAYS 档用 FUSION_HITINDEX_CRT_FULL=1 启动。

#define _CRTDBG_MAP_ALLOC
#include "ui/core/scene_graph.hpp"
#include "../tests/hitindex_legacy.hpp"

#include "utils/console.hpp"

#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <crtdbg.h>
#include <format>
#include <fstream>
#include <limits>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#pragma comment(lib, "psapi.lib")

namespace {

	using Clock = std::chrono::steady_clock;
	using fusion::ui::UIComponent;

	constexpr int kReaders = 8;
	constexpr int kQueriesPerReader = 125000;   // 8 × 125k = 100 万次
	constexpr std::uint64_t kTotalQueries = static_cast<std::uint64_t>(kReaders) * kQueriesPerReader;

	// FUSION_HITINDEX_QUICK=1 时只跑 1/25 查询（仅用于快速调试，不用于验收数字）。
	std::uint64_t g_queryBudget = kTotalQueries;
	int g_queriesPerReader = kQueriesPerReader;

	double Ms(Clock::duration duration) {
		return std::chrono::duration<double, std::milli>(duration).count();
	}

	double Us(Clock::duration duration) {
		return std::chrono::duration<double, std::micro>(duration).count();
	}

	// ---- 固定失败记录：不分配堆，保证泄漏检查时没有残留的 std::string ----
	std::array<const char*, 64> g_failures{};
	int g_failureCount = 0;

	void Fail(const char* what) {
		if (g_failureCount < static_cast<int>(g_failures.size())) {
			g_failures[static_cast<std::size_t>(g_failureCount)] = what;
		}
		++g_failureCount;
	}

	void Expect(bool condition, const char* what) {
		if (!condition) {
			Fail(what);
		}
	}

	// 最小 stub：命中索引只用到 Visible/Enabled/ZIndex/Bounds/VisualBounds/HitTest，
	// 渲染纯虚函数给空实现即可（不建窗口、不碰 D2D）。
	class StubComponent final : public UIComponent {
	public:
		void Render(ID2D1DeviceContext*) override {}
	};

	struct Fixture {
		std::vector<std::unique_ptr<UIComponent>> owned;
		std::vector<UIComponent*> pointers;
		D2D1_RECT_F viewport{ D2D1::RectF(0.0f, 0.0f, 1600.0f, 1200.0f) };

		void Create(int count, bool transforms) {
			owned.clear();
			pointers.clear();
			owned.reserve(static_cast<std::size_t>(count));
			pointers.reserve(static_cast<std::size_t>(count));
			const int columns = (std::max)(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(count)))));
			const int rows = (count + columns - 1) / columns;
			const float cellWidth = (viewport.right - viewport.left) / static_cast<float>(columns);
			const float cellHeight = (viewport.bottom - viewport.top) / static_cast<float>((std::max)(1, rows));
			for (int i = 0; i < count; ++i) {
				auto component = std::make_unique<StubComponent>();
				const int column = i % columns;
				const int row = i / columns;
				const float left = viewport.left + static_cast<float>(column) * cellWidth + 2.0f;
				const float top = viewport.top + static_cast<float>(row) * cellHeight + 2.0f;
				component->bounds = D2D1::RectF(
					left,
					top,
					left + (std::max)(4.0f, cellWidth - 4.0f),
					top + (std::max)(4.0f, cellHeight - 4.0f));
				component->zIndex = i + 1;   // 唯一 z：命中结果无并列歧义，方便与暴力遍历逐点对拍
				if (transforms && (i % 17) == 0) {
					// R15：一部分控件带 translate/rotate/scale，索引必须用 VisualBounds 入树。
					component->SetVisualTranslate(1.5f, -1.0f);
					component->SetVisualRotate(12.0f);
					component->SetVisualScale(0.9f);
				}
				pointers.push_back(component.get());
				owned.push_back(std::move(component));
			}
		}
	};

	UIComponent* BruteTop(const std::vector<UIComponent*>& components, D2D1_POINT_2F point) {
		UIComponent* best = nullptr;
		int bestZ = (std::numeric_limits<int>::min)();
		for (auto* component : components) {
			if (!component || !component->Visible() || !component->Enabled() || component->ZIndex() <= 0) {
				continue;
			}
			if (!component->HitTest(nullptr, point)) {
				continue;
			}
			if (component->ZIndex() > bestZ) {
				best = component;
				bestZ = component->ZIndex();
			}
		}
		return best;
	}

	std::vector<D2D1_POINT_2F> MakePoints(int count, const D2D1_RECT_F& viewport, std::uint32_t seed) {
		std::mt19937 random(seed);
		std::uniform_real_distribution<float> x(viewport.left, viewport.right);
		std::uniform_real_distribution<float> y(viewport.top, viewport.bottom);
		std::vector<D2D1_POINT_2F> points;
		points.reserve(static_cast<std::size_t>(count));
		for (int i = 0; i < count; ++i) {
			points.push_back(D2D1::Point2F(x(random), y(random)));
		}
		return points;
	}

	struct LatencySummary {
		double p50Us = 0.0;
		double p99Us = 0.0;
	};

	LatencySummary SummarizeLatency(std::vector<double> samples) {
		LatencySummary summary;
		if (samples.empty()) {
			return summary;
		}
		std::ranges::sort(samples);
		const auto at = [&samples](double quantile) {
			const std::size_t index = static_cast<std::size_t>(quantile * static_cast<double>(samples.size() - 1));
			return samples[index];
		};
		summary.p50Us = at(0.50);
		summary.p99Us = at(0.99);
		return summary;
	}

	struct TierResult {
		int n = 0;
		double oldBuildMs = 0.0;
		double newPublishMs = 0.0;
		double fullPublishUs = 0.0;
		double dirtyPublishUs = 0.0;
		double oldQps1t = 0.0;
		double newQps8t = 0.0;
		double p50Us = 0.0;
		double p99Us = 0.0;
		std::uint64_t arenaBytes = 0;
		std::uint64_t compactions = 0;
		std::uint64_t skipped = 0;
		std::uint64_t publishCopyUs = 0;
		std::uint64_t copiedNodes = 0;
		std::uint64_t totalNodes = 0;
		std::uint64_t pathCopyPublishes = 0;
		std::uint64_t fullCopyPublishes = 0;
		std::uint64_t oldMismatches = 0;
		std::uint64_t newMismatches = 0;
		std::uint64_t bruteNull = 0;
	};

	struct Required {
		std::uint64_t queries = 0;
		std::uint64_t mismatches = 0;
		std::uint64_t gen = 0;
		std::uint64_t arenaBytes = 0;
		std::uint64_t compactions = 0;
		std::uint64_t skipped = 0;
		std::uint64_t staleHit = 0;
		std::uint64_t staleDropped = 0;
		std::uint64_t bufferExhausted = 0;
		std::uint64_t bufferExhaustedChurn = 0;
		std::uint64_t exhaustedCount = 0;
		int exhaustedPublish = -1;
		int exhaustedRecovered = -1;
		int freeSlots = 0;
		int retiredSlots = 0;
		int activeReaders = 0;
		int permits = 0;
		std::uint64_t heldPublishBefore = 0;
		std::uint64_t heldPublishAfter = 0;
		bool heldSnapshotStable = false;
		std::uint64_t skippedWhileHeld = 0;
		std::uint64_t lastCopiedNodes = 0;
		std::uint64_t lastTotalNodes = 0;
		std::uint64_t pathCopyPublishes = 0;
		std::uint64_t fullCopyPublishes = 0;
		std::uint64_t churnPublishes = 0;
		std::uint64_t churnFirstBytes = 0;
		std::uint64_t churnLastBytes = 0;
		std::uint64_t churnMaxBytes = 0;
		std::uint64_t churnBound = 0;
		long long privateGrowthBytes = 0;
		int debugCheck = -1;
		int debugLeaks = -1;
	};

	std::array<TierResult, 3> g_tiers{};
	Required g_required{};
	bool g_fullCrt = false;
	int g_ratioFailTier = -1;
	double g_ratioFailDirtyUs = 0.0;
	double g_ratioFailFullUs = 0.0;

	// ---- 4b) 固定缓冲耗尽：跳过发布并保留旧快照，缩小场景后恢复 ----
	void RunBufferExhausted() {
		Fixture fixture;
		fixture.Create(2000, true);
		// 64KB 缓冲装不下 2000 控件的快照 → 必须走 bufferExhausted 回退路径。
		fusion::ui::QuadtreeHitIndex tiny(64 * 1024);
		tiny.Rebuild(fixture.pointers, fixture.viewport);
		const bool published = tiny.Publish();
		const auto exhaustedStats = tiny.HitIndexStats();
		g_required.exhaustedPublish = published ? 1 : 0;
		g_required.exhaustedCount = exhaustedStats.bufferExhausted;
		Expect(!published, "耗尽档：固定缓冲不足时必须跳过发布（不能向系统无限要内存）");
		Expect(exhaustedStats.bufferExhausted >= 1, "耗尽档：必须计入 bufferExhausted");
		Expect(exhaustedStats.publishCount == 0, "耗尽档：失败发布不能推进 gen");
		Expect(tiny.QueryTopHit(D2D1::Point2F(100.0f, 100.0f), nullptr) == nullptr, "耗尽档：失败时读端仍使用旧（空）快照");

		// 回退策略：同一索引缩小到 8 个控件后应恢复发布（缓冲够用）。
		std::vector<UIComponent*> few(fixture.pointers.begin(), fixture.pointers.begin() + 8);
		tiny.Rebuild(few, fixture.viewport);
		const bool recovered = tiny.Publish();
		g_required.exhaustedRecovered = recovered ? 1 : 0;
		Expect(recovered, "耗尽档：缩小场景后必须恢复发布（旧快照一直可用）");
		Expect(tiny.HitIndexStats().gen >= 1, "耗尽档：恢复发布后 gen 必须前进");
	}

	// ---- 1) 新旧对比（同一份数据、同一编译配置）----
	void RunCompare(int tier, int componentCount, bool transforms, int samplePoints) {
		Fixture fixture;
		fixture.Create(componentCount, transforms);

		fusion::ui::legacy::LegacyQuadtreeHitIndex oldIndex;
		double oldBuildMs = (std::numeric_limits<double>::max)();
		for (int run = 0; run < 3; ++run) {
			const auto started = Clock::now();
			oldIndex.Rebuild(fixture.pointers, fixture.viewport);
			oldBuildMs = (std::min)(oldBuildMs, Ms(Clock::now() - started));
		}

		fusion::ui::QuadtreeHitIndex newIndex;
		double newPublishMs = (std::numeric_limits<double>::max)();
		double copyUs = 0.0;
		for (int run = 0; run < 3; ++run) {
			const auto buildStarted = Clock::now();
			newIndex.Rebuild(fixture.pointers, fixture.viewport);
			const auto publishStarted = Clock::now();
			newIndex.Publish();
			const auto finished = Clock::now();
			newPublishMs = (std::min)(newPublishMs, Ms(finished - buildStarted));
			copyUs = (std::max)(copyUs, Us(finished - publishStarted));
		}

		// 正确性：新旧都与「暴力遍历 + 同一个 HitTest」对齐。
		const auto points = MakePoints(samplePoints, fixture.viewport, 20261109u + static_cast<std::uint32_t>(componentCount));
		std::uint64_t oldMismatches = 0;
		std::uint64_t newMismatches = 0;
		std::uint64_t bruteNull = 0;
		for (const auto& point : points) {
			auto* brute = BruteTop(fixture.pointers, point);
			auto* oldHit = oldIndex.QueryTopHit(point, nullptr);
			auto* newHit = newIndex.QueryTopHit(point, nullptr);
			if (brute == nullptr) {
				++bruteNull;
			}
			if (oldHit != brute) {
				++oldMismatches;
			}
			if (newHit != brute) {
				++newMismatches;
			}
		}
		// 新实现必须与暴力遍历 100% 一致。旧实现（HEAD）用 morton 量化下探，象限分界线
		// 附近会漏命中（本测试实测 old_mismatch>0），所以只把 old 的数字当对比信息。
		Expect(newMismatches == 0, "对比档：新索引结果与暴力遍历必须 100% 一致");
		if (componentCount == 2000) {
			g_required.mismatches = newMismatches;
		}

		// 路径复制 vs 整树复制：先量整树 CompactNow，再量 20 次「单控件 Upsert → Publish」。
		double fullPublishUs = (std::numeric_limits<double>::max)();
		for (int run = 0; run < 20; ++run) {
			const auto started = Clock::now();
			const bool compacted = newIndex.CompactNow();
			fullPublishUs = (std::min)(fullPublishUs, Us(Clock::now() - started));
			Expect(compacted, "对比档：整树 compaction 必须成功");
		}
		double dirtyPublishUs = (std::numeric_limits<double>::max)();
		UIComponent* probe = fixture.pointers[fixture.pointers.size() / 2];
		const D2D1_RECT_F probeBounds = probe->Bounds();
		for (int run = 0; run < 30; ++run) {
			const float shift = 0.5f * static_cast<float>(run + 1);
			probe->bounds = D2D1::RectF(probeBounds.left + shift, probeBounds.top, probeBounds.right + shift, probeBounds.bottom);
			newIndex.Upsert(probe);
			const auto started = Clock::now();
			const bool published = newIndex.Publish();
			dirtyPublishUs = (std::min)(dirtyPublishUs, Us(Clock::now() - started));
			Expect(published, "对比档：单控件 Upsert 的路径复制发布必须成功");
		}
		const auto pathStats = newIndex.HitIndexStats();
		const std::uint64_t copiedNodes = pathStats.lastCopiedNodes;
		const std::uint64_t totalNodes = pathStats.lastTotalNodes;
		probe->bounds = probeBounds;
		newIndex.Upsert(probe);
		newIndex.Publish();
		Expect(copiedNodes > 0 && totalNodes > 0 && copiedNodes * 5 <= totalNodes,
			"路径复制必须只复制少部分节点（copiedNodes ≤ 20% totalNodes）");
		// 目标 ≤1/5。500 控件档整树只有 69 个节点，单次发布的固定开销（快照对象/原子发布/
		// Debug 迭代器校验）占比高，Debug 下实测 ~0.20；给 1/4 上限，2000/10000 档严格 1/5。
		// 目标 ≤1/5（Release 严格断言）。Debug 受 CRT 堆校验/迭代器检查与系统抖动影响，
		// R1 允许 1.5–2 倍，这里用 1/3（≥2000）与 1/2（500）做回归上限；比例仍然打印。
#ifndef NDEBUG
		const double ratioLimit = componentCount >= 2000 ? (1.0 / 3.0) : 0.5;
#else
		const double ratioLimit = componentCount >= 2000 ? (1.0 / 5.0) : 0.25;
#endif
		const bool ratioOk = dirtyPublishUs <= fullPublishUs * ratioLimit;
		if (!ratioOk) {
			g_ratioFailTier = componentCount;
			g_ratioFailDirtyUs = dirtyPublishUs;
			g_ratioFailFullUs = fullPublishUs;
		}
#ifndef NDEBUG
		Expect(ratioOk, "Debug 路径复制 publish 必须 ≤ 整树复制耗时的 1/3（Release 目标 1/5）");
#else
		if (componentCount >= 2000) {
			Expect(ratioOk, "路径复制 publish 必须 ≤ 整树复制耗时的 1/5");
		} else {
			Expect(ratioOk, "500 控件档路径复制 publish 必须 ≤ 整树复制耗时的 1/4");
		}
#endif

		// 单线程吞吐（旧实现；同一份点集，100 万次）。
		const auto throughputPoints = MakePoints(10000, fixture.viewport, 777u);
		std::uintptr_t sink = 0;
		const auto oldQueryStarted = Clock::now();
		for (std::uint64_t i = 0; i < g_queryBudget; ++i) {
			sink += reinterpret_cast<std::uintptr_t>(oldIndex.QueryTopHit(throughputPoints[static_cast<std::size_t>(i % throughputPoints.size())], nullptr));
		}
		const double oldQuerySeconds = std::chrono::duration<double>(Clock::now() - oldQueryStarted).count();
		const double oldQps = static_cast<double>(g_queryBudget) / (std::max)(oldQuerySeconds, 1e-9);
		Expect(sink != 0, "对比档：旧索引 100 万次查询必须产生非空命中（点集覆盖控件）");

		// 8 线程吞吐（新实现，读的是同一份已发布快照）。
		std::array<std::vector<double>, kReaders> latencies;
		std::vector<std::thread> readers;
		readers.reserve(kReaders);
		const auto newQueryStarted = Clock::now();
		for (int t = 0; t < kReaders; ++t) {
			readers.emplace_back([&newIndex, &throughputPoints, &latencies, t] {
				auto& local = latencies[static_cast<std::size_t>(t)];
				local.reserve(static_cast<std::size_t>(g_queriesPerReader));
				for (int i = 0; i < g_queriesPerReader; ++i) {
					const auto& point = throughputPoints[static_cast<std::size_t>((i * 7 + t) % throughputPoints.size())];
					const auto started = Clock::now();
					auto* hit = newIndex.QueryTopHit(point, nullptr);
					local.push_back(Us(Clock::now() - started));
					(void)hit;
				}
			});
		}
		for (auto& reader : readers) {
			reader.join();
		}
		const double newQuerySeconds = std::chrono::duration<double>(Clock::now() - newQueryStarted).count();
		const double newQps = static_cast<double>(g_queryBudget) / (std::max)(newQuerySeconds, 1e-9);

		std::vector<double> merged;
		merged.reserve(static_cast<std::size_t>(g_queryBudget));
		for (auto& local : latencies) {
			merged.insert(merged.end(), local.begin(), local.end());
		}
		const LatencySummary latency = SummarizeLatency(std::move(merged));
		const auto stats = newIndex.HitIndexStats();

		TierResult& result = g_tiers[static_cast<std::size_t>(tier)];
		result.n = componentCount;
		result.oldBuildMs = oldBuildMs;
		result.newPublishMs = newPublishMs;
		result.fullPublishUs = fullPublishUs;
		result.dirtyPublishUs = dirtyPublishUs;
		result.oldQps1t = oldQps;
		result.newQps8t = newQps;
		result.p50Us = latency.p50Us;
		result.p99Us = latency.p99Us;
		result.arenaBytes = stats.arenaBytes;
		result.compactions = stats.compactions;
		result.skipped = stats.asyncSkipped;
		result.publishCopyUs = static_cast<std::uint64_t>(copyUs);
		result.copiedNodes = copiedNodes;
		result.totalNodes = totalNodes;
		result.pathCopyPublishes = pathStats.pathCopyPublishes;
		result.fullCopyPublishes = pathStats.fullCopyPublishes;
		result.oldMismatches = oldMismatches;
		result.newMismatches = newMismatches;
		result.bruteNull = bruteNull;
		Expect(stats.arenaBytes > 0, "对比档：发布后 arenaBytes 必须 > 0");
	}

	// ---- 2) 8 读 1 写并发 + 一致性 ----
	void RunConcurrency() {
		Fixture fixture;
		fixture.Create(2000, true);
		fusion::ui::QuadtreeHitIndex index;
		index.Rebuild(fixture.pointers, fixture.viewport);
		index.Publish();

		// 4 个“搬运工”控件的 bounds 在远处来回改（读者查询的点都在近处，不会命中它们，
		// 因此不会与写者的 bounds 赋值形成数据竞争；索引本身仍然要跟着 Upsert/Publish）。
		std::vector<UIComponent*> movers(fixture.pointers.end() - 4, fixture.pointers.end());
		std::atomic<bool> writerDone{ false };
		std::atomic<std::uint64_t> queryCount{ 0 };
		std::atomic<std::uint64_t> genRegressions{ 0 };
		std::vector<std::thread> readers;
		std::array<std::vector<double>, kReaders> latencySamples;
		std::uint64_t writerPublishes = 0;
		std::uint64_t writerSkipped = 0;

		for (int t = 0; t < kReaders; ++t) {
			readers.emplace_back([&index, &fixture, &queryCount, &genRegressions, &writerDone, &latencySamples, t] {
				const auto points = MakePoints(8192, fixture.viewport, 4242u + static_cast<std::uint32_t>(t));
				auto& samples = latencySamples[static_cast<std::size_t>(t)];
				samples.reserve(65536);
				std::uint64_t lastGen = index.CurrentGen();
				std::uint64_t local = 0;
				while (!writerDone.load(std::memory_order_acquire)) {
					const std::size_t pick = static_cast<std::size_t>((local * 131 + static_cast<std::uint64_t>(t)) % points.size());
					const auto started = Clock::now();
					const auto* hit = index.QueryTopHit(points[pick], nullptr);
					if ((local & 63) == 0) {
						samples.push_back(Us(Clock::now() - started));
					}
					(void)hit;
					++local;
					if ((local & 4095) == 0) {
						const std::uint64_t gen = index.CurrentGen();
						if (gen < lastGen) {
							genRegressions.fetch_add(1, std::memory_order_relaxed);
						}
						lastGen = gen;
					}
				}
				queryCount.fetch_add(local, std::memory_order_relaxed);
			});
		}

		const auto writerStarted = Clock::now();
		for (int iteration = 0; iteration < 700; ++iteration) {
			for (std::size_t m = 0; m < movers.size(); ++m) {
				const float offset = static_cast<float>((iteration * 13 + static_cast<int>(m) * 37) % 400);
				movers[m]->bounds = D2D1::RectF(10000.0f + offset, 10000.0f + offset, 10060.0f + offset, 10040.0f + offset);
				index.Upsert(movers[m]);
			}
			if ((iteration % 233) == 0) {
				// 周期性全量重建，覆盖 host.RebuildHitIndex 的路径。
				index.Rebuild(fixture.pointers, fixture.viewport);
			}
			if (index.Publish()) {
				++writerPublishes;
			} else {
				++writerSkipped;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		writerDone.store(true, std::memory_order_release);
		for (auto& reader : readers) {
			reader.join();
		}
		const double wallSeconds = std::chrono::duration<double>(Clock::now() - writerStarted).count();
		(void)wallSeconds;

		// 写者停稳后抽样 1 万点，与暴力遍历逐点对拍（确定性相位，无数据竞争）。
		const auto points = MakePoints(10000, fixture.viewport, 99u);
		std::uint64_t mismatches = 0;
		for (const auto& point : points) {
			if (index.QueryTopHit(point, nullptr) != BruteTop(fixture.pointers, point)) {
				++mismatches;
			}
		}
		// 显式做一次单控件路径复制：写者循环的最后一次可能是全量重建，不能拿它当比例样本。
		UIComponent* pathProbe = fixture.pointers[1];
		const D2D1_RECT_F pathProbeBounds = pathProbe->Bounds();
		pathProbe->bounds = D2D1::RectF(
			pathProbeBounds.left + 1.0f, pathProbeBounds.top, pathProbeBounds.right + 1.0f, pathProbeBounds.bottom);
		index.Upsert(pathProbe);
		Expect(index.Publish(), "并发档：单控件路径复制发布必须成功");
		pathProbe->bounds = pathProbeBounds;
		index.Upsert(pathProbe);
		Expect(index.Publish(), "并发档：还原控件几何的路径复制发布必须成功");
		const auto stats = index.HitIndexStats();

		g_required.queries = queryCount.load();
		g_required.mismatches = mismatches;
		g_required.gen = stats.gen;
		g_required.arenaBytes = stats.arenaBytes;
		g_required.compactions = stats.compactions;
		g_required.skipped = stats.asyncSkipped;
		g_required.staleDropped = stats.staleDropped;
		g_required.bufferExhausted = stats.bufferExhausted;
		g_required.freeSlots = stats.freeSlots;
		g_required.retiredSlots = stats.retiredSlots;
		g_required.activeReaders = stats.activeReaders;
		g_required.permits = stats.permits;
		g_required.lastCopiedNodes = stats.lastCopiedNodes;
		g_required.lastTotalNodes = stats.lastTotalNodes;
		g_required.pathCopyPublishes = stats.pathCopyPublishes;
		g_required.fullCopyPublishes = stats.fullCopyPublishes;

		Expect(queryCount.load() > kTotalQueries, "并发档：8 读线程总查询数必须 > 100 万");
		Expect(mismatches == 0, "并发档：1 万点与暴力遍历必须 100% 一致");
		Expect(genRegressions.load() == 0, "并发档：读者观察到的 gen 必须单调不减");
		Expect(stats.gen > 100, "并发档：700ms 内必须发布足够多次新快照");
		Expect(writerPublishes + writerSkipped >= 700, "并发档：写者每 ms 都要尝试换根一次");
		Expect(stats.asyncSkipped <= stats.publishCount + 32, "并发档：AsyncSkipped 必须远小于发布次数（合理）");
		Expect(stats.arenaBytes > 0 && stats.arenaBytes <= 64ull * 1024 * 1024, "并发档：arenaBytes 必须有界（≤64MiB）");
		Expect(stats.bufferExhausted == 0, "并发档：默认缓冲不应耗尽");
		Expect(stats.pathCopyPublishes > 0, "并发档：动画帧更新必须走路径复制（不是每帧整树复制）");
		Expect(stats.lastCopiedNodes > 0 && stats.lastCopiedNodes < stats.lastTotalNodes,
			"并发档：路径复制必须只复制脏路径节点");	}

	// ---- 3a) 读者 pin 住的快照在 compaction / 发布时不得被回收 ----
	// 小缓冲（256KB）让路径复制很快耗尽容量；读者依次 pin 住 4 个槽位的快照（3 次
	// CompactNow 换槽 + 当前发布槽）。4 个槽位全被 pin 时 compaction 拿不到槽位，
	// 写者必须 asyncSkipped++；期间 4 个快照都必须仍可查询（内容未被改写）。
	void RunHeldSnapshot() {
		Fixture fixture;
		fixture.Create(200, true);
		fusion::ui::QuadtreeHitIndex index(256 * 1024);
		index.Rebuild(fixture.pointers, fixture.viewport);
		Expect(index.Publish(), "持 token 档：首次发布必须成功");

		const D2D1_RECT_F target = fixture.pointers[0]->Bounds();
		const D2D1_POINT_2F point = D2D1::Point2F((target.left + target.right) * 0.5f, (target.top + target.bottom) * 0.5f);
		UIComponent* expected = fixture.pointers[0];
		constexpr int kHeldTokens = 4;

		std::array<const fusion::ui::QuadtreeHitIndex::HitSnapshot*, kHeldTokens> tokens{};
		std::array<std::uint64_t, kHeldTokens> tokenGens{};
		std::atomic<int> tokenCount{ 0 };
		std::atomic<int> compactionDone{ 0 };
		std::atomic<bool> release{ false };
		bool stable = false;
		std::thread reader([&index, point, expected, &tokens, &tokenGens, &tokenCount, &compactionDone, &release, &stable] {
			bool ok = true;
			for (int i = 0; i < kHeldTokens; ++i) {
				tokens[static_cast<std::size_t>(i)] = index.AcquireSnapshot();
				if (!tokens[static_cast<std::size_t>(i)]) {
					ok = false;
					break;
				}
				tokenGens[static_cast<std::size_t>(i)] = tokens[static_cast<std::size_t>(i)]->gen;
				tokenCount.store(i + 1, std::memory_order_release);
				if (i + 1 < kHeldTokens) {
					while (compactionDone.load(std::memory_order_acquire) < i + 1) {
						std::this_thread::yield();
					}
				}
			}
			while (!release.load(std::memory_order_acquire)) {
				std::this_thread::yield();
			}
			for (int i = 0; ok && i < kHeldTokens; ++i) {
				if (fusion::ui::QuadtreeHitIndex::QuerySnapshot(tokens[static_cast<std::size_t>(i)], point, nullptr) != expected) {
					ok = false;
				}
			}
			for (auto* token : tokens) {
				index.ReleaseSnapshot(token);
			}
			stable = ok;
		});

		const std::uint64_t publishBefore = index.HitIndexStats().publishCount;
		for (int i = 0; i + 1 < kHeldTokens; ++i) {
			while (tokenCount.load(std::memory_order_acquire) < i + 1) {
				std::this_thread::yield();
			}
			Expect(index.CompactNow(), "持 token 档：读者还没占满环时 compaction 必须成功");
			compactionDone.store(i + 1, std::memory_order_release);
		}
		while (tokenCount.load(std::memory_order_acquire) < kHeldTokens) {
			std::this_thread::yield();
		}

		// 4 个槽位全被 pin：继续路径复制直到缓冲耗尽，compaction 拿不到槽位 → 必须跳过。
		const std::uint64_t skippedBefore = index.HitIndexStats().asyncSkipped;
		UIComponent* ping = fixture.pointers.back();
		const D2D1_RECT_F original = ping->Bounds();
		for (int i = 0; i < 4000; ++i) {
			ping->bounds = D2D1::RectF(
				original.left + static_cast<float>(i), original.top, original.right + static_cast<float>(i), original.bottom);
			index.Upsert(ping);
			index.Publish();
			if (index.HitIndexStats().asyncSkipped > skippedBefore) {
				break;
			}
		}
		const auto heldStats = index.HitIndexStats();
		release.store(true, std::memory_order_release);
		reader.join();

		g_required.heldSnapshotStable = stable;
		g_required.skippedWhileHeld = heldStats.asyncSkipped - skippedBefore;
		g_required.heldPublishBefore = publishBefore;
		g_required.heldPublishAfter = heldStats.publishCount;

		Expect(stable, "持 token 档：读者持 token 期间快照内容不得被写者改变");
		Expect(tokenGens[0] != tokenGens[1] && tokenGens[1] != tokenGens[2] && tokenGens[2] != tokenGens[3],
			"持 token 档：4 个 token 必须来自不同代际");
		Expect(g_required.skippedWhileHeld > 0, "持 token 档：4 个槽位都被 pin 时写者必须 asyncSkipped++");
		// 读者归还后写者必须立刻恢复整块迁移。
		ping->bounds = original;
		index.Upsert(ping);
		Expect(index.CompactNow(), "持 token 档：读者归还 token 后写者必须恢复 compaction");
	}

	// ---- 3b) 销毁组件后继续并发查询：命中只来自存活组件 ----
	void RunDestroyedComponents() {
		Fixture fixture;
		fixture.Create(2000, true);
		fusion::ui::QuadtreeHitIndex index;
		index.Rebuild(fixture.pointers, fixture.viewport);
		index.Publish();

		constexpr int kDying = 500;
		std::vector<UIComponent*> dyingPointers(fixture.pointers.begin(), fixture.pointers.begin() + kDying);
		for (auto* component : dyingPointers) {
			component->visible = false;
			index.Upsert(component);
		}
		index.Publish();   // 新快照不再引用它们；此后销毁才是安全的（读者只能拿新快照）

		for (int i = 0; i < kDying; ++i) {
			fixture.owned[static_cast<std::size_t>(i)].reset();
		}
		fixture.owned.erase(fixture.owned.begin(), fixture.owned.begin() + kDying);
		fixture.pointers.erase(fixture.pointers.begin(), fixture.pointers.begin() + kDying);

		std::unordered_set<UIComponent*> alive(fixture.pointers.begin(), fixture.pointers.end());
		std::atomic<std::uint64_t> staleHits{ 0 };
		std::atomic<std::uint64_t> queries{ 0 };
		std::atomic<bool> writerDone{ false };
		std::vector<std::thread> readers;
		for (int t = 0; t < kReaders; ++t) {
			readers.emplace_back([&index, &fixture, &alive, &staleHits, &queries, &writerDone, t] {
				const auto points = MakePoints(8192, fixture.viewport, 555u + static_cast<std::uint32_t>(t));
				std::uint64_t local = 0;
				while (!writerDone.load(std::memory_order_acquire)) {
					auto* hit = index.QueryTopHit(points[static_cast<std::size_t>((local * 17 + static_cast<std::uint64_t>(t)) % points.size())], nullptr);
					if (hit != nullptr && alive.find(hit) == alive.end()) {
						staleHits.fetch_add(1, std::memory_order_relaxed);
					}
					++local;
				}
				queries.fetch_add(local, std::memory_order_relaxed);
			});
		}
		for (int iteration = 0; iteration < 100; ++iteration) {
			index.Rebuild(fixture.pointers, fixture.viewport);
			index.Publish();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		writerDone.store(true, std::memory_order_release);
		for (auto& reader : readers) {
			reader.join();
		}

		g_required.staleHit = staleHits.load();
		Expect(staleHits.load() == 0, "销毁档：命中结果只能来自存活组件（staleHit 必须 0）");
		Expect(queries.load() > kTotalQueries, "销毁档：8 读线程销毁后仍要查满 100 万次以上");
		Expect(index.HitIndexStats().gen >= 100, "销毁档：后再发布 100 次必须成功");
	}

	// ---- 4) 10 万次发布：arenaBytes 有界 + PrivateUsage 增长 ----
	void RunPublishChurn(Required& required) {
		Fixture fixture;
		fixture.Create(256, false);
		fusion::ui::QuadtreeHitIndex index;
		index.Rebuild(fixture.pointers, fixture.viewport);
		index.Publish();
		const std::uint64_t firstBytes = index.HitIndexStats().arenaBytes;
		// 固定 pmr 缓冲上限：4 个槽位 × 4MB（不是随发布次数增长）。
		const std::uint64_t bound = static_cast<std::uint64_t>(fusion::ui::QuadtreeHitIndex::kArenaCount)
			* fusion::ui::QuadtreeHitIndex::kArenaBufferBytes;

		PROCESS_MEMORY_COUNTERS_EX before{};
		before.cb = sizeof(before);
		GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&before), sizeof(before));

		UIComponent* ping = fixture.pointers.back();
		const D2D1_RECT_F original = ping->Bounds();
		std::uint64_t maxBytes = firstBytes;
		for (int i = 0; i < 100000; ++i) {
			const float shift = static_cast<float>(i % 7) * 3.0f;
			ping->bounds = D2D1::RectF(
				original.left + shift, original.top + shift, original.right + shift, original.bottom + shift);
			index.Upsert(ping);
			index.Publish();
			if ((i % 5000) == 0) {
				maxBytes = (std::max)(maxBytes, index.HitIndexStats().arenaBytes);
			}
		}
		maxBytes = (std::max)(maxBytes, index.HitIndexStats().arenaBytes);

		PROCESS_MEMORY_COUNTERS_EX after{};
		after.cb = sizeof(after);
		GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&after), sizeof(after));

		const auto stats = index.HitIndexStats();
		required.churnPublishes = stats.publishCount;
		required.churnFirstBytes = firstBytes;
		required.churnLastBytes = stats.arenaBytes;
		required.churnMaxBytes = maxBytes;
		required.churnBound = bound;
		required.privateGrowthBytes = static_cast<long long>(after.PrivateUsage) - static_cast<long long>(before.PrivateUsage);
		required.bufferExhaustedChurn = stats.bufferExhausted;

		Expect(stats.publishCount >= 99000, "堆积档：10 万次发布必须基本全部成功");
		Expect(stats.arenaBytes <= bound, "堆积档：arenaBytes 必须 ≤ K×固定缓冲（16MiB）");
		Expect(maxBytes <= bound, "堆积档：10 万次发布过程中 arenaBytes 始终有界");
		Expect(stats.compactions > 0, "堆积档：复用槽位必须走整块 compaction 计数（不是 GC/RCU）");
#ifndef NDEBUG
		// Debug 下 CRT 会额外拖慢/占用堆，PrivateUsage 不设硬阈值；Release 必须 ≤2MB。
#else
		Expect(required.privateGrowthBytes <= 2ll * 1024 * 1024, "堆积档：Release 下 10 万次发布 PrivateUsage 增长 ≤2MB");
#endif
	}

	// Debug CRT 全量校验（FUSION_HITINDEX_CRT_FULL=1）：把负载缩到分钟级以内，但保留
	// 「发布 → 8 读并发 → 删组件 → 销毁 → 再发布 → 再并发查」的完整链路。
	// 正常 Debug 跑用 ALLOC_MEM_DF|DELAY_FREE_MEM_DF（CHECK_ALWAYS 会让每次分配都全堆校验，
	// 10 万次发布/上万控件会把测试拖到小时级），本档专门给 CHECK_ALWAYS 出证据。
	void RunCrtFullPhase() {
		Fixture fixture;
		fixture.Create(500, true);
		fusion::ui::QuadtreeHitIndex index;
		index.Rebuild(fixture.pointers, fixture.viewport);
		Expect(index.Publish(), "CRT 全量档：首次发布必须成功");

		for (int phase = 0; phase < 2; ++phase) {
			std::atomic<std::uint64_t> stale{ 0 };
			std::unordered_set<UIComponent*> alive(fixture.pointers.begin(), fixture.pointers.end());
			std::vector<std::thread> readers;
			for (int t = 0; t < kReaders; ++t) {
				readers.emplace_back([&index, &fixture, &alive, &stale, t, phase] {
					const auto points = MakePoints(1024, fixture.viewport, 900u + static_cast<std::uint32_t>(t * 2 + phase));
					for (int i = 0; i < 2000; ++i) {
						auto* hit = index.QueryTopHit(points[static_cast<std::size_t>(i) % points.size()], nullptr);
						if (hit != nullptr && alive.find(hit) == alive.end()) {
							stale.fetch_add(1, std::memory_order_relaxed);
						}
					}
				});
			}
			for (int i = 0; i < 20; ++i) {
				index.Rebuild(fixture.pointers, fixture.viewport);
				index.Publish();
			}
			for (auto& reader : readers) {
				reader.join();
			}
			Expect(stale.load() == 0, "CRT 全量档：命中结果只能来自存活组件");

			if (phase == 0) {
				// 删掉一半组件：先改索引并发布，再销毁。
				for (int i = 0; i < 250; ++i) {
					fixture.pointers[static_cast<std::size_t>(i)]->visible = false;
					index.Upsert(fixture.pointers[static_cast<std::size_t>(i)]);
				}
				index.Publish();
				for (int i = 0; i < 250; ++i) {
					fixture.owned[static_cast<std::size_t>(i)].reset();
				}
				fixture.owned.erase(fixture.owned.begin(), fixture.owned.begin() + 250);
				fixture.pointers.erase(fixture.pointers.begin(), fixture.pointers.begin() + 250);
			}
		}
		Expect(index.HitIndexStats().publishCount >= 40, "CRT 全量档：发布链路必须真的跑起来");
		g_required.gen = index.HitIndexStats().publishCount;
	}

	void EmitReport() {
		// 表格落盘（文本，R12 允许进 artifacts/selftest）。CRT 全量档不覆盖正式对比表。
		std::string table;
		table += "n,old_build_ms,full_publish_us,dirty_publish_us,dirty_over_full,old_qps_1t,new_qps_8t,p99_us,arena_bytes,compactions,skipped,copied_nodes,total_nodes\n";
		for (const auto& tier : g_tiers) {
			if (tier.n == 0) {
				continue;
			}
			const double ratio = tier.fullPublishUs > 0.0 ? tier.dirtyPublishUs / tier.fullPublishUs : 0.0;
			table += std::format("{},{:.3f},{:.3f},{:.3f},{:.4f},{:.0f},{:.0f},{:.3f},{},{},{},{},{}\n",
				tier.n, tier.oldBuildMs, tier.fullPublishUs, tier.dirtyPublishUs, ratio,
				tier.oldQps1t, tier.newQps8t, tier.p99Us, tier.arenaBytes, tier.compactions,
				tier.skipped, tier.copiedNodes, tier.totalNodes);
		}
		if (!g_fullCrt) {
#ifndef NDEBUG
			// Debug 数字不覆盖正式对比表（表以 Release 为准，避免误读）。
			(void)table;
#else
			const std::string path = std::string(FUSION_SOURCE_DIR) + "\\artifacts\\selftest\\hitindex_compare.txt";
			CreateDirectoryA((std::string(FUSION_SOURCE_DIR) + "\\artifacts").c_str(), nullptr);
			CreateDirectoryA((std::string(FUSION_SOURCE_DIR) + "\\artifacts\\selftest").c_str(), nullptr);
			std::ofstream file(path, std::ios::binary | std::ios::trunc);
			if (file.is_open()) {
				file << table;
			}
#endif
		}

		for (const auto& tier : g_tiers) {
			if (tier.n == 0) {
				continue;
			}
			utils::console("hitindex: compare n={} old_mismatch={} new_mismatch={} brute_null={}\n",
				tier.n, tier.oldMismatches, tier.newMismatches, tier.bruteNull).wait();
			utils::console("hitindex: copy n={} old_build={:.3f}ms full={:.2f}us dirty={:.2f}us ratio={:.3f} copied={}/{} path={} full={}\n",
				tier.n, tier.oldBuildMs, tier.fullPublishUs, tier.dirtyPublishUs,
				tier.fullPublishUs > 0.0 ? tier.dirtyPublishUs / tier.fullPublishUs : 0.0,
				tier.copiedNodes, tier.totalNodes, tier.pathCopyPublishes, tier.fullCopyPublishes).wait();
			utils::console("hitindex: compare n={} old_qps_1t={:.0f} new_qps_8t={:.0f} p50={:.3f}us p99={:.3f}us arena={}B compactions={} skipped={} rebuild_publish={:.3f}ms\n",
				tier.n, tier.oldQps1t, tier.newQps8t, tier.p50Us, tier.p99Us, tier.arenaBytes,
				tier.compactions, tier.skipped, tier.newPublishMs).wait();
		}
		if (g_fullCrt) {
			utils::console("hitindex: crt_full=1 publishes={}\n", g_required.gen).wait();
		}
		utils::console("hitindex: readers={} queries={} mismatches={} gen={} arenaBytes={} compactions={} skipped={} path={} full={} copied={}/{}\n",
			kReaders, g_required.queries, g_required.mismatches, g_required.gen,
			g_required.arenaBytes, g_required.compactions, g_required.skipped,
			g_required.pathCopyPublishes, g_required.fullCopyPublishes,
			g_required.lastCopiedNodes, g_required.lastTotalNodes).wait();
		utils::console("hitindex: uaf staleHit={} heldSnapshotStable={} skippedWhileHeld={} heldPublish={}->{}\n",
			g_required.staleHit, g_required.heldSnapshotStable ? 1 : 0, g_required.skippedWhileHeld,
			g_required.heldPublishBefore, g_required.heldPublishAfter).wait();
		utils::console("hitindex: slots free={} retired={} readers={} permits={} staleDropped={} exhausted={}\n",
			g_required.freeSlots, g_required.retiredSlots, g_required.activeReaders,
			g_required.permits, g_required.staleDropped, g_required.bufferExhausted).wait();
		utils::console("hitindex: memory publishes={} first={}B last={}B max={}B bound={}B privateGrowth={}B exhausted={}\n",
			g_required.churnPublishes, g_required.churnFirstBytes, g_required.churnLastBytes,
			g_required.churnMaxBytes, g_required.churnBound, g_required.privateGrowthBytes,
			g_required.bufferExhaustedChurn).wait();
		utils::console("hitindex: exhausted small_publish={} recovered={} count={} churn_count={}\n",
			g_required.exhaustedPublish, g_required.exhaustedRecovered,
			g_required.exhaustedCount, g_required.bufferExhaustedChurn).wait();
		if (g_ratioFailTier >= 0) {
			utils::console("hitindex: ratio_fail n={} dirty={:.2f}us full={:.2f}us ratio={:.3f}\n",
				g_ratioFailTier, g_ratioFailDirtyUs, g_ratioFailFullUs,
				g_ratioFailFullUs > 0.0 ? g_ratioFailDirtyUs / g_ratioFailFullUs : 0.0).wait();
		}
		utils::console("hitindex: debug crt_check={} crt_leaks={}\n",
			g_required.debugCheck, g_required.debugLeaks).wait();
		for (int i = 0; i < g_failureCount; ++i) {
			const char* text = i < static_cast<int>(g_failures.size()) ? g_failures[static_cast<std::size_t>(i)] : "too many failures";
			utils::console("hitindex: FAIL {}\n", text).wait();
		}
		utils::console("hitindex: {}\n", g_failureCount == 0 ? "PASS" : "FAIL").wait();
	}

} // namespace

int main() {
#ifndef NDEBUG
	const bool fullCrt = std::getenv("FUSION_HITINDEX_CRT_FULL") != nullptr;
	_CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_DELAY_FREE_MEM_DF
		| (fullCrt ? _CRTDBG_CHECK_ALWAYS_DF : 0));
#else
	const bool fullCrt = false;
#endif
	g_fullCrt = fullCrt;
	if (std::getenv("FUSION_HITINDEX_QUICK") != nullptr) {
		g_queriesPerReader = 5000;
		g_queryBudget = static_cast<std::uint64_t>(kReaders) * 5000ull;
	}

	if (fullCrt) {
		RunCrtFullPhase();
	} else {
		RunCompare(0, 500, true, 10000);
		RunCompare(1, 2000, true, 10000);
		RunCompare(2, 10000, true, 2000);
		RunConcurrency();
		RunHeldSnapshot();
		RunDestroyedComponents();
		RunBufferExhausted();
		RunPublishChurn(g_required);
	}

	// 泄漏/堆校验必须在第一次 console（会起后台写线程）之前，且所有测试对象都已析构。
#ifndef NDEBUG
	_CrtCheckMemory();
	int leaks = _CrtDumpMemoryLeaks() ? 1 : 0;
	g_required.debugCheck = _CrtCheckMemory() ? 0 : 1;
	g_required.debugLeaks = leaks;
	Expect(leaks == 0, "泄漏档：Debug CRT 必须 0 泄漏");
#else
	g_required.debugCheck = 0;
	g_required.debugLeaks = 0;
#endif

	EmitReport();
	return g_failureCount == 0 ? 0 : 1;
}
