#ifndef FUSION_UI_API_FACADE_BASE_HPP
#define FUSION_UI_API_FACADE_BASE_HPP

// Facade 骨架的"控件层"部分：ComponentContext 别名 + FacadeComponent<T>。
// 必须排在 widgets.hpp 之后（FacadeComponent 以 ui::WidgetFacade 为基类）。

namespace fusion::ui {

	// 组件构造期的依赖注入：就是 WidgetContext 本体（不做第二套 DI）。
	using ComponentContext = ::ui::detail::WidgetContext;

	// ------------------------------------------------------------------
	//  FacadeComponent：没有具名 facade 的组件直接用它（构造 private，Container 是 friend）
	// ------------------------------------------------------------------
	template <ComponentLike T>
	class FacadeComponent final : public FacadeBase<FacadeComponent<T>, T, ::ui::WidgetFacade> {
		using Base = FacadeBase<FacadeComponent<T>, T, ::ui::WidgetFacade>;

	public:
		using Base::Base;

		// 容器型组件才有 Add（约束在成员存在性上：Leaf 上根本没有这个重载）。
		// 定义在 app.hpp（要用 Container/App 的完整定义）。
		template <class U>
			requires (T::kAcceptsChildren && ComponentLike<U>)
		FacadeComponent<U>& Add(typename U::Options options = {});

	private:
		friend class Container;
		friend class App;
	};

}  // namespace fusion::ui

#endif  // FUSION_UI_API_FACADE_BASE_HPP
