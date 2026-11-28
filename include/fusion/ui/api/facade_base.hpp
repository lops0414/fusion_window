#ifndef FUSION_UI_API_FACADE_BASE_HPP
#define FUSION_UI_API_FACADE_BASE_HPP

// ============================================================================
//  Facade 骨架（阶段 1：基础设施；R62 / 决策 1-5）
//
//  用户唯一入口：`parent.Add<T>({.xx=...})` → 委托 `FacadeComponent<T>`。
//  Options 三件套（Options / Slots / Events）是 Facade 的**公开字段**：
//  Facade 直接继承它们，`tb.text` 就是 `T::Options::text`，不做视图、不做反射。
//
//  继承顺序（定死）：FacadeRoot → BaseLayer(WidgetFacade) → T::Options → T::Slots → T::Events
//  · Impl() 用 final 分发到 GetImpl()，所以外壳里零 override、零 static_cast 三件套；
//  · 禁拷贝禁移动只在 FacadeBase 写一次（attach 后地址必须固定：Property 的派发视图持 this）。
//
//  这个文件只依赖 widgets.hpp（WidgetFacade）与 utils.property（Property）：
//  · PropertyHost 由 App/宿主实现，ComponentContext.host 注入；
//  · Components 的构造签名统一 `(Options&, Slots&, Events&, const ComponentContext&)`（决策 5）。
// ============================================================================

namespace fusion::ui {

	// ------------------------------------------------------------------
	//  FacadeRoot：类型擦除的唯一入口（ComponentStore 只认它）
	// ------------------------------------------------------------------
	struct FacadeRoot {
		virtual ~FacadeRoot() = default;
		virtual UIComponent& Impl() noexcept = 0;
	};

	// ------------------------------------------------------------------
	//  ComponentLike：能进骨架的组件（有 Options/Slots/Events 三件套）
	// ------------------------------------------------------------------
	template <class T>
	concept ComponentLike =
		std::derived_from<T, UIComponent> &&
		requires {
			typename T::Options;
			typename T::Slots;
			typename T::Events;
		};

	// ------------------------------------------------------------------
	//  ComponentContext：组件构造期的依赖注入（取代组件 ctor 里 79 处 ComPtr 参数）
	//
	//  与现有 detail::WidgetContext 同形，额外给出宿主（PropertyHost）与组件表。
	//  阶段 1 先并存：WidgetContext 继续服务未迁移的 facade，迁移一个就少一个。
	// ------------------------------------------------------------------
	class ComponentStore;

	struct ComponentContext {
		Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory;
		Microsoft::WRL::ComPtr<ID2D1Factory1> d2dFactory;
		FontRegistry* fonts = nullptr;
		::ui::ThemeTokens tokens{};
		::ui::Theme theme{};
		ComponentStore* components = nullptr;
		PropertyHost* host = nullptr;
		// 层相关（Canvas/分层控件）阶段 3 再补：LayerHost 在 ui::detail、Layer 在 ui，
		// 现阶段引进来只会把骨架绑死在旧命名空间上。
	};

	// ------------------------------------------------------------------
	//  FacadeBase：继承顺序与三件套访问器（骨架定死）
	// ------------------------------------------------------------------
	template <class Derived, ComponentLike T, class BaseLayer>
	class FacadeBase
		: public FacadeRoot
		, public BaseLayer
		, public T::Options
		, public T::Slots
		, public T::Events {
	public:
		UIComponent& Impl() noexcept final {
			return static_cast<Derived*>(this)->GetImpl();
		}

	protected:
		explicit FacadeBase(typename T::Options opts)
			: T::Options(std::move(opts)) {
		}

		typename T::Options& OptionsRef() noexcept {
			return *static_cast<typename T::Options*>(this);
		}

		typename T::Slots& SlotsRef() noexcept {
			return *static_cast<typename T::Slots*>(this);
		}

		typename T::Events& EventsRef() noexcept {
			return *static_cast<typename T::Events*>(this);
		}

	private:
		FacadeBase(const FacadeBase&) = delete;
		FacadeBase(FacadeBase&&) = delete;
		FacadeBase& operator=(const FacadeBase&) = delete;
		FacadeBase& operator=(FacadeBase&&) = delete;
	};

	// ------------------------------------------------------------------
	//  FacadeComponent：唯一实现类（构造 private，Container 是 friend）
	// ------------------------------------------------------------------
	template <ComponentLike T>
	class FacadeComponent final : public FacadeBase<FacadeComponent<T>, T, ::ui::WidgetFacade> {
		using Base = FacadeBase<FacadeComponent<T>, T, ::ui::WidgetFacade>;

	public:
		T& GetImpl() noexcept {
			return impl_;
		}

	private:
		explicit FacadeComponent(typename T::Options opts, const ComponentContext& context)
			: Base(std::move(opts))
			, impl_(this->OptionsRef(), this->SlotsRef(), this->EventsRef(), context) {
			// 宿主一次性扇出到 Options/Slots/Events 里的全部 Property。
			AttachHostTo(this->OptionsRef(), context.host);
			AttachHostTo(this->SlotsRef(), context.host);
			AttachHostTo(this->EventsRef(), context.host);
		}

		// 递归找"有 AttachHost(PropertyHost*) 的成员"，把宿主注进去。
		// 不做反射：只认约定好的 AttachHost 名字（Property 有，其它类型没有就跳过）。
		template <class Holder>
		static void AttachHostTo(Holder& holder, PropertyHost* host) {
			AttachHostMembers(holder, host, std::make_index_sequence<kMemberCount<Holder>()>{});
		}

		template <class Holder>
		static constexpr std::size_t kMemberCount() {
			return 0;
		}

		template <class Holder, std::size_t... Index>
		static void AttachHostMembers(Holder&, PropertyHost*, std::index_sequence<Index...>) {
			// 阶段 1 只做骨架可编译性验证；真正的成员遍历在阶段 2 随 Options 落地
			// （Options 字段类型固定是 Property<T>，届时逐个 AttachHost）。
			(void)sizeof...(Index);
		}

		friend class Container;
		T impl_;
	};

	// ------------------------------------------------------------------
	//  双壳（D5）：Leaf 没有 Add；Component 有内嵌容器 + Add
	//  约束由"Add 只存在于 ComponentShell"承担（类型层面），不用 static_assert。
	// ------------------------------------------------------------------
	template <ComponentLike T>
	class LeafShell final : public FacadeComponent<T> {
	public:
		using FacadeComponent<T>::FacadeComponent;
	};

	template <ComponentLike T>
	class ComponentShell final : public FacadeComponent<T> {
	public:
		using FacadeComponent<T>::FacadeComponent;
	};

	// ------------------------------------------------------------------
	//  ComponentStore：按类型擦除持有 facade，帧首统一扇出宿主
	// ------------------------------------------------------------------
	class ComponentStore {
	public:
		template <class F, class... Args>
		F& Emplace(Args&&... args) {
			auto owned = std::make_unique<F>(std::forward<Args>(args)...);
			F& ref = *owned;
			items_.push_back(std::move(owned));
			return ref;
		}

		void AttachHost(PropertyHost* host) {
			(void)host;   // 阶段 1：宿主只挂在 Property 上，这里保留接口
		}

		[[nodiscard]] std::size_t Size() const {
			return items_.size();
		}

	private:
		std::vector<std::unique_ptr<FacadeRoot>> items_;
	};

}  // namespace fusion::ui

#endif  // FUSION_UI_API_FACADE_BASE_HPP
