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
	//  ComponentContext：组件构造期的依赖注入
	//
	//  阶段 2 起它就是 WidgetContext 本体（同一份结构，不做第二套 DI）：
	//  老 facade 用其中的 requestRedraw/requestLayout，新组件用 propertyHost。
	// ------------------------------------------------------------------
	using ComponentContext = ::ui::detail::WidgetContext;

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

		// 容器型组件才有 Add（约束在成员存在性上：Leaf 上根本没有这个重载）。
		// 定义在 app.hpp（要用 Container/App 的完整定义）。
		template <class U>
			requires (T::kAcceptsChildren && ComponentLike<U>)
		FacadeComponent<U>& Add(typename U::Options options = {});

	private:
		explicit FacadeComponent(typename T::Options opts, const ComponentContext& context)
			: Base(std::move(opts))
			, impl_(this->OptionsRef(), this->SlotsRef(), this->EventsRef(), context) {
			// 外壳 ↔ 组件的唯一接线：框架后面所有地方（拖拽/动画/删除）都从这里拿组件。
			this->component_ = &static_cast<fusion::ui::UIComponent&>(impl_);
			// 宿主一次性扇出到 Options/Slots/Events 里的全部 Property。
			// 约定名字 AttachHost(PropertyHost*)：三个 struct 各写一个（阶段 2 落地）。
			AttachHostTo(this->OptionsRef(), context.propertyHost);
			AttachHostTo(this->SlotsRef(), context.propertyHost);
			AttachHostTo(this->EventsRef(), context.propertyHost);
		}

		template <class Holder>
		static void AttachHostTo(Holder& holder, PropertyHost* host) {
			if constexpr (requires { holder.AttachHost(host); }) {
				holder.AttachHost(host);
			}
			else {
				(void)holder;
				(void)host;
			}
		}

		friend class Container;
		friend class App;
		T impl_;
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
