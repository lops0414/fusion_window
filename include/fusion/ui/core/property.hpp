#ifndef FUSION_UI_CORE_PROPERTY_HPP
#define FUSION_UI_CORE_PROPERTY_HPP
#include <thread>

// ui::Property<T> —— 对外状态的唯一写法（AGENTS.md R29）。
//
//   widget.text = L"x";               // 赋值（线程契约见下）
//   std::wstring s = widget.text;     // 隐式读取（一次值拷贝）
//   if (widget.text == L"x") …        // 比较（自由函数 + ADL；字面量也精确匹配）
//   std::format(L"{}", widget.text)   // 格式化（Property<std::wstring> 特化）
//
// Property 本身不存值：getter/setter 由控件 facade / App 绑到底层对象（组合，不改
// 控件内部）。控件销毁后 getter 返回默认值、setter 是安全 no-op。
//
// 线程契约（R27）：
//   | 操作        | 允许线程 | 同步机制                     | 最坏阻塞 |
//   | 读/写属性   | 任意     | 第 3 步直调控件 getter/setter | 一次赋值 / 一次值拷贝 |
// 第 4 步用 WidgetCell + 帧首 commit 替换这条路径（无锁 + 下一帧生效），对外接口不变；
// 在那之前，跨线程并发写同一个属性和现有 detail::Property 一样是已知技术债。
//
// 只读属性：只给 getter（例如 ListBox::selected）——赋值是 no-op，不要用它当 setter。

#include <concepts>
#include <format>
#include <functional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace ui {

	namespace detail {
		// 动画后端专用：取属性 getter/setter 的拷贝（不改公开语义，不暴露内部存储）。
		// 见 ui/core/animation.hpp —— track 只存 setter 拷贝，不存 Property*（避免悬垂）。
		struct PropertyAccess;
	}

	template <typename T>
	class Property {
	public:
		using Getter = std::function<T()>;
		using Setter = std::function<void(const T&)>;
		// 写拦截器（facade 内部扩展点：隐式过渡 transition 用它接管外部写）。
		// 返回 true = 已处理，不再调用 setter；返回 false 或未安装 = 正常写。
		using WriteInterceptor = std::function<bool(const T&)>;
		// 属性写完成后的变更回调（在 setter 之后、调用线程上执行）。
		// 名字不带 hook：ChangedInvolve。
		using ChangedCallback = std::function<void(const T&)>;

		friend struct detail::PropertyAccess;

		Property() = default;
		explicit Property(Getter getter)
			: getter_(std::move(getter)) {
		}
		Property(Getter getter, Setter setter)
			: getter_(std::move(getter)), setter_(std::move(setter)) {
		}

		Property(const Property&) = delete;
		Property& operator=(const Property&) = delete;
		Property(Property&&) = default;
		Property& operator=(Property&&) = default;

		// 赋值：任意线程。落地由绑定的 setter 负责（标脏 + 下一帧生效）。
		// 安装写拦截器后（隐式过渡），外部首先经过拦截器；动画/布局等内部写走
		// detail::PropertyAccess::Writer 的原始 setter，不经过这里（不会回环）。
		template <typename U>
			requires (!std::same_as<std::remove_cvref_t<U>, Property>) && std::constructible_from<T, U>
		Property& operator=(U&& value) {
			T typed(std::forward<U>(value));
			if (interceptor_ && interceptor_(typed)) {
				return *this;
			}
			if (setter_) {
				setter_(typed);
			}
			if (changed_) {
				changed_(typed);
			}
			return *this;
		}

		// 注册属性变更回调（例如 text 变化后写 translateY/opacity 触发 transition）。
		void ChangedInvolve(ChangedCallback callback) {
			changed_ = std::move(callback);
		}

		// facade 内部接口：安装/清除写拦截器（返回 true 表示拦截器已处理本次写）。
		void SetWriteInterceptor(WriteInterceptor interceptor) {
			interceptor_ = std::move(interceptor);
		}

		[[nodiscard]] bool HasWriteInterceptor() const {
			return static_cast<bool>(interceptor_);
		}

		// 隐式读取：`std::wstring s = w.text;` / `const std::wstring& v = w.text;`
		// 返回**值**：TextInput 的文本必须走 LockRead() 复制一份，不能暴露内部引用。
		operator T() const {
			return getter_ ? getter_() : T{};
		}

	private:
		Getter getter_;
		Setter setter_;
		WriteInterceptor interceptor_;
		ChangedCallback changed_;
	};

	namespace detail {
		struct PropertyAccess {
			template <typename T>
			static typename Property<T>::Setter Writer(const Property<T>& property) {
				return property.setter_;
			}

			template <typename T>
			static typename Property<T>::Getter Reader(const Property<T>& property) {
				return property.getter_;
			}

			template <typename T>
			static bool Writable(const Property<T>& property) {
				return static_cast<bool>(property.setter_);
			}
		};
	} // namespace detail

	// 比较：自由函数 + ADL（R29）。两边顺序都支持。
	template <typename T>
	[[nodiscard]] bool operator==(const Property<T>& lhs, const T& rhs) {
		return static_cast<T>(lhs) == rhs;
	}

	template <typename T>
	[[nodiscard]] bool operator==(const T& lhs, const Property<T>& rhs) {
		return lhs == static_cast<T>(rhs);
	}

	template <typename T>
	[[nodiscard]] bool operator!=(const Property<T>& lhs, const T& rhs) {
		return !(lhs == rhs);
	}

	template <typename T>
	[[nodiscard]] bool operator!=(const T& lhs, const Property<T>& rhs) {
		return !(lhs == rhs);
	}

	// 字符串字面量：没有这两对精确重载时，`p == L"x"` 会同时看到
	// `operator==(Property, const std::wstring&)`（字面量转 wstring）与
	// `std::operator==(const std::wstring&, const wchar_t*)`（Property 转 wstring），
	// 两边各有一处用户定义转换 → 二义。const wchar_t* 精确匹配消除二义。
	[[nodiscard]] inline bool operator==(const Property<std::wstring>& lhs, const wchar_t* rhs) {
		return static_cast<std::wstring>(lhs) == (rhs ? rhs : L"");
	}

	[[nodiscard]] inline bool operator==(const wchar_t* lhs, const Property<std::wstring>& rhs) {
		return (lhs ? lhs : L"") == static_cast<std::wstring>(rhs);
	}

	[[nodiscard]] inline bool operator!=(const Property<std::wstring>& lhs, const wchar_t* rhs) {
		return !(lhs == rhs);
	}

	[[nodiscard]] inline bool operator!=(const wchar_t* lhs, const Property<std::wstring>& rhs) {
		return !(lhs == rhs);
	}

} // namespace ui

