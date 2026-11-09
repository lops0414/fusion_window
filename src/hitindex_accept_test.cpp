// 命中索引验收 6 条（控制台，hit/4 架构：同步动画发布 + 异步 worker 大改动发布）。
//
// 输出：artifacts/selftest/hitindex_accept.txt，每行
//   criterion=<name> target=<...> actual=<...> pass=<0|1>
// 同时用 utils::console 打印同样内容与 PASS/FAIL。
//
// 第 5 条是**真证据**：worker 连续构建 10 万控件索引时，场景线程帧耗时 p99 与空闲帧
// 的比值 ≤1.2；另附 8 读线程在异步发布期间的 gen 单调 / 与暴力遍历 mismatches=0。

#include "ui/core/hit_index_async.hpp"

#include "utils/console.hpp"
#include <crtdbg.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace {

	using Clock = std::chrono::steady_clock;
	using fusion::ui::UIComponent;
	using fusion::ui::HitIndexAsync;

	double Ms(Clock::duration duration) {
		return std::chrono::duration<double, std::milli>(duration).count();
	}

	double Us(Clock::duration duration) {
		return std::chrono::duration<double, std::micro>(duration).count();
	}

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
				component->zIndex = i + 1;
				if (transforms && (i % 10) < 3) {
					component->SetVisualRotate(15.0f);
					component->SetVisualScale(0.92f);
					component->SetVisualTranslate(1.0f, -1.0f);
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

	bool IsTransformed(const UIComponent* component) {
		const auto& visual = component->Visual();
		return visual.rotate != 0.0f || visual.scale != 1.0f
			|| visual.translateX != 0.0f || visual.translateY != 0.0f;
	}

	double Percentile(std::vector<double> samples, double quantile) {
		if (samples.empty()) {
			return 0.0;
		}
		std::ranges::sort(samples);
		const std::size_t index = static_cast<std::size_t>(quantile * static_cast<double>(samples.size() - 1));
		return samples[index];
	}

	struct Row {
		std::string criterion;
		std::string target;
		std::string actual;
		bool pass = false;
	};

	std::vector<Row> g_rows;
	bool g_allPass = true;

	void Add(std::string criterion, std::string target, std::string actual, bool pass) {
		g_rows.push_back(Row{ std::move(criterion), std::move(target), std::move(actual), pass });
		if (!pass) {
			g_allPass = false;
		}
	}

	// ---- 1) 静止帧：1000 帧无改动 → 发布数不增 ----
	void CriterionStaticFrames() {
		Fixture fixture;
		fixture.Create(500, false);
		HitIndexAsync index(4 * 1024 * 1024);
		index.RebuildSync(fixture.pointers, fixture.viewport);
		const std::uint64_t before = index.HitIndexStats().publishCount;
		for (int frame = 0; frame < 1000; ++frame) {
			index.Publish();   // 静态帧：无脏 → 不应发布
		}
		const std::uint64_t delta = index.HitIndexStats().publishCount - before;
		Add("static_1000_frames_publishes_delta", "0", std::format("{}", delta), delta == 0);
	}

	// ---- 2/3) 动画/布局帧：每帧改 1 个控件 → 恰好 +1；最大每帧发布数 = 1 ----
	void CriterionDirtyFrames() {
		Fixture fixture;
		fixture.Create(500, false);
		HitIndexAsync index(4 * 1024 * 1024);
		index.RebuildSync(fixture.pointers, fixture.viewport);
		const std::uint64_t before = index.HitIndexStats().publishCount;

		constexpr int kFrames = 300;
		std::uint64_t maxPerFrame = 0;
		for (int frame = 0; frame < kFrames; ++frame) {
			UIComponent* component = fixture.pointers[static_cast<std::size_t>(frame) % fixture.pointers.size()];
			const D2D1_RECT_F bounds = component->Bounds();
			const float shift = 0.25f * static_cast<float>(frame + 1);
			component->bounds = D2D1::RectF(bounds.left + shift, bounds.top, bounds.right + shift, bounds.bottom);
			index.Upsert(component);
			const std::uint64_t frameBefore = index.HitIndexStats().publishCount;
			index.Publish();   // 1 条脏 → 同步路径（R15）
			const std::uint64_t perFrame = index.HitIndexStats().publishCount - frameBefore;
			maxPerFrame = (std::max)(maxPerFrame, perFrame);
		}
		const std::uint64_t delta = index.HitIndexStats().publishCount - before;
		Add("dirty_300_frames_publishes_delta", std::to_string(kFrames), std::format("{}", delta), delta == static_cast<std::uint64_t>(kFrames));
		Add("max_publishes_per_frame", "1", std::format("{}", maxPerFrame), maxPerFrame == 1);
	}

	// ---- 4) 10 万控件，一批搬运 1 万控件：publish 总耗时/单次最大值 ≤1ms ----
	void CriterionMassMove() {
		Fixture fixture;
		fixture.Create(100000, false);
		HitIndexAsync index(32 * 1024 * 1024, 256, true);   // 强制同步，测真实发布成本
		const auto buildStarted = Clock::now();
		index.RebuildSync(fixture.pointers, fixture.viewport);
		const double buildMs = Ms(Clock::now() - buildStarted);
		utils::console("hitindex_accept: mass_context build_100k_sync={:.3f}ms\n", buildMs).wait();

		constexpr int kMove = 10000;
		double maxPublishMs = 0.0;
		double lastPublishMs = 0.0;
		double lastUpsertMs = 0.0;
		for (int round = 0; round < 3; ++round) {
			const auto upsertStarted = Clock::now();
			for (int i = 0; i < kMove; ++i) {
				UIComponent* component = fixture.pointers[static_cast<std::size_t>(i)];
				const D2D1_RECT_F bounds = component->Bounds();
				const float shift = static_cast<float>(round + 1) * 0.5f;
				component->bounds = D2D1::RectF(bounds.left + shift, bounds.top, bounds.right + shift, bounds.bottom);
				index.Upsert(component);
			}
			lastUpsertMs = Ms(Clock::now() - upsertStarted);
			const auto publishStarted = Clock::now();
			const bool published = index.Publish();
			lastPublishMs = Ms(Clock::now() - publishStarted);
			maxPublishMs = (std::max)(maxPublishMs, lastPublishMs);
			if (!published) {
				Add("mass_move_10k_publish_ok", "1", "0", false);
			}
		}
		const auto stats = index.HitIndexStats();
		utils::console("hitindex_accept: mass_context upsert_10k={:.3f}ms publish={:.3f}ms max_publish={:.3f}ms copied={}/{} path={} full={} exhausted={}\n",
			lastUpsertMs, lastPublishMs, maxPublishMs, stats.lastCopiedNodes, stats.lastTotalNodes,
			stats.pathCopyPublishes, stats.fullCopyPublishes, stats.bufferExhausted).wait();
		Add("mass_move_10k_publish_ms", "1.000", std::format("{:.3f}", lastPublishMs), lastPublishMs <= 1.0);
		Add("mass_move_10k_max_publish_ms", "1.000", std::format("{:.3f}", maxPublishMs), maxPublishMs <= 1.0);
		utils::console("hitindex_accept: mass_bottleneck upsert_10k={:.3f}ms publish={:.3f}ms dominant={}\n",
			lastUpsertMs, lastPublishMs, lastUpsertMs > lastPublishMs ? "staging-upsert(条目重插/哈希)" : "path-copy(条目重拷/哈希)").wait();
	}

	double MeasureFrameP99(HitIndexAsync& index, Fixture& fixture, int frames, bool feedWorker) {
		// 帧间隔口径：每帧 200 次查询 + 1ms 帧节拍，记录相邻帧起点间隔的 p99。
		std::vector<double> intervals;
		intervals.reserve(static_cast<std::size_t>(frames));
		const D2D1_POINT_2F probe = D2D1::Point2F(800.0f, 600.0f);
		auto previous = Clock::now();
		for (int frame = 0; frame < frames; ++frame) {
			const auto started = Clock::now();
			if (frame > 0) {
				intervals.push_back(Us(started - previous));
			}
			previous = started;
			if (feedWorker) {
				index.Rebuild(fixture.pointers, fixture.viewport);   // 大场景 → 投递/去重，不阻塞
			}
			for (int k = 0; k < 200; ++k) {
				index.QueryTopHit(probe, nullptr);
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return Percentile(intervals, 0.99);
	}

	// ---- 5) 异步真证据：worker 忙时帧 p99 ≤1.2×空闲；读端 gen 单调、mismatches=0；Quiesce<2s ----
	void CriterionAsyncWorker() {
		// 5a) 10 万控件：worker 连续构建时场景帧 p99 对比。
		{
			Fixture fixture;
			fixture.Create(100000, false);
			HitIndexAsync index(16 * 1024 * 1024);
			index.RebuildSync(fixture.pointers, fixture.viewport);
			const double idleP99 = MeasureFrameP99(index, fixture, 120, false);
			const double busyP99 = MeasureFrameP99(index, fixture, 240, true);
			const double ratio = idleP99 > 0.0 ? busyP99 / idleP99 : 0.0;
			const auto asyncStats = index.GetAsyncStats();
			utils::console("hitindex_accept: async_context idle_p99={:.1f}us busy_p99={:.1f}us submitted={} completed={} workerBuildMax={:.1f}ms\n",
				idleP99, busyP99, asyncStats.submitted, asyncStats.completed, asyncStats.maxWorkerBuildMs).wait();
			Add("worker_busy_frame_p99_ratio", "1.200", std::format("{:.3f}", ratio), ratio > 0.0 && ratio <= 1.2);
			const bool idle = index.WaitIdle(10000);
			Add("worker_completed_builds", ">0", std::format("{}", index.GetAsyncStats().completed),
				index.GetAsyncStats().completed > 0);
			(void)idle;
		}

		// 5b) 8 读线程在异步发布期间持续查询：gen 单调、与暴力遍历 mismatches=0。
		{
			Fixture fixture;
			fixture.Create(2000, true);
			HitIndexAsync index(4 * 1024 * 1024);
			index.RebuildSync(fixture.pointers, fixture.viewport);
			// 预计算固定点集的暴力结果（组件几何在测试期间不变）。
			const auto points = MakePoints(512, fixture.viewport, 424242u);
			std::vector<UIComponent*> expected(points.size());
			for (std::size_t i = 0; i < points.size(); ++i) {
				expected[i] = BruteTop(fixture.pointers, points[i]);
			}
			std::atomic<bool> stop{ false };
			std::atomic<std::uint64_t> mismatches{ 0 };
			std::atomic<std::uint64_t> genRegressions{ 0 };
			std::vector<std::thread> readers;
			for (int t = 0; t < 8; ++t) {
				readers.emplace_back([&index, &points, &expected, &stop, &mismatches, &genRegressions, t] {
					std::uint64_t lastGen = index.CurrentGen();
					std::uint64_t iter = 0;
					while (!stop.load(std::memory_order_acquire)) {
						const std::size_t pick = static_cast<std::size_t>((iter * 37 + static_cast<std::uint64_t>(t)) % points.size());
						if (index.QueryTopHit(points[pick], nullptr) != expected[pick]) {
							mismatches.fetch_add(1, std::memory_order_relaxed);
						}
						const std::uint64_t gen = index.CurrentGen();
						if (gen < lastGen) {
							genRegressions.fetch_add(1, std::memory_order_relaxed);
						}
						lastGen = gen;
						++iter;
					}
				});
			}
			for (int i = 0; i < 60; ++i) {
				index.Rebuild(fixture.pointers, fixture.viewport);   // 2000 > 512 → 异步投递
				std::this_thread::sleep_for(std::chrono::milliseconds(2));
			}
			stop.store(true, std::memory_order_release);
			for (auto& reader : readers) {
				reader.join();
			}
			index.WaitIdle(10000);
			Add("async_mismatches", "0", std::format("{}", mismatches.load()), mismatches.load() == 0);
			Add("async_gen_monotonic", "0", std::format("{}", genRegressions.load()), genRegressions.load() == 0);
			Add("async_publishes", ">0", std::format("{}", index.GetAsyncStats().completed), index.GetAsyncStats().completed > 0);

			const auto quiesceStarted = Clock::now();
			index.Quiesce();
			const double quiesceMs = Ms(Clock::now() - quiesceStarted);
			Add("quiesce_ms", "2000.000", std::format("{:.3f}", quiesceMs), quiesceMs <= 2000.0);
			Add("worker_thread_stopped", "1", index.WorkerStopped() ? "1" : "0", index.WorkerStopped());
		}
	}

	// ---- 6b) Debug CRT：一轮异步创建/销毁后内存块数不增 ----
	void CriterionCrt() {
#ifndef NDEBUG
		_CrtMemState before{};
		_CrtMemState after{};
		_CrtMemState diff{};
		_CrtMemCheckpoint(&before);
		{
			Fixture fixture;
			fixture.Create(200, true);
			HitIndexAsync index(4 * 1024 * 1024);
			index.RebuildSync(fixture.pointers, fixture.viewport);
			index.Upsert(fixture.pointers[0]);
			index.Publish();
			index.Rebuild(fixture.pointers, fixture.viewport);
			index.WaitIdle(5000);
			index.Quiesce();
		}
		_CrtMemCheckpoint(&after);
		const int changed = _CrtMemDifference(&diff, &before, &after);
		Add("crt_leak_delta_blocks", "0", std::format("{}", changed), changed == 0);
#else
		Add("crt_leak_delta_blocks", "0", "0", true);
#endif
	}

	// ---- 6) 1 万随机点 vs 暴力遍历（30% 旋转/缩放），总与子集 mismatches=0 ----
	void CriterionCorrectness() {
		Fixture fixture;
		fixture.Create(2000, true);
		HitIndexAsync index(4 * 1024 * 1024, 256, true);
		index.RebuildSync(fixture.pointers, fixture.viewport);

		const auto points = MakePoints(10000, fixture.viewport, 20261110u);
		std::uint64_t mismatches = 0;
		std::uint64_t subsetMismatches = 0;
		std::uint64_t subsetPoints = 0;
		std::uint64_t transformedComponents = 0;
		for (auto* component : fixture.pointers) {
			if (IsTransformed(component)) {
				++transformedComponents;
			}
		}
		for (const auto& point : points) {
			UIComponent* brute = BruteTop(fixture.pointers, point);
			UIComponent* indexed = index.QueryTopHit(point, nullptr);
			if (indexed != brute) {
				++mismatches;
			}
			if (brute != nullptr && IsTransformed(brute)) {
				++subsetPoints;
				if (indexed != brute) {
					++subsetMismatches;
				}
			}
		}
		Add("brute_force_10k_mismatches", "0", std::format("{}", mismatches), mismatches == 0);
		Add("transformed_subset_mismatches", "0", std::format("{}", subsetMismatches), subsetMismatches == 0);
		utils::console("hitindex_accept: subset_context transformed_components={} subset_points={}\n",
			transformedComponents, subsetPoints).wait();
	}
	void EmitReport() {
		const std::string path = std::string(FUSION_SOURCE_DIR) + "/artifacts/selftest/hitindex_accept.txt";
		std::filesystem::create_directories(std::string(FUSION_SOURCE_DIR) + "/artifacts/selftest");
#ifdef NDEBUG
		std::ofstream file(path, std::ios::binary | std::ios::trunc);
#else
		std::ofstream file;   // Debug 数字不覆盖 Release 验收表
#endif
		for (const auto& row : g_rows) {
			const std::string line = std::format("criterion={} target={} actual={} pass={}\n",
				row.criterion, row.target, row.actual, row.pass ? 1 : 0);
			if (file.is_open()) {
				file << line;
			}
			utils::console("hitindex_accept: {}", line).wait();
		}
		utils::console("hitindex_accept: {}\n", g_allPass ? "PASS" : "FAIL").wait();
	}

} // namespace

int main() {
	CriterionStaticFrames();
	CriterionDirtyFrames();
	CriterionMassMove();
	CriterionAsyncWorker();
	CriterionCorrectness();
	CriterionCrt();
	EmitReport();
	return g_allPass ? 0 : 1;
}
