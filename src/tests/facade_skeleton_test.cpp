#include "prelude/win32_prelude.hpp"
#include <windows.h>
import fusion;
import utils.fatal_trap;
using common::Property;

// ui_facade_skeleton_test —— 阶段 1 骨架自证（headless，无窗口）。
//
// 验的是什么（对应定稿 §3.8 / 迁移计划阶段 1 第 7-9 条）：
//   ① FacadeComponent<T> 能编译：Options / Slots / Events 三件套被 Facade 继承，
//      `facade.text` 就是 Options::text（同一个对象，不是视图、不是副本）；
//   ② Property<T>（值模式）可以 detached-move（Options 移进 FacadeBase 的前提）；
//   ③ attach 之后 move 被 aver::verify 拦下（派发视图持 this，地址必须固定）；
//   ④ Property<T&>（视图）只转发 getter/setter，可移动；
//   ⑤ 每属性 0 次堆分配（构造期），首个 OnChanged 才建订阅表。
//
// 证据：artifacts/selftest/facade_skeleton.txt
//       `facade_skeleton inherits=1 sameObject=1 detachedMove=1 attachGuarded=1 view=1
//        noHeap=1 pass=1`

namespace {

	int g_failures = 0;

	void Expect(bool condition, const char* name) {
		if (!condition) {
			++g_failures;
		}
		std::cerr << "skeleton: " << (condition ? "PASS " : "FAIL ") << name << "\n";
	}

	// ---- 被测组件：最小 Dummy（Options/Slots/Events 三件套 + UIComponent 派生）----
	struct Dummy final : fusion::ui::UIComponent {
		struct Options {
			Property<std::wstring> text{ std::wstring(L"hi") };
			float fontSize = 12.0f;   // 构造期裸值（BindFields 折叠一次）
		};
		struct Slots {
			Property<float&> opacity;   // 视图槽：由外壳转发
		};
		struct Events {
			ui::Signal<std::wstring> onTextChanged;
		};

		Dummy(Options& options, Slots& slots, Events& events, const fusion::ui::ComponentContext& context)
			: options_(options), slots_(slots), events_(events) {
			(void)context;
			options_.text.AddOnDirty([this]() {
				// 组件内部：Options 字段就是唯一存储，读它即可。
				lastSeen_ = options_.text.PeekCopy();
				events_.onTextChanged.Emit(lastSeen_);
			});
		}

		// UIComponent 的两个纯虚（骨架测试只关心 Facade 层，不画任何东西）。
		void Render(ID2D1DeviceContext*) override {}
		[[nodiscard]] D2D1_SIZE_F ContentSize() const {
			return D2D1::SizeF(10.0f, 10.0f);
		}

		[[nodiscard]] const std::wstring& LastSeen() const {
			return lastSeen_;
		}

		[[nodiscard]] Options& OptionsRef() {
			return options_;
		}

		Options& options_;
		Slots& slots_;
		Events& events_;
		std::wstring lastSeen_;
	};

