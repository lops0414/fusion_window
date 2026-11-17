#include "prelude/legacy_prelude.hpp"
#include "utils/fatal_trap.hpp"   // 断言/越界 → 写证据 + 非 0 退出（不弹窗）
#include <windows.h>
#include <windowsx.h>
#include <stdio.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <wrl.h>
import fusion;
// 第 4 步 WidgetCell 的验收基准（不是产品入口）。
// 输出要求（docs/API_DESIGN.md §7）：
//   1) cell 写 p50/p99：单线程 / 4 线程争抢（wstring 走 seqlock，uint32 走 atomic）；
//   2) 帧首 commit 每帧耗时：脏数 1 / 10 / 100；
//   3) 读者重试 p99/max（有界 3 次回落）。
// 日志走 utils::console 异步队列；每条 .wait() 等写出，避免进程退出丢最后几行。




namespace {

	using Clock = std::chrono::steady_clock;

	double ToNsPerOp(Clock::duration elapsed, int ops) {
		const double ns = std::chrono::duration<double, std::nano>(elapsed).count();
		return ns / static_cast<double>(ops);
	}

	struct Percentiles {
		double p50 = 0.0;
		double p99 = 0.0;
		double max = 0.0;
	};

	Percentiles Summarize(std::vector<double> samples) {
		Percentiles result;
		if (samples.empty()) {
			return result;
		}
		std::ranges::sort(samples);
		const auto at = [&samples](double q) {
			const std::size_t index = static_cast<std::size_t>(q * static_cast<double>(samples.size() - 1));
			return samples[index];
		};
		result.p50 = at(0.50);
		result.p99 = at(0.99);
		result.max = samples.back();
		return result;
	}

	template <typename Cell, typename Value, typename Mutator>
	std::vector<double> MeasureWrites(Cell& cell, int threads, int batches, int opsPerBatch, Mutator mutate) {
		std::vector<std::vector<double>> perThread(static_cast<std::size_t>(threads));
		std::vector<std::thread> workers;
		workers.reserve(static_cast<std::size_t>(threads));
		for (int t = 0; t < threads; ++t) {
			workers.emplace_back([&cell, &perThread, t, batches, opsPerBatch, mutate] {
				auto& samples = perThread[static_cast<std::size_t>(t)];
				samples.reserve(static_cast<std::size_t>(batches));
				for (int batch = 0; batch < batches; ++batch) {
					const auto started = Clock::now();
					for (int i = 0; i < opsPerBatch; ++i) {
						Value value = mutate(t, i);
						cell.Store(value);
					}
					samples.push_back(ToNsPerOp(Clock::now() - started, opsPerBatch));
				}
			});
		}
		for (auto& worker : workers) {
			worker.join();
		}
		std::vector<double> merged;
		for (auto& samples : perThread) {
			merged.insert(merged.end(), samples.begin(), samples.end());
		}
		return merged;
	}

	void ReportWrites(const char* name, const std::vector<double>& samples, int threads) {
		const Percentiles p = Summarize(samples);
		utils::console("cell: write {} threads={} batches={} p50={:.2f}ns p99={:.2f}ns max={:.2f}ns\n",
			name, threads, samples.size(), p.p50, p.p99, p.max).wait();
	}

} // namespace

int main() {
	using ui::WidgetCell;

	// 1) 单线程 / 4 线程写：wstring（seqlock）与 uint32（atomic）。
	{
		WidgetCell<std::wstring> textCell([](const std::wstring&) {});
		const auto single = MeasureWrites<WidgetCell<std::wstring>, std::wstring>(textCell, 1, 200, 1000,
			[](int thread, int index) {
				return std::wstring(32, static_cast<wchar_t>(L'a' + ((thread + index) % 26)));
			});
		ReportWrites("wstring", single, 1);
		const auto four = MeasureWrites<WidgetCell<std::wstring>, std::wstring>(textCell, 4, 50, 1000,
			[](int thread, int index) {
				return std::wstring(32, static_cast<wchar_t>(L'a' + ((thread + index) % 26)));
			});
		ReportWrites("wstring", four, 4);
	}
	{
		WidgetCell<std::uint32_t> fastCell([](const std::uint32_t&) {});
		const auto single = MeasureWrites<WidgetCell<std::uint32_t>, std::uint32_t>(fastCell, 1, 200, 1000,
			[](int, int index) { return static_cast<std::uint32_t>(index); });
		ReportWrites("uint32", single, 1);
		const auto four = MeasureWrites<WidgetCell<std::uint32_t>, std::uint32_t>(fastCell, 4, 50, 1000,
			[](int thread, int index) { return static_cast<std::uint32_t>(thread * 100000 + index); });
		ReportWrites("uint32", four, 4);
	}

	// 2) 帧首 commit：100 个 cell，每帧脏 1 / 10 / 100。
	{
		constexpr int kCells = 100;
		std::array<WidgetCell<std::wstring>, kCells> cells{};
		for (const int dirty : { 1, 10, 100 }) {
			constexpr int kFrames = 2000;
			std::vector<double> perFrame;
			perFrame.reserve(kFrames);
			for (int frame = 0; frame < kFrames; ++frame) {
				for (int i = 0; i < dirty; ++i) {
					cells[static_cast<std::size_t>(i)].Store(L"dirty");
				}
				const auto started = Clock::now();
				int committed = 0;
				for (auto& cell : cells) {
					committed += cell.Commit() ? 1 : 0;
				}
				perFrame.push_back(std::chrono::duration<double, std::nano>(Clock::now() - started).count());
				if (committed != dirty) {
					utils::console("cell: commit mismatch dirty={} committed={}\n", dirty, committed).wait();
				}
			}
			const Percentiles p = Summarize(perFrame);
			utils::console("cell: commit cells={} dirty={} frames={} p50={:.2f}ns p99={:.2f}ns max={:.2f}ns\n",
				kCells, dirty, kFrames, p.p50, p.p99, p.max).wait();
		}
	}

	// 3) 读者重试：写者持续 Store，提交线程记录每次 Commit 的重试次数（上限 3）。
	{
		WidgetCell<std::wstring> contended([](const std::wstring&) {});
		std::atomic<bool> stop{ false };
		std::thread writer([&contended, &stop] {
			std::wstring value(64, L'x');
			while (!stop.load(std::memory_order_acquire)) {
				contended.Store(value);
				value[0] = (value[0] == L'x') ? L'y' : L'x';
			}
		});
		std::vector<double> retries;
		retries.reserve(200000);
		for (int i = 0; i < 200000; ++i) {
			contended.Commit();
			retries.push_back(static_cast<double>(contended.LastRetries()));
		}
		stop.store(true, std::memory_order_release);
		writer.join();
		const Percentiles p = Summarize(retries);
		utils::console("cell: reader retries samples={} p50={:.0f} p99={:.0f} max={:.0f} bounded=3\n",
			retries.size(), p.p50, p.p99, p.max).wait();
	}

	utils::console("cell: bench done\n").wait();
	return 0;
}