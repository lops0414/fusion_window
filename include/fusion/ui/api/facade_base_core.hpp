#ifndef FUSION_UI_API_FACADE_BASE_CORE_HPP
#define FUSION_UI_API_FACADE_BASE_CORE_HPP

#include "fusion/ui/core/ui_component.hpp"

// ============================================================================
//  Facade 骨架（阶段 2）：FacadeRoot / FacadeBase / ComponentStore
//
//  这个头**不依赖** widgets.hpp（不知道 WidgetFacade 是谁），所以能在 widgets.hpp
//  之前被包含——具名 facade（ui::TextBlock 等）就写在这一层之上。
//  需要 WidgetFacade 的 FacadeComponent<T> 在 facade_base.hpp（widgets.hpp 之后）。
//
//  继承顺序（定死）：BaseLayer → T::Options → T::Slots → T::Events → T impl_
//  · Options 是**基类**，所以 `tb.text` 就是 Options::text 本身（不是视图/副本）；
//  · 禁拷贝禁移动只在 FacadeBase 写一次（attach 后地址必须固定：Property 派发视图持 this）。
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
	//  FacadeBase：骨架本体（组件实例也由它持有并构造）
	// ------------------------------------------------------------------
	template <class Derived, ComponentLike T, class BaseLayer>
	class FacadeBase
		: public FacadeRoot
		, public BaseLayer
		, public T::Options
		, public T::Slots
		, public T::Events {
	public:
		// ReleaseComponent() 之后所有权归宿主，外壳仍要能做度量/命中/属性转发，
		// 所以另有 implRaw_ 一直指向同一个对象（与改造前 facade 持 widget_ 同义）。
		T& GetImpl() noexcept {
			return *implRaw_;
		}

		const T& GetImpl() const noexcept {
			return *implRaw_;
		}

		UIComponent& Impl() noexcept final {
			return *implRaw_;
		}

		// 组件所有权移交给宿主（与改造前一致：调用后外壳仍能用 raw 指针做属性转发）。
		std::unique_ptr<UIComponent> ReleaseComponent() override {
			return std::move(impl_);
		}

		using Options = typename T::Options;
		using Slots = typename T::Slots;
		using Events = typename T::Events;

	protected:
		// 上下文按模板推导（= ComponentContext / WidgetContext）：
		// 组件与 facade 都只用到 context 里的字段，不需要知道具体类型。
		template <class Context>
		explicit FacadeBase(typename T::Options opts, const Context& context)
			: T::Options(std::move(opts))
			, impl_(std::make_unique<T>(OptionsRef(), SlotsRef(), EventsRef(), context)) {
			// 外壳 ↔ 组件的唯一接线（BaseLayer 若是 WidgetFacade 就把 component_ 接上）。
			implRaw_ = impl_.get();
			if constexpr (requires { this->component_; }) {
				this->component_ = implRaw_;
			}
			// 宿主一次性扇出到三件套里的全部 Property（约定名 AttachHost）。
			AttachHostTo(OptionsRef(), context.propertyHost);
			AttachHostTo(SlotsRef(), context.propertyHost);
			AttachHostTo(EventsRef(), context.propertyHost);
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

		FacadeBase(const FacadeBase&) = delete;
		FacadeBase(FacadeBase&&) = delete;
		FacadeBase& operator=(const FacadeBase&) = delete;
		FacadeBase& operator=(FacadeBase&&) = delete;

		// 声明顺序：三件套是基类，impl_ 必须在它们之后（构造次序）。
		// 用 unique_ptr 是为了 ReleaseComponent()：宿主接管组件后外壳只留 raw 指针。
		std::unique_ptr<T> impl_;
		T* implRaw_ = nullptr;   // ReleaseComponent 之后仍然有效
	};

	// ------------------------------------------------------------------
	//  ComponentStore：按类型擦除持有 facade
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

		[[nodiscard]] std::size_t Size() const {
			return items_.size();
		}

	private:
		std::vector<std::unique_ptr<FacadeRoot>> items_;
	};

}  // namespace fusion::ui

#endif  // FUSION_UI_API_FACADE_BASE_CORE_HPP
