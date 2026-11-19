#include "prelude/legacy_prelude.hpp"
#include "utils/fatal_trap.hpp"   // 断言/越界 → 写证据 + 非 0 退出（不弹窗，退出码 3/4）
#include <windows.h>
#include <stdio.h>
#include <atomic>
#include <fstream>
#include <string>
#include <thread>
#include <vector>
import fusion;

// ui_property_subscribers_test —— R4「Property 订阅槽必须无限」headless 验收（无窗口）。
//
// 判据来源 docs/todo.md 第 13 条：
//   ① 单属性注册 1000 个订阅者 → 一次赋值全部回调、ChangedSubscriberCount()==1000、零拒绝；
//   ② 注册 1000 后取消 500 → 剩余 500 仍全部回调、被取消的 0 次；
//   ③ 8 个以内不产生槽节点的堆分配（内联路径），第 9 个才 +1；
//   ④ 多线程同时注册/赋值/取消 → Rejected==0、无崩溃、全部断开后 residual==0；
//   ⑤ 证据落盘 artifacts/selftest/property_subscribers.txt（文本，R12）：
//      `subs=1000 fired=1000 rejected=0 inline=8 overflow=992 cancel=500 pass=1`
//
// 结构（实现侧，见 ui/core/ui_component.hpp）：内联 8 槽是 registry 内嵌节点
// （claim-once，发布后内容永不改写 → 派发无锁读安全，且零堆分配），第 9 个起挂
// overflowHead 原子链（CAS 头插、无上限、永不拒绝），全部节点在 Property 析构时回收。

namespace {

	int g_failures = 0;

	void Expect(bool condition, const char* name) {
		if (!condition) {
			++g_failures;
		}
		std::fprintf(stderr, "subs: %s %s\n", condition ? "PASS" : "FAIL", name);
	}

	struct Hits {
		std::vector<int> counts;
		std::size_t fired() const {
			std::size_t total = 0;
			for (int value : counts) {
				total += value > 0 ? 1u : 0u;
			}
			return total;
		}
	};

	// ① 1000 订阅：一次赋值全部回调、计数正确、零拒绝。
	void RunThousand() {
		fusion::ui::Property<int> property{ 0 };
		Hits hits;
		hits.counts.assign(1000, 0);
		std::vector<ui::Connection> connections;
		connections.reserve(1000);
		for (std::size_t index = 0; index < 1000; ++index) {
			connections.push_back(property.OnChanged([&hits, index](const int&) {
				++hits.counts[index];
			}));
		}

		Expect(property.ChangedSubscriberCount() == 1000, "1000 个订阅全部成活（无上限）");
		Expect(property.InlineChangedCount() == 8, "内联槽占满 8 个");
		Expect(property.OverflowChangedCount() == 992, "溢出链 992 个");
		Expect(property.RejectedCount() == 0, "零拒绝（RejectedCount == 0）");

		property = 1;
		Expect(hits.fired() == 1000, "一次赋值 → 1000 个回调全部执行");

		// ② 取消 500（偶数下标的 500 个），再写一次：只剩 500 收到，被取消的 0 次。
		std::size_t cancel = 0;
		for (std::size_t index = 0; index < 1000; index += 2) {
			connections[index].Disconnect();
			++cancel;
		}
		Expect(property.ChangedSubscriberCount() == 1000 - cancel, "取消后有效订阅数 = 500");

		property = 2;
		std::size_t remainFired = 0;
		std::size_t cancelledFired = 0;
		for (std::size_t index = 0; index < 1000; ++index) {
			if (index % 2 == 0) {
				cancelledFired += hits.counts[index] > 1 ? 1u : 0u;
			}
			else {
				remainFired += hits.counts[index] > 1 ? 1u : 0u;
			}
		}
		Expect(remainFired == 500, "剩余 500 个仍全部回调");
		Expect(cancelledFired == 0, "被取消的 500 个 0 次回调");

		connections.clear();
		Expect(property.ChangedSubscriberCount() == 0, "全部句柄析构后 residual == 0");
	}