// std::format(L"{}", widget.text)：直接读一次属性值再按 wstring 格式化。
// parse 只接受空格式说明：当前属性没有可对齐/定宽的语义，想加时再扩展。
namespace std {

	template <>
	struct formatter<ui::Property<std::wstring>, wchar_t> {
		constexpr auto parse(std::basic_format_parse_context<wchar_t>& context) {
			return context.begin();
		}

		auto format(const ui::Property<std::wstring>& value, std::wformat_context& context) const {
			return std::format_to(context.out(), L"{}", static_cast<std::wstring>(value));
		}
	};

} // namespace std

// R4：`ui::property::all(fn)` —— 类似 Promise.all 的属性批量提交。
//
// 用法（任意线程）：
//   ui::property::all([&] {
//       clock[0].text = L"1";
//       ...
//   });
// 批内所有 property 仍在调用线程**直接写**（seqlock store），但帧首提交会被推迟，
// 直到整批结束后的下一帧一次性 apply，渲染线程不会看到"一半新一半旧"。
namespace fusion::ui::detail {

	inline std::atomic<int> g_propertyBatchDepth{ 0 };
	inline std::atomic<bool> g_propertyCommitActive{ false };
	inline std::atomic<bool> g_propertyBatchPending{ false };
	// App 注入：整批结束后叫醒渲染线程（避免 property.hpp 依赖 platform）。
	inline std::function<void()> g_propertyBatchRequestFrame;

} // namespace fusion::ui::detail

namespace fusion::ui::property {

	inline void BatchBegin() {
		using namespace fusion::ui::detail;
		g_propertyBatchPending.store(true, std::memory_order_release);
		// 只等"正在提交"的这一小段，不阻塞帧循环。
		while (g_propertyCommitActive.load(std::memory_order_acquire)) {
			std::this_thread::yield();
		}
		g_propertyBatchDepth.fetch_add(1, std::memory_order_acq_rel);
	}

	inline void BatchEnd() {
		using namespace fusion::ui::detail;
		const int depth = g_propertyBatchDepth.fetch_sub(1, std::memory_order_acq_rel) - 1;
		if (depth <= 0) {
			g_propertyBatchPending.store(false, std::memory_order_release);
			if (g_propertyBatchRequestFrame) {
				g_propertyBatchRequestFrame();
			}
		}
	}

	template <class Fn>
	void all(Fn&& fn) {
		BatchBegin();
		try {
			fn();
		}
		catch (...) {
			BatchEnd();
			throw;
		}
		BatchEnd();
	}

} // namespace fusion::ui::property

#endif  // FUSION_UI_CORE_PROPERTY_HPP