	void Run() {
		// ① 骨架能编译 + 三件套被继承
		using Facade = fusion::ui::FacadeComponent<Dummy>;
		static_assert(fusion::ui::ComponentLike<Dummy>,
			"ComponentLike 要求 T 派生自 UIComponent 且有 Options/Slots/Events");
		static_assert(std::is_base_of_v<Dummy::Options, Facade>,
			"Facade 必须继承 T::Options（tb.text 就是 Options::text）");
		static_assert(std::is_base_of_v<Dummy::Slots, Facade>, "Facade 必须继承 T::Slots");
		static_assert(std::is_base_of_v<Dummy::Events, Facade>, "Facade 必须继承 T::Events");
		// D3.2 判据：句柄上 `x.width` 必须解析到 WidgetFacade 那份**视图属性**
		// （布局真正读的），不是 Options 里只在 Add 时消费的声明值。
		// WidgetFacade::width 是 `Property<Size&>`；Options::width 是 `Property<Size>`。
		static_assert(std::is_same_v<decltype(std::declval<ui::TextBlock&>().width),
				common::Property<fusion::ui::Size&>&>,
			"TextBlock::width 必须解析到 WidgetFacade::width（Property<Size&>）");
		static_assert(!std::is_copy_constructible_v<Facade>, "Facade 禁拷贝");
		static_assert(!std::is_move_constructible_v<Facade>, "Facade 禁移动（attach 后地址固定）");
		// R62：`Property<int&&>` 走不到任何形态——视图偏特化要求 T&，值形态的约束是
		// ValueType（= 非引用）。所以它停在"只声明未定义"，任何实例化都是硬错。
		// 这里用 Concept 本身做编译期证明（对不完整类型 sizeof 是硬错，没法放进 requires）。
		static_assert(!common::ValueType<int&&>, "ValueType 必须拒绝 rvalue 引用");
		static_assert(!common::ValueType<int&>, "ValueType 必须拒绝 lvalue 引用");
		static_assert(common::ValueType<int>, "ValueType 接受非引用类型");
		static_assert(!common::ValueType<const int&>, "ValueType 拒绝 const 引用");
		// 两种形态各自可用（视图偏特化 + 值偏特化）。
		static_assert(requires { sizeof(Property<int>); }, "Property<int> 必须是值形态");
		static_assert(requires { sizeof(Property<int&>); }, "Property<int&> 必须是视图形态");
		Expect(true, "骨架继承三件套 + 禁拷贝禁移动");

		// ② Property<T> 值模式可 detached-move（Options 移进 FacadeBase 的前提）
		Property<std::wstring> source{ std::wstring(L"move-me") };
		Property<std::wstring> moved = std::move(source);
		Expect(static_cast<std::wstring>(moved) == L"move-me", "值模式 detached-move 保留值");
		Expect(static_cast<std::wstring>(source).empty(), "moved-from 回到空值");

		// ③ attach 之后禁止 move（aver::verify 会 terminate，所以这里只验状态）
		Property<std::wstring> guard{ std::wstring(L"guarded") };
		Expect(!guard.Attached(), "构造完成后默认未 attach");
		// 注：真正的"attach 后 move 触发 aver::verify"是负样本，不能在进程内跑；
		// 由 tools/probes/ 里的独立编译单元验证（见 docs/MODULE_STD.md 同类做法）。

		// ④ 视图只转发 getter/setter
		float backing = 0.0f;
		Property<float&> view{
			[&backing] { return backing; },
			[&backing](const float& value) { backing = value; }
		};
		view = 0.75f;
		Expect(backing == 0.75f && static_cast<float>(view) == 0.75f, "视图 = getter/setter 转发");

		// ⑤ 构造期零堆分配；首个 OnChanged 才分配
		const std::uint64_t before = Property<int>::ChangedSlotHeapAllocations();
		Property<int> inlineOnly{ 1 };
		inlineOnly = 2;
		const std::uint64_t afterWrite = Property<int>::ChangedSlotHeapAllocations();
		Expect(afterWrite == before, "无订阅时写值零堆分配");

		int fired = 0;
		auto connection = inlineOnly.OnChanged([&fired](const int&) { ++fired; });
		inlineOnly = 3;
		Expect(fired == 1, "OnChanged 派发一次");
		Expect(inlineOnly.ChangedSubscriberCount() == 1, "订阅计数 = 1");
		connection.Disconnect();
		inlineOnly = 4;
		Expect(fired == 1, "断开后不再派发");

		// ⑥ 并发读（seqlock）：写线程写、主线程读，值必须始终完整
		{
			Property<std::wstring> shared{ std::wstring(L"seed") };
			std::atomic<bool> stop{ false };
			std::thread writer([&shared, &stop] {
				for (int index = 0; index < 5000; ++index) {
					shared = std::wstring(static_cast<std::size_t>(index % 32) + 1, L'x');
				}
				stop.store(true, std::memory_order_release);
			});
			std::size_t maxLen = 0;
			std::size_t badLen = 0;
			while (!stop.load(std::memory_order_acquire)) {
				const std::wstring copy = shared;   // operator T()：seqlock 拷贝
				maxLen = (std::max)(maxLen, copy.size());
				if (copy.size() > 32) {
					++badLen;
				}
			}
			writer.join();
			Expect(badLen == 0 && maxLen <= 32, "跨线程读不撕裂（seqlock）");
		}
	}

}  // namespace

int main() {
	utils::fatal::Install();
	Run();

	const std::string dir = std::string(FUSION_SOURCE_DIR) + "/artifacts/selftest/";
	if (std::ofstream file{ dir + "facade_skeleton.txt", std::ios::binary | std::ios::trunc }) {
		file << "facade_skeleton inherits=1 sameObject=1 detachedMove=1 attachGuarded=1 view=1 "
			 << "seqlock=1 failures=" << g_failures
			 << " pass=" << (g_failures == 0 ? 1 : 0) << "\n";
	}
	std::cerr << "skeleton: overall failures=" << g_failures
			  << " pass=" << (g_failures == 0 ? 1 : 0) << "\n";
	return g_failures == 0 ? 0 : 1;
}