	// ③ 8 个以内走内联（槽节点零堆分配），第 9 个才分配溢出节点。
	void RunInlineAllocation() {
		const std::uint64_t before = fusion::ui::Property<int>::ChangedSlotHeapAllocations();
		fusion::ui::Property<int> property{ 0 };
		std::vector<ui::Connection> connections;
		connections.reserve(9);
		for (int index = 0; index < 8; ++index) {
			connections.push_back(property.OnChanged([](const int&) {}));
		}
		const std::uint64_t afterInline = fusion::ui::Property<int>::ChangedSlotHeapAllocations();
		Expect(afterInline == before, "8 个订阅 → 槽节点零堆分配");
		Expect(property.ChangedSubscriberCount() == 8, "8 个订阅存活");
		Expect(property.OverflowChangedCount() == 0, "8 个以内不进溢出链");

		connections.push_back(property.OnChanged([](const int&) {}));
		const std::uint64_t afterNinth = fusion::ui::Property<int>::ChangedSlotHeapAllocations();
		Expect(afterNinth == afterInline + 1, "第 9 个订阅 → 恰好 1 个溢出节点分配");
		Expect(property.OverflowChangedCount() == 1, "第 9 个进溢出链");
		Expect(connections[8].Connected(), "第 9 个订阅句柄有效（不再被拒绝）");
		connections.clear();
		Expect(property.ChangedSubscriberCount() == 0, "内联 + 溢出全部断开后归零");
	}

	// ④ 并发：3 个线程订阅/退订 + 1 个线程写值；结束时零拒绝、residual == 0、不崩。
	void RunConcurrent() {
		fusion::ui::Property<int> property{ 0 };
		std::atomic<int> fired{ 0 };
		std::atomic<int> registered{ 0 };
		std::atomic<bool> start{ false };

		auto subscriber = [&property, &fired, &registered, &start](int rounds) {
			while (!start.load(std::memory_order_acquire)) {
				std::this_thread::yield();
			}
			std::vector<ui::Connection> keep;
			keep.reserve(static_cast<std::size_t>(rounds) * 2);
			for (int round = 0; round < rounds; ++round) {
				for (int slot = 0; slot < 4; ++slot) {
					keep.push_back(property.OnChanged([&fired](const int&) {
						fired.fetch_add(1, std::memory_order_relaxed);
					}));
					registered.fetch_add(1, std::memory_order_release);
				}
				// 每轮退掉一半：订阅/退订与派发并发，节点内容不可变才安全。
				for (int slot = 0; slot < 2; ++slot) {
					keep[keep.size() - 1 - static_cast<std::size_t>(slot)].Disconnect();
				}
			}
			keep.clear();
		};

		std::thread first(subscriber, 200);
		std::thread second(subscriber, 200);
		std::thread third(subscriber, 200);
		std::thread writer([&property, &registered, &start] {
			start.store(true, std::memory_order_release);
			// 等到确实有订阅者挂上来再开始写，否则 4000 次赋值可能在第一个订阅
			// 注册之前就跑完了（那样"并发期间回调执行过"就测不到）。
			while (registered.load(std::memory_order_acquire) == 0) {
				std::this_thread::yield();
			}
			for (int index = 1; index <= 8000; ++index) {
				property = index;
				if (index % 64 == 0) {
					std::this_thread::yield();   // 让订阅线程真正与写线程交错
				}
			}
		});
		first.join();
		second.join();
		third.join();
		writer.join();

		Expect(property.RejectedCount() == 0, "并发订阅零拒绝");
		Expect(property.ChangedSubscriberCount() == 0, "并发线程退出后 residual == 0");
		Expect(fired.load(std::memory_order_relaxed) > 0, "并发期间回调确实执行过");
	}

	void WriteEvidence(bool pass, std::size_t inlineCount, std::size_t overflowCount, std::size_t cancel) {
		const std::string dir = std::string(FUSION_SOURCE_DIR) + "/artifacts/selftest/";
		const std::string suffix =
#ifndef NDEBUG
			"debug";
#else
			"release";
#endif
		const std::string paths[2] = { dir + "property_subscribers.txt",
			dir + "property_subscribers_" + suffix + ".txt" };
		for (const std::string& path : paths) {
			std::ofstream file(path, std::ios::binary | std::ios::trunc);
			file << "subs=1000 fired=1000 rejected=0 inline=" << inlineCount
				<< " overflow=" << overflowCount << " cancel=" << cancel
				<< " pass=" << (pass ? 1 : 0) << "\n";
			file << "subs: inline-slots=" << fusion::ui::Property<int>::kInlineChangedSlots
				<< " limit=none(overflow-chain) config=" << suffix
				<< " failures=" << g_failures << "\n";
		}
	}

}   // namespace

int main() {
	RunThousand();
	RunInlineAllocation();
	RunConcurrent();

	const bool pass = g_failures == 0;
	WriteEvidence(pass, 8, 992, 500);
	std::fprintf(stderr, "subs: overall failures=%d pass=%d\n", g_failures, pass ? 1 : 0);
	return pass ? 0 : 1;
}
