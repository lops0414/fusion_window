#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <coroutine>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwctype>
#include <exception>
#include <functional>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <shared_mutex>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include <windows.h>
#include <d2d1_1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <imm.h>
#include <msctf.h>
#include <uianimation.h>
#include <windowsx.h>
#include <wrl.h>

namespace fusion::ui {

	using Microsoft::WRL::ComPtr;


	template <typename T>
	class Generator {
	public:
		struct promise_type;
		using handle_type = std::coroutine_handle<promise_type>;

		struct promise_type {
			T currentValue{};

			auto get_return_object() {
				return Generator(handle_type::from_promise(*this));
			}

			std::suspend_always initial_suspend() noexcept {
				return {};
			}

			std::suspend_always final_suspend() noexcept {
				return {};
			}

			std::suspend_always yield_value(T value) noexcept {
				currentValue = std::move(value);
				return {};
			}

			void return_void() noexcept {}

			void unhandled_exception() {
				std::terminate();
			}
		};

		class iterator {
		public:
			iterator() = default;
			explicit iterator(handle_type coroutine) : coroutine_(coroutine) {}

			iterator& operator++() {
				if (coroutine_) {
					coroutine_.resume();
					if (coroutine_.done()) {
						coroutine_ = {};
					}
				}
				return *this;
			}

			const T& operator*() const {
				return coroutine_.promise().currentValue;
			}

			bool operator==(std::default_sentinel_t) const {
				return !coroutine_;
			}
		private:
			handle_type coroutine_{};
		};

		Generator() = default;
		explicit Generator(handle_type coroutine) : coroutine_(coroutine) {}

		Generator(Generator&& other) noexcept
			: coroutine_(std::exchange(other.coroutine_, {})) {
		}

		Generator& operator=(Generator&& other) noexcept {
			if (this != &other) {
				if (coroutine_) {
					coroutine_.destroy();
				}
				coroutine_ = std::exchange(other.coroutine_, {});
			}
			return *this;
		}

		~Generator() {
			if (coroutine_) {
				coroutine_.destroy();
			}
		}

		iterator begin() {
			if (!coroutine_) {
				return iterator();
			}
			coroutine_.resume();
			if (coroutine_.done()) {
				return iterator();
			}
			return iterator(coroutine_);
		}

		std::default_sentinel_t end() const noexcept {
			return {};
		}

		Generator(const Generator&) = delete;
		Generator& operator=(const Generator&) = delete;

	private:
		handle_type coroutine_{};
	};

	struct GraphicsContext {
		ComPtr<ID2D1Factory1> d2dFactory;
		ComPtr<ID2D1Device> d2dDevice;
		ComPtr<ID2D1DeviceContext> d2dContext;
		ComPtr<IDWriteFactory> dwriteFactory;
	};

	struct HostCallbacks {
		std::function<void(bool)> onGridChanged;
		std::function<void(int)> onAimStyleChanged;
		std::function<void(float)> onAimRadiusChanged;
		std::function<void()> onResetCanvas;
		std::function<void(bool)> onTextInputFocusChanged;
	};

	
	inline std::atomic<int32_t> g_ImeCaretScreenX{ 0 };
	inline std::atomic<int32_t> g_ImeCaretScreenY{ 0 };
	inline std::atomic<int32_t> g_ImeCaretClientX{ 0 };
	inline std::atomic<int32_t> g_ImeCaretClientY{ 0 };
	inline std::atomic<int32_t> g_ImeCaretLineHeight{ 20 };
	inline std::atomic<bool>    g_ImeCaretValid{ false };

	struct SharedTextStoreChange {
		LONG start = 0;
		LONG oldEnd = 0;
		LONG newEnd = 0;
	};

	inline std::atomic<bool> g_TextStoreCompositionActive{ false };
	inline std::atomic<LONG> g_TextStoreCompositionStart{ 0 };
	inline std::atomic<LONG> g_TextStoreCompositionEnd{ 0 };

	struct KeyModifiers {
		bool ctrl = false;
		bool shift = false;
		bool alt = false;
	};

	enum class HorizontalAlign {
		Left,
		Center,
		Right,
	};

	enum class VerticalAlign {
		Top,
		Center,
		Bottom,
	};

	enum class LayoutHorizontalAlign {
		Stretch,
		Left,
		Center,
		Right,
	};

	enum class LayoutVerticalAlign {
		Stretch,
		Top,
		Center,
		Bottom,
	};

	struct TextStyle {
		std::wstring fontFamily = L"Segoe UI";
		float fontSize = 13.0f;
		DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL;
		DWRITE_FONT_STYLE style = DWRITE_FONT_STYLE_NORMAL;
		DWRITE_FONT_STRETCH stretch = DWRITE_FONT_STRETCH_NORMAL;
		D2D1_COLOR_F color = D2D1::ColorF(0.09f, 0.09f, 0.11f, 1.0f);
		bool underline = false;
		bool strikethrough = false;
		HorizontalAlign horizontalAlign = HorizontalAlign::Left;
		VerticalAlign verticalAlign = VerticalAlign::Top;
		std::wstring locale = L"en-us";
	};

	struct StyledTextRun {
		std::wstring text;
		TextStyle style{};
	};

	struct StyledTextRange {
		size_t start = 0;
		size_t length = 0;
		TextStyle style{};
	};

	enum class CursorKind {
		None,
		Arrow,
		Hand,
		IBeam,
	};

	class UIAnimationSystem;

	class UIAnimation {
	public:
		UIAnimation() = default;
		explicit UIAnimation(float initialValue) : cachedValue_(initialValue) {}

		void Attach(ComPtr<IUIAnimationVariable> variable) {
			variable_ = std::move(variable);
		}

		void ObserveValue(float value) {
			cachedValue_ = value;
		}

		float Value() const {
			if (variable_) {
				double value = 0.0;
				if (SUCCEEDED(variable_->GetValue(&value))) {
					return static_cast<float>(value);
				}
			}
			return cachedValue_;
		}

		IUIAnimationVariable* Variable() const {
			return variable_.Get();
		}

		bool IsAnimating() const {
			if (!variable_) {
				return false;
			}
			double finalValue = 0.0;
			return SUCCEEDED(variable_->GetFinalValue(&finalValue)) && std::fabs(static_cast<double>(Value()) - finalValue) > 1e-4;
		}

	private:
		ComPtr<IUIAnimationVariable> variable_;
		float cachedValue_ = 0.0f;
	};

	class UIAnimationSystem {
	public:
		void Initialize() {
			if (initialized_) {
				return;
			}
			initialized_ = true;
			const HRESULT initHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
			coInitialized_ = SUCCEEDED(initHr);
			if (FAILED(CoCreateInstance(CLSID_UIAnimationManager, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&manager_)))) {
				return;
			}
			CoCreateInstance(CLSID_UIAnimationTransitionLibrary, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&library_));
		}

		~UIAnimationSystem() {
			if (coInitialized_) {
				CoUninitialize();
			}
		}

		void Attach(UIAnimation& animation, float initialValue) {
			animation.ObserveValue(initialValue);
			if (!manager_) {
				return;
			}
			if (animation.Variable()) {
				return;
			}
			ComPtr<IUIAnimationVariable> variable;
			if (SUCCEEDED(manager_->CreateAnimationVariable(initialValue, &variable)) && variable) {
				animation.Attach(std::move(variable));
			}
		}

		void Animate(UIAnimation& animation, float target, double duration = 0.16, double accel = 0.3, double decel = 0.3) {
			animation.ObserveValue(target);
			if (!manager_ || !library_ || !animation.Variable()) {
				return;
			}
			double current = 0.0;
			if (FAILED(animation.Variable()->GetValue(&current)) || std::fabs(current - static_cast<double>(target)) < 1e-4) {
				return;
			}
			ComPtr<IUIAnimationStoryboard> storyboard;
			ComPtr<IUIAnimationTransition> transition;
			if (FAILED(manager_->CreateStoryboard(&storyboard)) || !storyboard) {
				return;
			}
			if (FAILED(library_->CreateAccelerateDecelerateTransition(duration, target, accel, decel, &transition)) || !transition) {
				return;
			}
			storyboard->AddTransition(animation.Variable(), transition.Get());
			storyboard->Schedule(NowSeconds());
		}

		void AnimateLinear(UIAnimation& animation, float target, double duration = 0.16) {
			animation.ObserveValue(target);
			if (!manager_ || !library_ || !animation.Variable()) {
				return;
			}
			double current = 0.0;
			if (FAILED(animation.Variable()->GetValue(&current)) || std::fabs(current - static_cast<double>(target)) < 1e-4) {
				return;
			}
			ComPtr<IUIAnimationStoryboard> storyboard;
			ComPtr<IUIAnimationTransition> transition;
			if (FAILED(manager_->CreateStoryboard(&storyboard)) || !storyboard) {
				return;
			}
			if (FAILED(library_->CreateLinearTransition(duration, target, &transition)) || !transition) {
				return;
			}
			storyboard->AddTransition(animation.Variable(), transition.Get());
			storyboard->Schedule(NowSeconds());
		}

		void Update() {
			if (manager_) {
				manager_->Update(NowSeconds());
			}
		}

		bool HasRunningAnimations() const {
			if (!manager_) {
				return false;
			}
			UI_ANIMATION_MANAGER_STATUS status = UI_ANIMATION_MANAGER_IDLE;
			return SUCCEEDED(manager_->GetStatus(&status)) && status != UI_ANIMATION_MANAGER_IDLE;
		}

	private:
		static UI_ANIMATION_SECONDS NowSeconds() {
			using clock = std::chrono::steady_clock;
			return std::chrono::duration<double>(clock::now().time_since_epoch()).count();
		}

		bool initialized_ = false;
		bool coInitialized_ = false;
		ComPtr<IUIAnimationManager> manager_;
		ComPtr<IUIAnimationTransitionLibrary> library_;
	};

	class PropertyCallback {
	public:
		static constexpr size_t InlineBytes = sizeof(void*) * 4;

		PropertyCallback() = default;
		PropertyCallback(std::nullptr_t) {}
		PropertyCallback(const PropertyCallback&) = delete;
		PropertyCallback& operator=(const PropertyCallback&) = delete;

		PropertyCallback(PropertyCallback&& other) noexcept {
			MoveFrom(std::move(other));
		}

		PropertyCallback& operator=(PropertyCallback&& other) noexcept {
			if (this != &other) {
				Reset();
				MoveFrom(std::move(other));
			}
			return *this;
		}

		~PropertyCallback() {
			Reset();
		}

		template <typename Callback>
			requires (std::is_invocable_r_v<void, std::decay_t<Callback>&> && sizeof(std::decay_t<Callback>) <= InlineBytes && alignof(std::decay_t<Callback>) <= alignof(std::max_align_t))
		PropertyCallback(Callback&& callback) {
			Emplace(std::forward<Callback>(callback));
		}

		explicit operator bool() const {
			return invoke_ != nullptr;
		}

		void operator()() {
			if (invoke_) {
				invoke_(storage_);
			}
		}

		template <typename Owner>
		static PropertyCallback Bind(Owner* owner, void (Owner::*method)()) {
			return PropertyCallback([owner, method]() {
				(owner->*method)();
			});
		}

	private:
		template <typename Callback>
		void Emplace(Callback&& callback) {
			using Stored = std::decay_t<Callback>;
			new (storage_) Stored(std::forward<Callback>(callback));
			invoke_ = [](void* storage) {
				(*static_cast<Stored*>(storage))();
			};
			destroy_ = [](void* storage) {
				static_cast<Stored*>(storage)->~Stored();
			};
			move_ = [](void* source, void* destination) {
				new (destination) Stored(std::move(*static_cast<Stored*>(source)));
				static_cast<Stored*>(source)->~Stored();
			};
		}

		void MoveFrom(PropertyCallback&& other) {
			if (!other.invoke_) {
				return;
			}
			other.move_(other.storage_, storage_);
			invoke_ = other.invoke_;
			destroy_ = other.destroy_;
			move_ = other.move_;
			other.invoke_ = nullptr;
			other.destroy_ = nullptr;
			other.move_ = nullptr;
		}

		void Reset() {
			if (destroy_) {
				destroy_(storage_);
			}
			invoke_ = nullptr;
			destroy_ = nullptr;
			move_ = nullptr;
		}

		alignas(std::max_align_t) unsigned char storage_[InlineBytes]{};
		void (*invoke_)(void*) = nullptr;
		void (*destroy_)(void*) = nullptr;
		void (*move_)(void*, void*) = nullptr;
	};

	struct PropertyCallbackToken {
		uint32_t id = 0;

		explicit operator bool() const {
			return id != 0;
		}
	};

	inline bool ColorEqualValue(const D2D1_COLOR_F& lhs, const D2D1_COLOR_F& rhs) {
		return std::fabs(lhs.r - rhs.r) <= 0.001f
			&& std::fabs(lhs.g - rhs.g) <= 0.001f
			&& std::fabs(lhs.b - rhs.b) <= 0.001f
			&& std::fabs(lhs.a - rhs.a) <= 0.001f;
	}

	inline bool TextStyleEqualValue(const TextStyle& lhs, const TextStyle& rhs) {
		return lhs.fontFamily == rhs.fontFamily
			&& std::fabs(lhs.fontSize - rhs.fontSize) <= 0.01f
			&& lhs.weight == rhs.weight
			&& lhs.style == rhs.style
			&& lhs.stretch == rhs.stretch
			&& ColorEqualValue(lhs.color, rhs.color)
			&& lhs.underline == rhs.underline
			&& lhs.strikethrough == rhs.strikethrough
			&& lhs.horizontalAlign == rhs.horizontalAlign
			&& lhs.verticalAlign == rhs.verticalAlign
			&& lhs.locale == rhs.locale;
	}

	inline bool StyledRangesEqualValue(std::span<const StyledTextRange> lhs, std::span<const StyledTextRange> rhs) {
		if (lhs.size() != rhs.size()) {
			return false;
		}
		for (size_t index = 0; index < lhs.size(); ++index) {
			if (lhs[index].start != rhs[index].start
				|| lhs[index].length != rhs[index].length
				|| !TextStyleEqualValue(lhs[index].style, rhs[index].style)) {
				return false;
			}
		}
		return true;
	}

	inline bool RectEqualValue(const D2D1_RECT_F& lhs, const D2D1_RECT_F& rhs) {
		return std::fabs(lhs.left - rhs.left) <= 0.01f
			&& std::fabs(lhs.top - rhs.top) <= 0.01f
			&& std::fabs(lhs.right - rhs.right) <= 0.01f
			&& std::fabs(lhs.bottom - rhs.bottom) <= 0.01f;
	}

	struct ColorEqualComparator {
		bool operator()(const D2D1_COLOR_F& lhs, const D2D1_COLOR_F& rhs) const {
			return ColorEqualValue(lhs, rhs);
		}
	};

	struct TextStyleEqualComparator {
		bool operator()(const TextStyle& lhs, const TextStyle& rhs) const {
			return TextStyleEqualValue(lhs, rhs);
		}
	};

	struct StyledRangesEqualComparator {
		bool operator()(const std::vector<StyledTextRange>& lhs, const std::vector<StyledTextRange>& rhs) const {
			return StyledRangesEqualValue(lhs, rhs);
		}
	};

	struct RectEqualComparator {
		bool operator()(const D2D1_RECT_F& lhs, const D2D1_RECT_F& rhs) const {
			return RectEqualValue(lhs, rhs);
		}
	};

	template <typename T, typename Equal = std::equal_to<>>
	class Property {
	public:
		Property() = default;
		explicit Property(T initialValue)
			: value_(std::move(initialValue)) {
		}

		template <typename Callback>
			requires std::is_invocable_r_v<void, std::decay_t<Callback>&>
		Property(T initialValue, Callback&& onDirty, Equal equal = Equal{})
			: value_(std::move(initialValue)), equal_(std::move(equal)) {
			AddOnDirty(std::forward<Callback>(onDirty));
		}

		Property(const Property&) = delete;
		Property& operator=(const Property&) = delete;
		Property(Property&&) = delete;
		Property& operator=(Property&&) = delete;

		const T& Get() const {
			return value_;
		}

		T& ValueRef() {
			return value_;
		}

		const T& ValueRef() const {
			return value_;
		}

		operator const T&() const {
			return value_;
		}

		const T* operator->() const {
			return &value_;
		}

		T* operator->() {
			return &value_;
		}

		Property& operator=(const T& value) {
			Assign(value);
			return *this;
		}

		Property& operator=(T&& value) {
			Assign(std::move(value));
			return *this;
		}

		template <typename Mutator>
		decltype(auto) Mutate(Mutator&& mutator) {
			T previous = value_;
			if constexpr (std::is_void_v<std::invoke_result_t<Mutator, T&>>) {
				mutator(value_);
				if (!equal_(previous, value_)) {
					NotifyDirty();
				}
				return;
			}
			else {
				auto result = mutator(value_);
				if (!equal_(previous, value_)) {
					NotifyDirty();
				}
				return result;
			}
		}

		template <typename Callback>
			requires std::is_invocable_r_v<void, std::decay_t<Callback>&>
		PropertyCallbackToken BindOnDirty(Callback&& onDirty) {
			ClearCallbacks();
			return AddOnDirty(std::forward<Callback>(onDirty));
		}

		template <typename Callback>
			requires std::is_invocable_r_v<void, std::decay_t<Callback>&>
		PropertyCallbackToken AddOnDirty(Callback&& onDirty) {
			PropertyCallback callback(std::forward<Callback>(onDirty));
			if (!callback) {
				return {};
			}
			PropertyCallbackToken token{ nextCallbackId_++ };
			if (!primaryCallback_) {
				primaryCallback_ = std::move(callback);
				primaryCallbackId_ = token.id;
				return token;
			}
			auto node = std::make_unique<CallbackNode>();
			node->token = token;
			node->callback = std::move(callback);
			node->next = std::move(extraCallbacks_);
			extraCallbacks_ = std::move(node);
			return token;
		}

		bool RemoveOnDirty(PropertyCallbackToken token) {
			if (!token) {
				return false;
			}
			if (primaryCallbackId_ == token.id) {
				primaryCallback_ = {};
				primaryCallbackId_ = 0;
				if (extraCallbacks_) {
					primaryCallback_ = std::move(extraCallbacks_->callback);
					primaryCallbackId_ = extraCallbacks_->token.id;
					extraCallbacks_ = std::move(extraCallbacks_->next);
				}
				return true;
			}
			auto* link = &extraCallbacks_;
			while (*link) {
				if ((*link)->token.id == token.id) {
					*link = std::move((*link)->next);
					return true;
				}
				link = &((*link)->next);
			}
			return false;
		}

		void UseEqualComparator(Equal equal) {
			equal_ = std::move(equal);
		}

		void Touch() {
			NotifyDirty();
		}

	private:
		struct CallbackNode {
			PropertyCallbackToken token{};
			PropertyCallback callback{};
			std::unique_ptr<CallbackNode> next{};
		};

		void NotifyDirty() {
			if (primaryCallback_) {
				primaryCallback_();
			}
			for (auto* node = extraCallbacks_.get(); node; node = node->next.get()) {
				if (node->callback) {
					node->callback();
				}
			}
		}

		void ClearCallbacks() {
			primaryCallback_ = {};
			primaryCallbackId_ = 0;
			extraCallbacks_.reset();
		}

		template <typename Value>
		void Assign(Value&& value) {
			if (equal_(value_, value)) {
				return;
			}
			value_ = std::forward<Value>(value);
			NotifyDirty();
		}

		T value_{};
		PropertyCallback primaryCallback_{};
		uint32_t primaryCallbackId_ = 0;
		uint32_t nextCallbackId_ = 1;
		std::unique_ptr<CallbackNode> extraCallbacks_{};
		Equal equal_{};
	};

	using RectProperty = Property<D2D1_RECT_F, RectEqualComparator>;
	using ColorProperty = Property<D2D1_COLOR_F, ColorEqualComparator>;
	using TextStyleProperty = Property<TextStyle, TextStyleEqualComparator>;
	using StyledRangesProperty = Property<std::vector<StyledTextRange>, StyledRangesEqualComparator>;

	template <typename Callback>
	inline ColorProperty MakeColorProperty(const D2D1_COLOR_F& initialValue, Callback&& onDirty) {
		return ColorProperty(initialValue, std::forward<Callback>(onDirty), ColorEqualComparator{});
	}

	template <typename Callback>
	inline TextStyleProperty MakeTextStyleProperty(const TextStyle& initialValue, Callback&& onDirty) {
		return TextStyleProperty(initialValue, std::forward<Callback>(onDirty), TextStyleEqualComparator{});
	}

	template <typename Callback>
	inline StyledRangesProperty MakeStyledRangesProperty(std::vector<StyledTextRange> initialValue, Callback&& onDirty) {
		return StyledRangesProperty(std::move(initialValue), std::forward<Callback>(onDirty), StyledRangesEqualComparator{});
	}

	class UIComponent {
	public:
		UIComponent()
			: boundsProperty_(D2D1::RectF(), PropertyCallback::Bind(this, &UIComponent::OnBoundsPropertyChanged), RectEqualComparator{}),
			zIndex_(0, PropertyCallback::Bind(this, &UIComponent::MarkGeometryChanged)),
			visible_(true, PropertyCallback::Bind(this, &UIComponent::OnVisiblePropertyChanged)),
			enabled_(true, PropertyCallback::Bind(this, &UIComponent::MarkContentChanged)),
			x_(0.0f, PropertyCallback::Bind(this, &UIComponent::OnPositionPropertyChanged)),
			y_(0.0f, PropertyCallback::Bind(this, &UIComponent::OnPositionPropertyChanged)),
			parent_(nullptr, PropertyCallback::Bind(this, &UIComponent::OnParentPropertyChanged)),
			layoutHorizontalAlign_(LayoutHorizontalAlign::Stretch, PropertyCallback::Bind(this, &UIComponent::MarkGeometryChanged)),
			layoutVerticalAlign_(LayoutVerticalAlign::Stretch, PropertyCallback::Bind(this, &UIComponent::MarkGeometryChanged)),
			hovered_(false, PropertyCallback::Bind(this, &UIComponent::MarkCacheDirty)),
			pressed_(false, PropertyCallback::Bind(this, &UIComponent::MarkCacheDirty)),
			focused_(false, PropertyCallback::Bind(this, &UIComponent::MarkCacheDirty)),
			bounds(boundsProperty_),
			zIndex(zIndex_),
			visible(visible_),
			enabled(enabled_),
			x(x_),
			y(y_),
			parent(parent_),
			layoutHorizontalAlign(layoutHorizontalAlign_),
			layoutVerticalAlign(layoutVerticalAlign_),
			bounds_(boundsProperty_.ValueRef()) {
		}

		virtual ~UIComponent() = default;

		void AttachAnimationSystem(UIAnimationSystem* animator) {
			animator_ = animator;
			if (!animator_) {
				return;
			}
			animator_->Attach(hoverAnimation_, hovered_ ? 1.0f : 0.0f);
			animator_->Attach(pressAnimation_, pressed_ ? 1.0f : 0.0f);
			animator_->Attach(focusAnimation_, focused_ ? 1.0f : 0.0f);
			for (auto& [_, animation] : customAnimations_) {
				animator_->Attach(animation, animation.Value());
			}
			OnAttachAnimations();
		}

		const D2D1_RECT_F& Bounds() const {
			return bounds_;
		}

		float X() const {
			return x_;
		}

		float Y() const {
			return y_;
		}

		UIComponent* Parent() const {
			return parent_;
		}

		LayoutHorizontalAlign HorizontalLayoutAlign() const {
			return layoutHorizontalAlign_;
		}

		LayoutVerticalAlign VerticalLayoutAlign() const {
			return layoutVerticalAlign_;
		}

		bool IsLayoutManaged() const {
			return layoutManaged_;
		}

		void SetLayoutManaged(bool managed) {
			layoutManaged_ = managed;
		}

		void SetLayoutManagedBounds(const D2D1_RECT_F& bounds) {
			layoutManaged_ = true;
			if (RectEqualValue(bounds_, bounds)) {
				positionSyncGuard_ = true;
				x_.ValueRef() = bounds.left;
				y_.ValueRef() = bounds.top;
				positionSyncGuard_ = false;
				return;
			}
			boundsProperty_ = bounds;
		}

		int ZIndex() const {
			return zIndex_;
		}

		bool Visible() const {
			return visible_;
		}

		bool Enabled() const {
			return enabled_;
		}

		bool Focused() const {
			return focused_;
		}

		virtual bool IsDynamic() const {
			return false;
		}

		virtual bool IsFocusable() const {
			return false;
		}

		virtual bool WantsFrameTick() const {
			return IsAnimating();
		}

		bool CanFocus() const {
			return visible_ && enabled_ && IsFocusable();
		}

		virtual CursorKind Cursor() const {
			return IsFocusable() ? CursorKind::Hand : CursorKind::Arrow;
		}

		virtual CursorKind CursorAt(D2D1_POINT_2F point) const {
			(void)point;
			return Cursor();
		}

		virtual void Render(ID2D1DeviceContext* context) = 0;

		virtual bool SupportsCachedRendering() const {
			return true;
		}

		bool NeedsRedraw() const {
			return dirty_ || cacheDirty_;
		}

		void MarkDirty() {
			dirty_ = true;
		}

		void MarkContentChanged() {
			contentChanged_ = true;
			cacheDirty_ = true;
			dirty_ = true;
		}

		void ClearRenderCache() {
			renderCache_.Reset();
			cacheDirty_ = true;
			dirty_ = true;
		}

		bool NeedsCacheRefresh() const {
			return cacheDirty_ || !renderCache_;
		}

		bool RenderCached(ID2D1DeviceContext* context) {
			if (!context || !visible_) {
				return false;
			}
			bool rebuilt = false;
			if (!SupportsCachedRendering()) {
				const bool rebuilt = cacheDirty_ || !renderCache_;
				Render(context);
				dirty_ = false;
				cacheDirty_ = false;
				ResetContentChanged();
				return rebuilt;
			}
			const bool animationOnly = IsOnlyAnimating();
			if (WantsFrameTick()) {
				Render(context);
				dirty_ = false;
				return rebuilt;
			}
			if (NeedsCacheRefresh()) {
				if (!animationOnly) {
					RebuildRenderCache(context);
					rebuilt = true;
				}
			}
			if (animationOnly || !renderCache_) {
				Render(context);
				dirty_ = false;
				return rebuilt;
			}
			if (renderCache_) {
				context->DrawImage(renderCache_.Get());
			}
			dirty_ = false;
			return rebuilt;
		}

		virtual void OnHover(bool hovered) {
			hovered_ = hovered;
			Animate(hoverAnimation_, hovered_ ? 1.0f : 0.0f);
		}

		virtual void OnFocus(bool focused) {
			focused_ = focused;
			Animate(focusAnimation_, focused_ ? 1.0f : 0.0f);
		}

		virtual void OnPointerDown(D2D1_POINT_2F) {
			pressed_ = true;
			Animate(pressAnimation_, 1.0f);
		}

		virtual void OnPointerUp(D2D1_POINT_2F) {
			pressed_ = false;
			Animate(pressAnimation_, 0.0f);
		}

		virtual void OnPointerMove(D2D1_POINT_2F) {}
		virtual bool OnMouseWheel(int, D2D1_POINT_2F) { return false; }
		virtual void OnKeyDown(WPARAM, const KeyModifiers&) {}
		virtual void OnChar(wchar_t) {}
		virtual void OnImeStart(HWND) {}
		virtual void OnImeComposition(HWND, LPARAM) {}
		virtual void OnImeEnd(HWND) {}
		virtual void RefreshImeWindowPosition(HWND) {}

		virtual bool HasOpenPopup() const {
			return false;
		}

		virtual bool CapturePointerOutsidePopup() const {
			return false;
		}

		virtual bool PopupHitTest(D2D1_POINT_2F point) const {
			return HasOpenPopup() && PointInRect(bounds_, point);
		}

		virtual bool HitTest(ID2D1Factory1* factory, D2D1_POINT_2F point) const {
			if (!visible_ || !enabled_) {
				return false;
			}
			if (!PointInRect(bounds_, point)) {
				return false;
			}
			if (!factory) {
				return true;
			}
			ComPtr<ID2D1Geometry> geometry;
			if (FAILED(CreateHitGeometry(factory, &geometry)) || !geometry) {
				return true;
			}
			BOOL contains = FALSE;
			if (FAILED(geometry->FillContainsPoint(point, nullptr, D2D1_DEFAULT_FLATTENING_TOLERANCE, &contains))) {
				return true;
			}
			return contains == TRUE;
		}

		static bool PointInRect(const D2D1_RECT_F& rect, D2D1_POINT_2F point) {
			return point.x >= rect.left && point.x <= rect.right && point.y >= rect.top && point.y <= rect.bottom;
		}

		void RegisterAnimationSlot(std::wstring key, float initialValue = 0.0f) {
			auto [it, inserted] = customAnimations_.try_emplace(std::move(key), UIAnimation(initialValue));
			if (!inserted) {
				it->second.ObserveValue(initialValue);
			}
			if (animator_) {
				animator_->Attach(it->second, it->second.Value());
			}
			MarkCacheDirty();
		}

		void AnimateSlot(std::wstring_view key, float target, double duration = 0.16, double accel = 0.3, double decel = 0.3) {
			auto animation = customAnimations_.find(std::wstring(key));
			if (animation == customAnimations_.end()) {
				RegisterAnimationSlot(std::wstring(key), target);
				animation = customAnimations_.find(std::wstring(key));
			}
			Animate(animation->second, target, duration, accel, decel);
		}

		void AnimateSlotLinear(std::wstring_view key, float target, double duration = 0.16) {
			auto animation = customAnimations_.find(std::wstring(key));
			if (animation == customAnimations_.end()) {
				RegisterAnimationSlot(std::wstring(key), target);
				animation = customAnimations_.find(std::wstring(key));
			}
			AnimateLinear(animation->second, target, duration);
		}

		float AnimationSlotValue(std::wstring_view key, float fallback = 0.0f) const {
			auto animation = customAnimations_.find(std::wstring(key));
			return animation == customAnimations_.end() ? fallback : animation->second.Value();
		}

	protected:
		virtual void OnAttachAnimations() {}

		void MarkGeometryChanged() {
			cacheDirty_ = true;
			dirty_ = true;
		}

		void MarkCacheDirty() {
			cacheDirty_ = true;
			dirty_ = true;
		}

		template <typename T>
		bool AssignAndDirty(T& slot, const T& value) const {
			if (slot == value) {
				return false;
			}
			slot = value;
			const_cast<UIComponent*>(this)->MarkCacheDirty();
			return true;
		}

		virtual bool IsOnlyAnimating() const {
			return IsAnimating() && !contentChanged_;
		}

		void ResetContentChanged() {
			contentChanged_ = false;
		}

		void Animate(UIAnimation& animation, float target, double duration = 0.16, double accel = 0.3, double decel = 0.3) {
			if (!ShouldAnimate(animation, target)) {
				return;
			}
			MarkCacheDirty();
			if (animator_) {
				animator_->Animate(animation, target, duration, accel, decel);
			}
			else {
				animation.ObserveValue(target);
			}
		}

		void AnimateLinear(UIAnimation& animation, float target, double duration = 0.16) {
			if (!ShouldAnimate(animation, target)) {
				return;
			}
			MarkCacheDirty();
			if (animator_) {
				animator_->AnimateLinear(animation, target, duration);
			}
			else {
				animation.ObserveValue(target);
			}
		}

		float HoverProgress() const {
			return hoverAnimation_.Value();
		}

		float PressProgress() const {
			return pressAnimation_.Value();
		}

		float FocusProgress() const {
			return focusAnimation_.Value();
		}

		bool HasRunningOwnAnimations() const {
			if (hoverAnimation_.IsAnimating() || pressAnimation_.IsAnimating() || focusAnimation_.IsAnimating()) {
				return true;
			}
			for (const auto& [_, animation] : customAnimations_) {
				if (animation.IsAnimating()) {
					return true;
				}
			}
			return false;
		}

		virtual bool IsAnimating() const {
			return HasRunningOwnAnimations();
		}

		virtual HRESULT CreateHitGeometry(ID2D1Factory1* factory, ID2D1Geometry** geometry) const {
			if (!factory || !geometry) {
				return E_INVALIDARG;
			}
			return factory->CreateRectangleGeometry(bounds_, reinterpret_cast<ID2D1RectangleGeometry**>(geometry));
		}

	public:
		RectProperty& bounds;
		Property<int>& zIndex;
		Property<bool>& visible;
		Property<bool>& enabled;
		Property<float>& x;
		Property<float>& y;
		Property<UIComponent*>& parent;
		Property<LayoutHorizontalAlign>& layoutHorizontalAlign;
		Property<LayoutVerticalAlign>& layoutVerticalAlign;

	protected:
		D2D1_RECT_F& bounds_;
		RectProperty boundsProperty_;
		Property<float> x_;
		Property<float> y_;
		Property<UIComponent*> parent_;
		Property<LayoutHorizontalAlign> layoutHorizontalAlign_;
		Property<LayoutVerticalAlign> layoutVerticalAlign_;
		bool positionSyncGuard_ = false;
		bool layoutManaged_ = false;

		void OnBoundsPropertyChanged() {
			if (!positionSyncGuard_) {
				positionSyncGuard_ = true;
				x_.ValueRef() = bounds_.left;
				y_.ValueRef() = bounds_.top;
				positionSyncGuard_ = false;
			}
			MarkGeometryChanged();
		}

		void OnPositionPropertyChanged() {
			if (positionSyncGuard_ || layoutManaged_) {
				MarkGeometryChanged();
				return;
			}
			const float width = bounds_.right - bounds_.left;
			const float height = bounds_.bottom - bounds_.top;
			positionSyncGuard_ = true;
			boundsProperty_ = D2D1::RectF(x_, y_, x_ + width, y_ + height);
			positionSyncGuard_ = false;
		}

		void OnParentPropertyChanged() {
			MarkGeometryChanged();
		}

		void OnVisiblePropertyChanged() {
			if (!visible_) {
				hovered_ = false;
				pressed_ = false;
				focused_ = false;
				Animate(hoverAnimation_, 0.0f, 0.10);
				Animate(pressAnimation_, 0.0f, 0.10);
				Animate(focusAnimation_, 0.0f, 0.10);
			}
			MarkContentChanged();
		}

		Property<int> zIndex_;
		Property<bool> visible_;
		Property<bool> enabled_;
		Property<bool> hovered_;
		Property<bool> pressed_;
		Property<bool> focused_;
		UIAnimationSystem* animator_ = nullptr;
		UIAnimation hoverAnimation_{};
		UIAnimation pressAnimation_{};
		UIAnimation focusAnimation_{};
		std::unordered_map<std::wstring, UIAnimation> customAnimations_;
		bool dirty_ = true;
		bool cacheDirty_ = true;
		bool contentChanged_ = true;
		ComPtr<ID2D1CommandList> renderCache_;

	private:
		static bool ShouldAnimate(const UIAnimation& animation, float target) {
			double finalValue = 0.0;
			if (animation.Variable() && SUCCEEDED(animation.Variable()->GetFinalValue(&finalValue))) {
				return std::fabs(finalValue - static_cast<double>(target)) > 1e-4;
			}
			return std::fabs(static_cast<double>(animation.Value()) - static_cast<double>(target)) > 1e-4;
		}

	private:
		void RebuildRenderCache(ID2D1DeviceContext* context) {
			ComPtr<ID2D1Image> previousTarget;
			context->GetTarget(&previousTarget);
			renderCache_.Reset();
			context->CreateCommandList(&renderCache_);
			if (!renderCache_) {
				return;
			}
			context->SetTarget(renderCache_.Get());
			Render(context);
			context->SetTarget(previousTarget.Get());
			renderCache_->Close();
			cacheDirty_ = false;
			ResetContentChanged();
			dirty_ = false;
		}
	};

	class LayoutBase {
	public:
		virtual ~LayoutBase() = default;
		virtual float Arrange(std::span<UIComponent*> items, const D2D1_RECT_F& bounds, float dpiScale, float scrollOffset = 0.0f) = 0;
	};

	class VerticalStackLayout final : public LayoutBase {
	public:
		VerticalStackLayout(float padding, float gap) : padding_(padding), gap_(gap) {}

		float Arrange(std::span<UIComponent*> items, const D2D1_RECT_F& bounds, float, float scrollOffset = 0.0f) override {
			float y = bounds.top + padding_ - scrollOffset;
			float contentHeight = padding_;
			bool hasVisibleItems = false;
			for (auto* item : items) {
				if (!item || !item->Visible()) {
					continue;
				}
				if (hasVisibleItems) {
					contentHeight += gap_;
				}
				const float availableWidth = (std::max)(1.0f, (bounds.right - bounds.left) - padding_ * 2.0f);
				const float intrinsicWidth = (std::max)(1.0f, item->Bounds().right - item->Bounds().left);
				const float height = (std::max)(1.0f, item->Bounds().bottom - item->Bounds().top);
				float arrangedWidth = availableWidth;
				float x = bounds.left + padding_;
				switch (item->HorizontalLayoutAlign()) {
				case LayoutHorizontalAlign::Left:
					arrangedWidth = (std::min)(intrinsicWidth, availableWidth);
					x = bounds.left + padding_;
					break;
				case LayoutHorizontalAlign::Center:
					arrangedWidth = (std::min)(intrinsicWidth, availableWidth);
					x = bounds.left + padding_ + (availableWidth - arrangedWidth) * 0.5f;
					break;
				case LayoutHorizontalAlign::Right:
					arrangedWidth = (std::min)(intrinsicWidth, availableWidth);
					x = bounds.right - padding_ - arrangedWidth;
					break;
				case LayoutHorizontalAlign::Stretch:
				default:
					arrangedWidth = availableWidth;
					x = bounds.left + padding_;
					break;
				}
				const D2D1_RECT_F arrangedBounds = D2D1::RectF(x, y, x + arrangedWidth, y + height);
				const auto& currentBounds = item->Bounds();
				if (std::fabs(currentBounds.left - arrangedBounds.left) > 0.01f
					|| std::fabs(currentBounds.top - arrangedBounds.top) > 0.01f
					|| std::fabs(currentBounds.right - arrangedBounds.right) > 0.01f
					|| std::fabs(currentBounds.bottom - arrangedBounds.bottom) > 0.01f) {
					item->SetLayoutManagedBounds(arrangedBounds);
				}
				y += height + gap_;
				contentHeight += height;
				hasVisibleItems = true;
			}
			return contentHeight + padding_;
		}

	private:
		float padding_ = 0.0f;
		float gap_ = 0.0f;
	};

	class HorizontalStackLayout final : public LayoutBase {
	public:
		HorizontalStackLayout(float padding, float gap) : padding_(padding), gap_(gap) {}

		float Arrange(std::span<UIComponent*> items, const D2D1_RECT_F& bounds, float, float scrollOffset = 0.0f) override {
			float x = bounds.left + padding_ - scrollOffset;
			float contentWidth = padding_;
			bool hasVisibleItems = false;
			for (auto* item : items) {
				if (!item || !item->Visible()) {
					continue;
				}
				if (hasVisibleItems) {
					contentWidth += gap_;
				}
				const float availableHeight = (std::max)(1.0f, (bounds.bottom - bounds.top) - padding_ * 2.0f);
				const float width = (std::max)(1.0f, item->Bounds().right - item->Bounds().left);
				const float intrinsicHeight = (std::max)(1.0f, item->Bounds().bottom - item->Bounds().top);
				float arrangedHeight = availableHeight;
				float y = bounds.top + padding_;
				switch (item->VerticalLayoutAlign()) {
				case LayoutVerticalAlign::Top:
					arrangedHeight = (std::min)(intrinsicHeight, availableHeight);
					y = bounds.top + padding_;
					break;
				case LayoutVerticalAlign::Center:
					arrangedHeight = (std::min)(intrinsicHeight, availableHeight);
					y = bounds.top + padding_ + (availableHeight - arrangedHeight) * 0.5f;
					break;
				case LayoutVerticalAlign::Bottom:
					arrangedHeight = (std::min)(intrinsicHeight, availableHeight);
					y = bounds.bottom - padding_ - arrangedHeight;
					break;
				case LayoutVerticalAlign::Stretch:
				default:
					arrangedHeight = availableHeight;
					y = bounds.top + padding_;
					break;
				}
				const D2D1_RECT_F arrangedBounds = D2D1::RectF(x, y, x + width, y + arrangedHeight);
				item->SetLayoutManagedBounds(arrangedBounds);
				x += width + gap_;
				contentWidth += width;
				hasVisibleItems = true;
			}
			return contentWidth + padding_;
		}

	private:
		float padding_ = 0.0f;
		float gap_ = 0.0f;
	};

	class AlignmentLayout final : public LayoutBase {
	public:
		AlignmentLayout(float padding, LayoutHorizontalAlign horizontalAlign, LayoutVerticalAlign verticalAlign)
			: padding_(padding), horizontalAlign_(horizontalAlign), verticalAlign_(verticalAlign) {}

		float Arrange(std::span<UIComponent*> items, const D2D1_RECT_F& bounds, float, float scrollOffset = 0.0f) override {
			float maxBottom = bounds.top + padding_;
			for (auto* item : items) {
				if (!item || !item->Visible()) {
					continue;
				}
				const float availableWidth = (std::max)(1.0f, (bounds.right - bounds.left) - padding_ * 2.0f);
				const float availableHeight = (std::max)(1.0f, (bounds.bottom - bounds.top) - padding_ * 2.0f);
				const float width = (std::min)((std::max)(1.0f, item->Bounds().right - item->Bounds().left), availableWidth);
				const float height = (std::min)((std::max)(1.0f, item->Bounds().bottom - item->Bounds().top), availableHeight);

				const auto resolveX = [&](LayoutHorizontalAlign align) {
					switch (align) {
					case LayoutHorizontalAlign::Left:
						return bounds.left + padding_;
					case LayoutHorizontalAlign::Center:
						return bounds.left + padding_ + (availableWidth - width) * 0.5f;
					case LayoutHorizontalAlign::Right:
						return bounds.right - padding_ - width;
					case LayoutHorizontalAlign::Stretch:
					default:
						return bounds.left + padding_;
					}
				};

				const auto resolveY = [&](LayoutVerticalAlign align) {
					switch (align) {
					case LayoutVerticalAlign::Top:
						return bounds.top + padding_ - scrollOffset;
					case LayoutVerticalAlign::Center:
						return bounds.top + padding_ + (availableHeight - height) * 0.5f - scrollOffset;
					case LayoutVerticalAlign::Bottom:
						return bounds.bottom - padding_ - height - scrollOffset;
					case LayoutVerticalAlign::Stretch:
					default:
						return bounds.top + padding_ - scrollOffset;
					}
				};

				const LayoutHorizontalAlign resolvedHorizontal = item->HorizontalLayoutAlign() == LayoutHorizontalAlign::Stretch ? horizontalAlign_ : item->HorizontalLayoutAlign();
				const LayoutVerticalAlign resolvedVertical = item->VerticalLayoutAlign() == LayoutVerticalAlign::Stretch ? verticalAlign_ : item->VerticalLayoutAlign();
				const float x = resolveX(resolvedHorizontal);
				const float y = resolveY(resolvedVertical);
				item->SetLayoutManagedBounds(D2D1::RectF(x, y, x + width, y + height));
				maxBottom = (std::max)(maxBottom, y + height);
			}
			return (maxBottom - bounds.top) + padding_;
		}

	private:
		float padding_ = 0.0f;
		LayoutHorizontalAlign horizontalAlign_ = LayoutHorizontalAlign::Left;
		LayoutVerticalAlign verticalAlign_ = LayoutVerticalAlign::Top;
	};

	namespace detail {

		constexpr float kCardRadius = 14.0f;
		constexpr float kControlHeight = 36.0f;
		constexpr float kCardWidth = 344.0f;
		constexpr float kSmallGap = 12.0f;
		constexpr float kLineHeight = 18.0f;

		inline D2D1_COLOR_F MakeColor(float r, float g, float b, float a = 1.0f) {
			return D2D1::ColorF(r, g, b, a);
		}

		inline float Clamp01(float value) {
			return (std::clamp)(value, 0.0f, 1.0f);
		}

		enum class ScrollOrientation {
			Horizontal,
			Vertical,
		};

		inline bool NearlyEqual(float lhs, float rhs, float epsilon = 0.25f) {
			return std::fabs(lhs - rhs) <= epsilon;
		}

		inline bool ColorEqual(const D2D1_COLOR_F& lhs, const D2D1_COLOR_F& rhs) {
			return NearlyEqual(lhs.r, rhs.r, 0.001f) && NearlyEqual(lhs.g, rhs.g, 0.001f) && NearlyEqual(lhs.b, rhs.b, 0.001f) && NearlyEqual(lhs.a, rhs.a, 0.001f);
		}

		inline bool TextStyleEqual(const TextStyle& lhs, const TextStyle& rhs) {
			return lhs.fontFamily == rhs.fontFamily && NearlyEqual(lhs.fontSize, rhs.fontSize, 0.01f) && lhs.weight == rhs.weight && lhs.style == rhs.style && lhs.stretch == rhs.stretch && ColorEqual(lhs.color, rhs.color) && lhs.underline == rhs.underline && lhs.strikethrough == rhs.strikethrough && lhs.horizontalAlign == rhs.horizontalAlign && lhs.verticalAlign == rhs.verticalAlign && lhs.locale == rhs.locale;
		}

		inline bool StyledRangesEqual(std::span<const StyledTextRange> lhs, std::span<const StyledTextRange> rhs) {
			if (lhs.size() != rhs.size()) {
				return false;
			}
			for (size_t index = 0; index < lhs.size(); ++index) {
				if (lhs[index].start != rhs[index].start || lhs[index].length != rhs[index].length || !TextStyleEqual(lhs[index].style, rhs[index].style)) {
					return false;
				}
			}
			return true;
		}

		ComPtr<IDWriteTextLayout> CreateStyledTextLayout(
			IDWriteFactory* factory,
			IDWriteTextFormat* fallbackFormat,
			std::wstring_view text,
			float width,
			float height,
			const TextStyle* baseStyle,
			std::span<const StyledTextRange> ranges = {});

		ComPtr<ID2D1SolidColorBrush> CreateBrush(ID2D1DeviceContext* context, const D2D1_COLOR_F& color);

		// 缓存最近若干个 layout，而不是只保留一个。
		// 原因：调用方拿到的 IDWriteTextLayout* 是裸指针，一旦缓存把它 Reset 掉，
		// 同一帧内仍在使用的旧指针就悬垂，DWrite 内部会直接访问违例。
		// 保留 kCapacity 份可让同帧多次取不同参数的 layout 同时有效。
		class TextLayoutCache {
		public:
			IDWriteTextLayout* GetOrCreate(
				IDWriteFactory* factory,
				IDWriteTextFormat* format,
				std::wstring_view text,
				float width,
				float height,
				const TextStyle* style = nullptr,
				std::span<const StyledTextRange> ranges = {},
				DWRITE_WORD_WRAPPING wrapping = DWRITE_WORD_WRAPPING_NO_WRAP) {
				const float effectiveWidth = (std::max)(1.0f, width);
				const float effectiveHeight = (std::max)(1.0f, height);
				const bool hasStyle = style != nullptr;
				if (dirty_) {
					entries_.clear();
					dirty_ = false;
				}
				for (auto& entry : entries_) {
					if (entry.factory == factory && entry.format == format && entry.text == text
						&& NearlyEqual(entry.width, effectiveWidth) && NearlyEqual(entry.height, effectiveHeight)
						&& entry.wrapping == wrapping && entry.hasStyle == hasStyle
						&& (!hasStyle || TextStyleEqual(entry.style, *style))
						&& StyledRangesEqual(entry.ranges, ranges)) {
						entry.tick = ++clock_;
						return entry.layout.Get();
					}
				}

				Entry entry;
				entry.factory = factory;
				entry.format = format;
				entry.text.assign(text.begin(), text.end());
				entry.width = effectiveWidth;
				entry.height = effectiveHeight;
				entry.wrapping = wrapping;
				entry.hasStyle = hasStyle;
				if (hasStyle) {
					entry.style = *style;
				}
				entry.ranges.assign(ranges.begin(), ranges.end());
				entry.layout = CreateStyledTextLayout(factory, format, entry.text, effectiveWidth, effectiveHeight, hasStyle ? &entry.style : nullptr, entry.ranges);
				if (entry.layout) {
					entry.layout->SetWordWrapping(wrapping);
				}
				entry.tick = ++clock_;
				entries_.push_back(std::move(entry));
				if (entries_.size() > kCapacity) {
					auto oldest = std::min_element(entries_.begin(), entries_.end(),
						[](const Entry& a, const Entry& b) { return a.tick < b.tick; });
					entries_.erase(oldest);
				}
				return entries_.back().layout.Get();
			}

			void Invalidate() {
				dirty_ = true;
			}

		private:
			struct Entry {
				ComPtr<IDWriteTextLayout> layout;
				std::wstring text;
				std::vector<StyledTextRange> ranges;
				TextStyle style{};
				IDWriteFactory* factory = nullptr;
				IDWriteTextFormat* format = nullptr;
				float width = 0.0f;
				float height = 0.0f;
				DWRITE_WORD_WRAPPING wrapping = DWRITE_WORD_WRAPPING_NO_WRAP;
				bool hasStyle = false;
				uint64_t tick = 0;
			};

			static constexpr size_t kCapacity = 4;
			std::vector<Entry> entries_;
			uint64_t clock_ = 0;
			bool dirty_ = false;
		};

		struct ScrollbarState {
			ScrollOrientation orientation = ScrollOrientation::Vertical;
			D2D1_RECT_F viewport{ D2D1::RectF() };
			float contentExtent = 0.0f;
			float offset = 0.0f;
			float inset = 10.0f;
			float edgePadding = 2.0f;
			float baseThickness = 8.0f;
			float hoverThickness = 8.0f;
			float minThumbExtent = 24.0f;
			bool hovered = false;
			bool dragging = false;

			float ViewportExtent() const {
				return orientation == ScrollOrientation::Vertical ? (std::max)(1.0f, viewport.bottom - viewport.top) : (std::max)(1.0f, viewport.right - viewport.left);
			}

			float MaxOffset() const {
				return (std::max)(0.0f, contentExtent - ViewportExtent());
			}

			bool Visible() const {
				return MaxOffset() > 0.5f;
			}

			float Thickness() const {
				return dragging || hovered ? hoverThickness : baseThickness;
			}

			D2D1_RECT_F TrackBounds() const {
				const float thickness = Thickness();
				if (orientation == ScrollOrientation::Vertical) {
					const float right = viewport.right - edgePadding;
					return D2D1::RectF(right - thickness, viewport.top + inset, right, viewport.bottom - inset);
				}
				const float bottom = viewport.bottom - edgePadding;
				return D2D1::RectF(viewport.left + inset, bottom - thickness, viewport.right - inset, bottom);
			}

			D2D1_RECT_F ThumbBounds() const {
				const auto track = TrackBounds();
				const float trackExtent = orientation == ScrollOrientation::Vertical ? (std::max)(1.0f, track.bottom - track.top) : (std::max)(1.0f, track.right - track.left);
				const float viewportExtent = ViewportExtent();
				const float effectiveContent = (std::max)(contentExtent, viewportExtent);
				const float thumbExtent = (std::max)(minThumbExtent, trackExtent * (viewportExtent / effectiveContent));
				const float maxOffset = MaxOffset();
				const float normalized = maxOffset <= 0.0f ? 0.0f : (std::clamp)(offset / maxOffset, 0.0f, 1.0f);
				if (orientation == ScrollOrientation::Vertical) {
					const float thumbTop = track.top + (trackExtent - thumbExtent) * normalized;
					return D2D1::RectF(track.left, thumbTop, track.right, thumbTop + thumbExtent);
				}
				const float thumbLeft = track.left + (trackExtent - thumbExtent) * normalized;
				return D2D1::RectF(thumbLeft, track.top, thumbLeft + thumbExtent, track.bottom);
			}

			bool HitTrack(D2D1_POINT_2F point) const {
				return Visible() && UIComponent::PointInRect(TrackBounds(), point);
			}

			bool HitThumb(D2D1_POINT_2F point) const {
				return Visible() && UIComponent::PointInRect(ThumbBounds(), point);
			}
		};

		inline float ScrollbarOffsetForPointer(const ScrollbarState& state, float axisPoint) {
			const auto track = state.TrackBounds();
			const auto thumb = state.ThumbBounds();
			const float maxOffset = state.MaxOffset();
			if (maxOffset <= 0.0f) {
				return 0.0f;
			}
			const float trackStart = state.orientation == ScrollOrientation::Vertical ? track.top : track.left;
			const float trackEnd = state.orientation == ScrollOrientation::Vertical ? track.bottom : track.right;
			const float thumbExtent = state.orientation == ScrollOrientation::Vertical ? (thumb.bottom - thumb.top) : (thumb.right - thumb.left);
			const float usableExtent = (std::max)(1.0f, (trackEnd - trackStart) - thumbExtent);
			const float thumbStart = (std::clamp)(axisPoint - thumbExtent * 0.5f, trackStart, trackEnd - thumbExtent);
			return ((thumbStart - trackStart) / usableExtent) * maxOffset;
		}

		enum class SharedBrushSlot {
			Primary = 0,
			Secondary = 1,
			Tertiary = 2,
		};

		inline std::array<ComPtr<ID2D1SolidColorBrush>, 3>& SharedBrushPool() {
			static std::array<ComPtr<ID2D1SolidColorBrush>, 3> brushes;
			return brushes;
		}

		inline void EnsureSharedBrushPool(ID2D1DeviceContext* context) {
			if (!context) {
				return;
			}
			auto& brushes = SharedBrushPool();
			for (auto& brush : brushes) {
				if (!brush) {
					context->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f), &brush);
				}
			}
		}

		inline D2D1_COLOR_F ApplyBrushOpacity(D2D1_COLOR_F color, float opacity) {
			color.a *= (std::clamp)(opacity, 0.0f, 1.0f);
			return color;
		}

		inline ID2D1SolidColorBrush* PrepareSharedBrush(ID2D1DeviceContext* context, SharedBrushSlot slot, const D2D1_COLOR_F& color, float opacity = 1.0f) {
			if (!context) {
				return nullptr;
			}
			EnsureSharedBrushPool(context);
			auto& brush = SharedBrushPool()[static_cast<size_t>(slot)];
			if (!brush) {
				return nullptr;
			}
			brush->SetOpacity(1.0f);
			brush->SetColor(ApplyBrushOpacity(color, opacity));
			return brush.Get();
		}

		inline void DrawRadixScrollbar(ID2D1DeviceContext* context, const ScrollbarState& state, ID2D1SolidColorBrush* thumbSource, ID2D1SolidColorBrush* trackSource, float visibility = 1.0f) {
			if (!context || !state.Visible() || !thumbSource || !trackSource || visibility <= 0.001f) {
				return;
			}
			const auto track = state.TrackBounds();
			auto thumb = state.ThumbBounds();
			const auto trackColor = trackSource->GetColor();
			const auto thumbColor = thumbSource->GetColor();
			const float trackOpacity = (state.dragging ? 0.22f : (state.hovered ? 0.18f : 0.14f)) * visibility;
			const float thumbOpacity = (state.dragging ? 0.84f : (state.hovered ? 0.74f : 0.62f)) * visibility;
			if (state.orientation == ScrollOrientation::Vertical) {
				thumb.left += 0.5f;
				thumb.right -= 0.5f;
			}
			else {
				thumb.top += 0.5f;
				thumb.bottom -= 0.5f;
			}
			const auto roundedRect = [](const D2D1_RECT_F& rect) {
				const float width = (std::max)(0.0f, rect.right - rect.left);
				const float height = (std::max)(0.0f, rect.bottom - rect.top);
				const float radius = (std::max)(1.0f, (std::min)(width, height) * 0.5f);
				return D2D1::RoundedRect(rect, radius, radius);
				};
			auto* trackBrush = PrepareSharedBrush(context, SharedBrushSlot::Primary, trackColor, trackOpacity);
			auto* thumbBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, thumbColor, thumbOpacity);
			if (!trackBrush || !thumbBrush) {
				return;
			}
			context->FillRoundedRectangle(roundedRect(track), trackBrush);
			context->FillRoundedRectangle(roundedRect(thumb), thumbBrush);
		}

		inline void RenderStandardScrollbar(ID2D1DeviceContext* context, const ScrollbarState& state, const D2D1_COLOR_F& thumbColor, const D2D1_COLOR_F& trackColor, float visibility = 1.0f) {
			if (!context || visibility <= 0.001f || !state.Visible()) {
				return;
			}
			auto* thumbBrush = PrepareSharedBrush(context, SharedBrushSlot::Primary, thumbColor);
			auto* trackBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, trackColor);
			DrawRadixScrollbar(context, state, thumbBrush, trackBrush, visibility);
		}

		inline D2D1_RECT_F InflateRect(const D2D1_RECT_F& rect, float inset) {
			return D2D1::RectF(rect.left + inset, rect.top + inset, rect.right - inset, rect.bottom - inset);
		}

		inline float MeasureTextWidth(IDWriteFactory* factory, IDWriteTextFormat* format, std::wstring_view text) {
			if (!factory || !format || text.empty()) {
				return 0.0f;
			}
			ComPtr<IDWriteTextLayout> layout;
			if (FAILED(factory->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), format, 4096.0f, 4096.0f, &layout)) || !layout) {
				return 0.0f;
			}
			DWRITE_TEXT_METRICS metrics{};
			layout->GetMetrics(&metrics);
			return metrics.widthIncludingTrailingWhitespace;
		}

		inline ComPtr<IDWriteTextLayout> CreateTextLayout(IDWriteFactory* factory, IDWriteTextFormat* format, std::wstring_view text, float width, float height) {
			if (!factory || !format) {
				return nullptr;
			}
			ComPtr<IDWriteTextLayout> layout;
			if (FAILED(factory->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), format, (std::max)(width, 1.0f), (std::max)(height, 1.0f), &layout))) {
				return nullptr;
			}
			return layout;
		}

		inline TextStyle CaptureTextStyle(IDWriteTextFormat* format, ID2D1SolidColorBrush* brush) {
			TextStyle style;
			if (format) {
				UINT32 length = format->GetFontFamilyNameLength();
				style.fontFamily.resize(length + 1);
				if (length > 0) {
					format->GetFontFamilyName(style.fontFamily.data(), length + 1);
					style.fontFamily.resize(length);
				}
				else {
					style.fontFamily = L"Segoe UI";
				}
				style.fontSize = format->GetFontSize();
				style.weight = format->GetFontWeight();
				style.style = format->GetFontStyle();
				style.stretch = format->GetFontStretch();
				UINT32 localeLength = format->GetLocaleNameLength();
				style.locale.resize(localeLength + 1);
				if (localeLength > 0) {
					format->GetLocaleName(style.locale.data(), localeLength + 1);
					style.locale.resize(localeLength);
				}
				else {
					style.locale = L"en-us";
				}
			}
			if (brush) {
				style.color = brush->GetColor();
			}
			return style;
		}

		inline TextStyle CaptureTextStyle(IDWriteTextFormat* format, const D2D1_COLOR_F& color) {
			TextStyle style = CaptureTextStyle(format, static_cast<ID2D1SolidColorBrush*>(nullptr));
			style.color = color;
			return style;
		}

		inline ComPtr<IDWriteTextFormat> CreateTextFormat(IDWriteFactory* factory, const TextStyle& style) {
			if (!factory) {
				return nullptr;
			}
			ComPtr<IDWriteTextFormat> format;
			if (FAILED(factory->CreateTextFormat(style.fontFamily.c_str(), nullptr, style.weight, style.style, style.stretch, style.fontSize, style.locale.c_str(), &format))) {
				return nullptr;
			}
			switch (style.horizontalAlign) {
			case HorizontalAlign::Left:
				format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
				break;
			case HorizontalAlign::Right:
				format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
				break;
			default:
				format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
				break;
			}
			switch (style.verticalAlign) {
			case VerticalAlign::Top:
				format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
				break;
			case VerticalAlign::Bottom:
				format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_FAR);
				break;
			default:
				format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
				break;
			}
			return format;
		}

		inline void ApplyTextStyleToLayout(IDWriteTextLayout* layout, const TextStyle& style, const DWRITE_TEXT_RANGE& range) {
			if (!layout) {
				return;
			}
			layout->SetFontFamilyName(style.fontFamily.c_str(), range);
			layout->SetFontSize(style.fontSize, range);
			layout->SetFontWeight(style.weight, range);
			layout->SetFontStyle(style.style, range);
			layout->SetFontStretch(style.stretch, range);
			layout->SetUnderline(style.underline, range);
			layout->SetStrikethrough(style.strikethrough, range);
			if (range.startPosition == 0) {
				switch (style.horizontalAlign) {
				case HorizontalAlign::Left:
					layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
					break;
				case HorizontalAlign::Right:
					layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
					break;
				default:
					layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
					break;
				}
				switch (style.verticalAlign) {
				case VerticalAlign::Top:
					layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
					break;
				case VerticalAlign::Bottom:
					layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_FAR);
					break;
				default:
					layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
					break;
				}
			}
		}

		inline ComPtr<IDWriteTextLayout> CreateStyledTextLayout(
			IDWriteFactory* factory,
			IDWriteTextFormat* fallbackFormat,
			std::wstring_view text,
			float width,
			float height,
			const TextStyle* baseStyle,
			std::span<const StyledTextRange> ranges) {
			auto effectiveFormat = baseStyle ? CreateTextFormat(factory, *baseStyle) : nullptr;
			auto layout = CreateTextLayout(factory, effectiveFormat ? effectiveFormat.Get() : fallbackFormat, text, width, height);
			if (!layout) {
				return nullptr;
			}
			if (baseStyle) {
				ApplyTextStyleToLayout(layout.Get(), *baseStyle, DWRITE_TEXT_RANGE{ 0, static_cast<UINT32>(text.size()) });
			}
			for (const auto& range : ranges) {
				if (range.length == 0 || range.start >= text.size()) {
					continue;
				}
				const UINT32 start = static_cast<UINT32>(range.start);
				const UINT32 length = static_cast<UINT32>((std::min)(range.length, text.size() - range.start));
				ApplyTextStyleToLayout(layout.Get(), range.style, DWRITE_TEXT_RANGE{ start, length });
			}
			return layout;
		}

		inline DWRITE_TEXT_METRICS MeasureTextMetrics(
			IDWriteFactory* factory,
			IDWriteTextFormat* fallbackFormat,
			std::wstring_view text,
			const TextStyle* style = nullptr,
			DWRITE_WORD_WRAPPING wrapping = DWRITE_WORD_WRAPPING_NO_WRAP) {
			DWRITE_TEXT_METRICS metrics{};
			auto layout = CreateStyledTextLayout(factory, fallbackFormat, text, 4096.0f, 4096.0f, style);
			if (!layout) {
				return metrics;
			}
			layout->SetWordWrapping(wrapping);
			layout->GetMetrics(&metrics);
			return metrics;
		}

		inline ComPtr<ID2D1SolidColorBrush> CreateBrush(ID2D1DeviceContext* context, const D2D1_COLOR_F& color) {
			if (!context) {
				return nullptr;
			}
			ComPtr<ID2D1SolidColorBrush> brush;
			context->CreateSolidColorBrush(color, &brush);
			return brush;
		}

		inline void DrawStyledText(
			ID2D1DeviceContext* context,
			IDWriteFactory* factory,
			IDWriteTextFormat* fallbackFormat,
			ID2D1SolidColorBrush* fallbackBrush,
			std::wstring_view text,
			const D2D1_RECT_F& rect,
			const TextStyle* style = nullptr,
			std::span<const StyledTextRange> ranges = {},
			DWRITE_WORD_WRAPPING wrapping = DWRITE_WORD_WRAPPING_NO_WRAP) {
			if (!context || !fallbackFormat || !fallbackBrush || rect.right <= rect.left || rect.bottom <= rect.top) {
				return;
			}
			if (factory) {
				auto layout = CreateStyledTextLayout(factory, fallbackFormat, text, rect.right - rect.left, rect.bottom - rect.top, style, ranges);
				if (layout) {
					layout->SetWordWrapping(wrapping);
					ID2D1SolidColorBrush* drawBrush = fallbackBrush;
					if (style) {
						auto* overrideBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, style->color);
						drawBrush = overrideBrush ? overrideBrush : fallbackBrush;
					}
					context->DrawTextLayout(D2D1::Point2F(rect.left, rect.top), layout.Get(), drawBrush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
					return;
				}
			}
			context->DrawTextW(text.data(), static_cast<UINT32>(text.size()), fallbackFormat, rect, fallbackBrush);
		}

		inline DWRITE_TEXT_ALIGNMENT ToDWrite(HorizontalAlign align) {
			switch (align) {
			case HorizontalAlign::Left:
				return DWRITE_TEXT_ALIGNMENT_LEADING;
			case HorizontalAlign::Right:
				return DWRITE_TEXT_ALIGNMENT_TRAILING;
			default:
				return DWRITE_TEXT_ALIGNMENT_CENTER;
			}
		}

		inline DWRITE_PARAGRAPH_ALIGNMENT ToDWrite(VerticalAlign align) {
			switch (align) {
			case VerticalAlign::Top:
				return DWRITE_PARAGRAPH_ALIGNMENT_NEAR;
			case VerticalAlign::Bottom:
				return DWRITE_PARAGRAPH_ALIGNMENT_FAR;
			default:
				return DWRITE_PARAGRAPH_ALIGNMENT_CENTER;
			}
		}

		inline std::wstring GetClipboardText() {
			std::wstring text;
			if (!OpenClipboard(nullptr)) {
				return text;
			}
			HANDLE data = GetClipboardData(CF_UNICODETEXT);
			if (data) {
				const auto* buffer = static_cast<const wchar_t*>(GlobalLock(data));
				if (buffer) {
					text = buffer;
					GlobalUnlock(data);
				}
			}
			CloseClipboard();
			return text;
		}

		inline bool WriteClipboardText(std::wstring_view text) {
			if (!OpenClipboard(nullptr)) {
				return false;
			}
			EmptyClipboard();
			const SIZE_T bytes = (text.size() + 1) * sizeof(wchar_t);
			HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
			if (!memory) {
				CloseClipboard();
				return false;
			}
			auto* buffer = static_cast<wchar_t*>(GlobalLock(memory));
			if (!buffer) {
				GlobalFree(memory);
				CloseClipboard();
				return false;
			}
			memcpy(buffer, text.data(), text.size() * sizeof(wchar_t));
			buffer[text.size()] = L'\0';
			GlobalUnlock(memory);
			if (!SetClipboardData(CF_UNICODETEXT, memory)) {
				GlobalFree(memory);
				CloseClipboard();
				return false;
			}
			CloseClipboard();
			return true;
		}

		class TextBlock final : public UIComponent {
		public:
			TextBlock(std::wstring text, ComPtr<IDWriteFactory> dwriteFactory, ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& color, bool dynamicText = false)
				: text_(std::move(text), [this]() { MarkContentChanged(); }),
				dwriteFactory_(std::move(dwriteFactory)),
				format_(std::move(format)),
				textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), color), [this]() { MarkContentChanged(); })),
				styledRanges_(MakeStyledRangesProperty({}, [this]() { MarkContentChanged(); })),
				dynamicText_(dynamicText),
				text(text_),
				textStyle(textStyle_),
				styledRanges(styledRanges_) {
			}

			bool IsDynamic() const override {
				return dynamicText_;
			}

			void Render(ID2D1DeviceContext* context) override {
				if (!visible_ || !format_) {
					return;
				}
				auto* layout = layoutCache_.GetOrCreate(dwriteFactory_.Get(), format_.Get(), text_.Get(), bounds_.right - bounds_.left, bounds_.bottom - bounds_.top, &textStyle_.Get(), styledRanges_.Get());
				auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Primary, textStyle_->color);
				if (layout) {
					context->DrawTextLayout(D2D1::Point2F(bounds_.left, bounds_.top), layout, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
			}

			Property<std::wstring>& text;
			TextStyleProperty& textStyle;
			StyledRangesProperty& styledRanges;

		private:
			Property<std::wstring> text_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			TextStyleProperty textStyle_;
			StyledRangesProperty styledRanges_;
			bool dynamicText_ = false;
			mutable TextLayoutCache layoutCache_;
		};

		class ExpandableNote final : public UIComponent {
		public:
			ExpandableNote(std::wstring title, std::wstring body, ComPtr<IDWriteFactory> dwriteFactory, ComPtr<IDWriteTextFormat> titleFormat, ComPtr<IDWriteTextFormat> bodyFormat, const D2D1_COLOR_F& surfaceColor, const D2D1_COLOR_F& outlineColor, const D2D1_COLOR_F& textColor, const D2D1_COLOR_F& mutedColor)
				: title_(std::move(title), [this]() { MarkContentChanged(); }),
				body_(std::move(body), [this]() { MarkContentChanged(); }),
				dwriteFactory_(std::move(dwriteFactory)),
				titleFormat_(std::move(titleFormat)),
				bodyFormat_(std::move(bodyFormat)),
				surfaceColor_(MakeColorProperty(surfaceColor, [this]() { MarkContentChanged(); })),
				outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				textColor_(MakeColorProperty(textColor, [this]() { MarkContentChanged(); })),
				mutedColor_(MakeColorProperty(mutedColor, [this]() { MarkContentChanged(); })),
				titleStyle_(MakeTextStyleProperty(CaptureTextStyle(titleFormat_.Get(), textColor), [this]() { MarkContentChanged(); })),
				bodyStyle_(MakeTextStyleProperty(CaptureTextStyle(bodyFormat_.Get(), mutedColor), [this]() { MarkContentChanged(); })),
				expanded_(true, [this]() { MarkCacheDirty(); }),
				title(title_),
				body(body_),
				titleStyle(titleStyle_),
				bodyStyle(bodyStyle_),
				expanded(expanded_) {
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			CursorKind Cursor() const override { return CursorKind::Hand; }

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"expand", expanded_ ? 1.0f : 0.0f);
			}

			void Render(ID2D1DeviceContext* context) override {
				auto* surfaceBrush = PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_);
				auto* outlineBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.4f + 0.5f * FocusProgress());
				auto* textBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, titleStyle_->color);
				context->FillRoundedRectangle(D2D1::RoundedRect(bounds_, 12.0f, 12.0f), surfaceBrush);
				context->DrawRoundedRectangle(D2D1::RoundedRect(bounds_, 12.0f, 12.0f), outlineBrush, 1.0f + FocusProgress());
				const D2D1_RECT_F headerRect = D2D1::RectF(bounds_.left + 14.0f, bounds_.top + 8.0f, bounds_.right - 28.0f, bounds_.top + 30.0f);
				DrawStyledText(context, dwriteFactory_.Get(), titleFormat_.Get(), textBrush, title_.Get(), headerRect, &titleStyle_.Get());
				const float expand = AnimationSlotValue(L"expand", 0.0f);
				const float arrowCenterX = bounds_.right - 16.0f;
				const float arrowCenterY = bounds_.top + 18.0f;
				const float arrowLift = 3.0f * expand;
				context->DrawLine(D2D1::Point2F(arrowCenterX - 5.0f, arrowCenterY - 2.0f + arrowLift), D2D1::Point2F(arrowCenterX, arrowCenterY + 3.0f - arrowLift), outlineBrush, 1.5f);
				context->DrawLine(D2D1::Point2F(arrowCenterX, arrowCenterY + 3.0f - arrowLift), D2D1::Point2F(arrowCenterX + 5.0f, arrowCenterY - 2.0f + arrowLift), outlineBrush, 1.5f);
				if (expand <= 0.01f) {
					return;
				}
				const D2D1_RECT_F bodyRect = D2D1::RectF(bounds_.left + 14.0f, bounds_.top + 34.0f, bounds_.right - 14.0f, bounds_.bottom - 12.0f);
				const float visibleHeight = (bodyRect.bottom - bodyRect.top) * expand;
				const D2D1_RECT_F clip = D2D1::RectF(bodyRect.left, bodyRect.top, bodyRect.right, bodyRect.top + visibleHeight);
				context->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				TextStyle animatedBodyStyle = bodyStyle_;
				animatedBodyStyle.color.a *= expand;
				auto* mutedBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, bodyStyle_->color, expand);
				DrawStyledText(context, dwriteFactory_.Get(), bodyFormat_.Get(), mutedBrush, body_.Get(), bodyRect, &animatedBodyStyle, {}, DWRITE_WORD_WRAPPING_WRAP);
				context->PopAxisAlignedClip();
			}

			void OnPointerDown(D2D1_POINT_2F point) override { UIComponent::OnPointerDown(point); }

			void OnPointerUp(D2D1_POINT_2F point) override {
				const bool shouldToggle = pressed_ && PointInRect(bounds_, point);
				UIComponent::OnPointerUp(point);
				if (shouldToggle) {
					expanded_ = !expanded_;
					AnimateSlot(L"expand", expanded_ ? 1.0f : 0.0f, 0.18, 0.25, 0.25);
				}
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (key == VK_SPACE || key == VK_RETURN) {
					expanded_ = !expanded_;
					AnimateSlot(L"expand", expanded_ ? 1.0f : 0.0f, 0.18, 0.25, 0.25);
				}
			}

			Property<std::wstring>& title;
			Property<std::wstring>& body;
			TextStyleProperty& titleStyle;
			TextStyleProperty& bodyStyle;
			Property<bool>& expanded;

		private:
			Property<std::wstring> title_;
			Property<std::wstring> body_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> titleFormat_;
			ComPtr<IDWriteTextFormat> bodyFormat_;
			ColorProperty surfaceColor_;
			ColorProperty outlineColor_;
			ColorProperty textColor_;
			ColorProperty mutedColor_;
			TextStyleProperty titleStyle_;
			TextStyleProperty bodyStyle_;
			Property<bool> expanded_;
		};

		class ScrollBar final : public UIComponent {
		public:
			ScrollBar(ScrollOrientation orientation,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& outlineColor,
				float value,
				float pageSize,
				std::function<void(float)> onChanged)
				: orientation_(orientation), surfaceColor_(surfaceColor), accentColor_(accentColor), outlineColor_(outlineColor), value_(Clamp01(value), [this]() { MarkCacheDirty(); }), pageSize_(Clamp01(pageSize)), onChanged_(std::move(onChanged)) {
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			CursorKind Cursor() const override { return CursorKind::Arrow; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || valueAnimation_.IsAnimating(); }

			float Value() const {
				return value_;
			}

			void ApplyExternalValue(float value) {
				ApplyValue(value, false);
			}

			void SetPageSize(float pageSize) {
				pageSize_ = (std::max)(0.05f, (std::min)(1.0f, pageSize));
			}

			void SetVisibilityOpacity(float alpha) {
				visibilityOpacity_ = (std::clamp)(alpha, 0.0f, 1.0f);
			}

			void SetSuppressOutline(bool suppress) {
				suppressOutline_ = suppress;
			}

			void SetInset(float inset) { inset_ = inset; }

			void SetEdgePadding(float edgePadding) { edgePadding_ = edgePadding; }

			void SetExternalState(bool hovered, bool dragging) {
				useExternalState_ = true;
				externalHovered_ = hovered;
				externalDragging_ = dragging;
			}

			void OnAttachAnimations() override {
				if (animator_) {
					animator_->Attach(valueAnimation_, value_);
				}
			}

			void Render(ID2D1DeviceContext* context) override {
				if (visibilityOpacity_ < 0.01f) return;
				if (!suppressOutline_) {
					context->DrawRoundedRectangle(D2D1::RoundedRect(bounds_, 10.0f, 10.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, (0.5f + 0.5f * FocusProgress()) * visibilityOpacity_), focused_ ? 1.4f : 1.0f);
				}
				RenderStandardScrollbar(context, MakeScrollState(), accentColor_, outlineColor_, visibilityOpacity_);
			}

			void OnPointerDown(D2D1_POINT_2F point) override { UIComponent::OnPointerDown(point); UpdateValue(point); }
			void OnPointerMove(D2D1_POINT_2F point) override { if (pressed_) UpdateValue(point); }
			void OnPointerUp(D2D1_POINT_2F point) override { if (pressed_) UpdateValue(point); UIComponent::OnPointerUp(point); }
			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!PointInRect(bounds_, point)) {
					return false;
				}
				ApplyValue(value_ + (delta > 0 ? -0.05f : 0.05f));
				return true;
			}
			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (key == VK_LEFT || key == VK_UP) ApplyValue(value_ - 0.03f);
				if (key == VK_RIGHT || key == VK_DOWN) ApplyValue(value_ + 0.03f);
			}

		private:
			ScrollbarState MakeScrollState() const {
				ScrollbarState state{ orientation_ };
				state.viewport = bounds_;
				const float viewportExtent = orientation_ == ScrollOrientation::Horizontal ? (bounds_.right - bounds_.left) : (bounds_.bottom - bounds_.top);
				state.contentExtent = viewportExtent / (std::max)(pageSize_, 0.15f);
				state.offset = valueAnimation_.Value() * (std::max)(0.0f, state.contentExtent - viewportExtent);
				state.inset = inset_;
				state.edgePadding = edgePadding_;
				state.hovered = useExternalState_ ? externalHovered_ : (hovered_ || pressed_);
				state.dragging = useExternalState_ ? externalDragging_ : pressed_;
				return state;
			}

			void UpdateValue(D2D1_POINT_2F point) {
				if (orientation_ == ScrollOrientation::Horizontal) {
					float width = (std::max)(1.0f, bounds_.right - bounds_.left);
					ApplyValue((point.x - bounds_.left) / width);
					return;
				}
				float height = (std::max)(1.0f, bounds_.bottom - bounds_.top);
				ApplyValue((point.y - bounds_.top) / height);
			}

			void ApplyValue(float value, bool notify = true) {
				value_ = Clamp01(value);
				Animate(valueAnimation_, value_, 0.12);
				if (notify && onChanged_) onChanged_(value_);
			}

			ScrollOrientation orientation_ = ScrollOrientation::Horizontal;
			D2D1_COLOR_F surfaceColor_{};
			D2D1_COLOR_F accentColor_{};
			D2D1_COLOR_F outlineColor_{};
			Property<float> value_{};
			float pageSize_ = 0.2f;
			float visibilityOpacity_ = 1.0f;
			float inset_ = 2.0f;
			float edgePadding_ = 2.0f;
			bool suppressOutline_ = false;
			bool useExternalState_ = false;
			bool externalHovered_ = false;
			bool externalDragging_ = false;
			UIAnimation valueAnimation_{};
			std::function<void(float)> onChanged_;
		};

		class ScrollArea final : public UIComponent {
		public:
			ScrollArea(const D2D1_COLOR_F& fillColor, const D2D1_COLOR_F& outlineColor, const D2D1_COLOR_F& scrollThumbColor, const D2D1_COLOR_F& scrollTrackColor)
				: fillColor_(MakeColorProperty(fillColor, [this]() { MarkContentChanged(); })),
				outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				scrollThumbColor_(MakeColorProperty(scrollThumbColor, [this]() { MarkContentChanged(); })),
				scrollTrackColor_(MakeColorProperty(scrollTrackColor, [this]() { MarkContentChanged(); })),
				contentHeight_(0.0f, [this]() { MarkCacheDirty(); }),
				scrollOffset_(0.0f, [this]() { MarkCacheDirty(); }),
				embeddedBar_(ScrollOrientation::Vertical, fillColor, scrollThumbColor, scrollTrackColor, 0.0f, 0.5f, nullptr),
				contentHeight(contentHeight_),
				scrollOffset(scrollOffset_) {
				embeddedBar_.SetSuppressOutline(true);
			}

			bool IsDynamic() const override {
				return scrollBar_.dragging || ScrollBarOpacity() > 0.01f || ScrollRevealActive();
			}

			bool IsAnimating() const override {
				return UIComponent::IsAnimating() || embeddedBar_.IsAnimating();
			}

			bool WantsFrameTick() const override {
				return IsAnimating() || ScrollRevealActive() || ScrollBarOpacity() > 0.01f || scrollBar_.hovered || scrollBar_.dragging;
			}

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"scrollbarVisibility", 0.0f);
				embeddedBar_.AttachAnimationSystem(animator_);
			}

			void RefreshContentMetrics(float contentHeight) {
				const float previousContentHeight = contentHeight_;
				const bool hadOverflow = ActualNeedsVerticalScrollBar(previousContentHeight);
				contentHeight_ = (std::max)(contentHeight, 0.0f);
				const bool hasOverflow = ActualNeedsVerticalScrollBar(contentHeight_.Get());
				if (hadOverflow != hasOverflow) {
					hintedContentHeight_ = hasOverflow ? contentHeight_.Get() : previousContentHeight;
					TouchScrollReveal();
					UpdateScrollBarAnimation(ShouldRevealScrollBar());
				}
				UpdateScrollBarViewport();
				ApplyScrollOffset(scrollOffset_);
				MarkCacheDirty();
			}

			float ScrollOffset() const {
				return scrollOffset_;
			}

			void ApplyScrollOffset(float offset) {
				UpdateScrollBarViewport();
				scrollOffset_ = (std::clamp)(offset, 0.0f, MaxScrollOffset());
				scrollBar_.offset = scrollOffset_;
				MarkCacheDirty();
			}

			float MaxScrollOffset() const {
				UpdateScrollBarViewport();
				return (std::max)(0.0f, contentHeight_ - ContentViewportHeight());
			}

			bool NeedsVerticalScrollBar() const {
				return ActualNeedsVerticalScrollBar(contentHeight_);
			}

			D2D1_RECT_F ContentClipBounds() const {
				return LayoutBounds(ShouldReserveVerticalScrollBar());
			}

			bool ShouldReserveVerticalScrollBar() const {
				UpdateScrollBarViewport();
				return scrollBar_.Visible() || ScrollBarOpacity() > 0.01f;
			}

			D2D1_RECT_F LayoutBounds(bool reserveScrollbar) const {
				auto clip = BaseContentClipBounds();
				if (reserveScrollbar) {
					clip.right = (std::max)(clip.left + 1.0f, clip.right - kScrollbarGutter);
				}
				return clip;
			}

			bool HitScrollBar(D2D1_POINT_2F point) const {
				UpdateScrollBarViewport();
				return scrollBar_.HitTrack(point);
			}

			bool ContainsContent(D2D1_POINT_2F point) const {
				return PointInRect(ContentClipBounds(), point);
			}

			void Render(ID2D1DeviceContext* context) override {
				if (!visible_) {
					return;
				}
				UpdateScrollBarAnimation(ShouldRevealScrollBar());
				auto rounded = D2D1::RoundedRect(bounds_, kCardRadius, kCardRadius);
				context->FillRoundedRectangle(rounded, PrepareSharedBrush(context, SharedBrushSlot::Primary, fillColor_));
				context->DrawRoundedRectangle(rounded, PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_), 1.0f);

				if (scrollBar_.Visible() || ScrollBarOpacity() > 0.01f) {
					UpdateScrollBarViewport();
					const auto clip = BaseContentClipBounds();
					const float contentExtent = scrollBar_.contentExtent > 0.01f ? scrollBar_.contentExtent : 1.0f;
					const float viewH = clip.bottom - clip.top;
					const float pageSize = (std::clamp)(viewH / contentExtent, 0.05f, 1.0f);
					const float maxOff = (std::max)(contentExtent - viewH, 0.01f);
					const float normVal = (std::clamp)(scrollOffset_ / maxOff, 0.0f, 1.0f);
					embeddedBar_.bounds = D2D1::RectF(clip.right - kScrollbarGutter, clip.top, clip.right, clip.bottom);
					embeddedBar_.SetPageSize(pageSize);
					embeddedBar_.SetVisibilityOpacity(ScrollBarOpacity());
					embeddedBar_.SetExternalState(scrollBar_.hovered, scrollBar_.dragging);
					embeddedBar_.ApplyExternalValue(normVal);
					embeddedBar_.Render(context);
				}
			}

			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				AssignAndDirty(scrollBar_.hovered, scrollBar_.Visible() && HitScrollBar(point));
				if (scrollBar_.hovered) {
					TouchScrollReveal();
				}
				const_cast<ScrollArea*>(this)->UpdateScrollBarAnimation(ShouldRevealScrollBar());
				return HitScrollBar(point) ? CursorKind::Arrow : CursorKind::Arrow;
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				if (!hovered && !scrollBar_.dragging) {
					AssignAndDirty(scrollBar_.hovered, false);
					UpdateScrollBarAnimation(ShouldRevealScrollBar());
				}
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				if (!HitScrollBar(point)) {
					return;
				}
				UIComponent::OnPointerDown(point);
				scrollBar_.dragging = true;
				AssignAndDirty(scrollBar_.hovered, true);
				TouchScrollReveal();
				UpdateScrollBarAnimation(true);
				dragStartY_ = point.y;
				startScrollOffset_ = scrollOffset_;
				if (!scrollBar_.HitThumb(point)) {
					ApplyScrollOffset(ScrollbarOffsetForPointer(scrollBar_, point.y));
					startScrollOffset_ = scrollOffset_;
					dragStartY_ = point.y;
				}
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				AssignAndDirty(scrollBar_.hovered, scrollBar_.HitTrack(point));
				if (scrollBar_.hovered) {
					TouchScrollReveal();
				}
				UpdateScrollBarAnimation(ShouldRevealScrollBar());
				if (!scrollBar_.dragging) {
					return;
				}
				TouchScrollReveal();
				const auto track = scrollBar_.TrackBounds();
				const auto thumb = scrollBar_.ThumbBounds();
				const float travel = (std::max)(1.0f, (track.bottom - track.top) - (thumb.bottom - thumb.top));
				const float maxOffset = MaxScrollOffset();
				if (maxOffset <= 0.0f) {
					return;
				}
				const float ratio = (point.y - dragStartY_) / travel;
				ApplyScrollOffset(startScrollOffset_ + ratio * maxOffset);
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				if (scrollBar_.dragging) {
					OnPointerMove(point);
				}
				scrollBar_.dragging = false;
				AssignAndDirty(scrollBar_.hovered, scrollBar_.HitTrack(point));
				if (scrollBar_.hovered) {
					TouchScrollReveal();
				}
				UpdateScrollBarAnimation(ShouldRevealScrollBar());
				UIComponent::OnPointerUp(point);
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!NeedsVerticalScrollBar() || (!ContainsContent(point) && !HitScrollBar(point))) {
					return false;
				}
				const float previousOffset = scrollOffset_;
				ApplyScrollOffset(scrollOffset_ + (delta > 0 ? -36.0f : 36.0f));
				const bool changed = !NearlyEqual(previousOffset, scrollOffset_, 0.05f);
				if (changed) {
					TouchScrollReveal();
					UpdateScrollBarAnimation(true);
				}
				return changed;
			}

			Property<float>& contentHeight;
			Property<float>& scrollOffset;

		protected:
			HRESULT CreateHitGeometry(ID2D1Factory1* factory, ID2D1Geometry** geometry) const override {
				if (!factory || !geometry) {
					return E_INVALIDARG;
				}
				return factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(bounds_, kCardRadius, kCardRadius), reinterpret_cast<ID2D1RoundedRectangleGeometry**>(geometry));
			}

		private:
			float ScrollBarOpacity() const {
				return AnimationSlotValue(L"scrollbarVisibility", 0.0f);
			}

			bool ScrollRevealActive() const {
				return scrollRevealUntil_ > std::chrono::steady_clock::now();
			}

			bool OverflowHintActive() const {
				return hintedContentHeight_ > 0.0f && ScrollRevealActive();
			}

			bool ActualNeedsVerticalScrollBar(float contentHeight) const {
				return contentHeight > ContentViewportHeight() + 0.5f;
			}

			bool ShouldRevealScrollBar() const {
				UpdateScrollBarViewport();
				return scrollBar_.Visible() && (scrollBar_.dragging || scrollBar_.hovered || ScrollRevealActive());
			}

			void TouchScrollReveal() const {
				scrollRevealUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(650);
			}

			void UpdateScrollBarAnimation(bool visible) {
				if (visible == scrollBarVisibleTarget_) {
					return;
				}
				scrollBarVisibleTarget_ = visible;
				AnimateSlotLinear(L"scrollbarVisibility", visible ? 1.0f : 0.0f, 0.16);
			}

			void UpdateScrollBarViewport() const {
				scrollBar_.viewport = BaseContentClipBounds();
				scrollBar_.contentExtent = OverflowHintActive() ? (std::max)(contentHeight_.Get(), hintedContentHeight_) : contentHeight_.Get();
				scrollBar_.offset = scrollOffset_;
			}

			float ContentViewportHeight() const {
				UpdateScrollBarViewport();
				const auto clip = BaseContentClipBounds();
				return (std::max)(1.0f, clip.bottom - clip.top);
			}

			D2D1_RECT_F BaseContentClipBounds() const {
				return D2D1::RectF(bounds_.left + 2.0f, bounds_.top + 2.0f, bounds_.right - 2.0f, bounds_.bottom - 2.0f);
			}

			ColorProperty fillColor_;
			ColorProperty outlineColor_;
			ColorProperty scrollThumbColor_;
			ColorProperty scrollTrackColor_;
			Property<float> contentHeight_;
			Property<float> scrollOffset_;
			float dragStartY_ = 0.0f;
			float startScrollOffset_ = 0.0f;
			bool scrollBarVisibleTarget_ = false;
			float hintedContentHeight_ = 0.0f;
			mutable std::chrono::steady_clock::time_point scrollRevealUntil_{};
			mutable ScrollbarState scrollBar_{ ScrollOrientation::Vertical };
			ScrollBar embeddedBar_;
			static constexpr float kScrollbarGutter = 18.0f;
		};

		class Button final : public UIComponent {
		public:
			Button(std::wstring text,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& primaryFillColor,
				const D2D1_COLOR_F& secondaryFillColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				std::function<void()> onClick,
				bool primary)
				: text_(std::move(text), [this]() { MarkContentChanged(); }),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  primaryFillColor_(MakeColorProperty(primaryFillColor, [this]() { MarkContentChanged(); })),
				  secondaryFillColor_(MakeColorProperty(secondaryFillColor, [this]() { MarkContentChanged(); })),
				  outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  horizontalAlign_(HorizontalAlign::Center, [this]() { MarkContentChanged(); }),
				  verticalAlign_(VerticalAlign::Center, [this]() { MarkContentChanged(); }),
				  textPaddingX_(14.0f, [this]() { MarkContentChanged(); }),
				  textPaddingY_(6.0f, [this]() { MarkContentChanged(); }),
				  onClick_(std::move(onClick)),
				  primary_(primary),
				  text(text_),
				  textStyle(textStyle_),
				  horizontalAlign(horizontalAlign_),
				  verticalAlign(verticalAlign_),
				  textPaddingX(textPaddingX_),
				  textPaddingY(textPaddingY_) {
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			CursorKind Cursor() const override { return CursorKind::Hand; }

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"scrollbarVisibility", 0.0f);
			}

			void Render(ID2D1DeviceContext* context) override {
				auto rounded = D2D1::RoundedRect(bounds_, 12.0f, 12.0f);
				auto* fill = PrepareSharedBrush(context, SharedBrushSlot::Primary, primary_ ? primaryFillColor_ : secondaryFillColor_, 1.0f - 0.18f * HoverProgress() - 0.12f * PressProgress());
				const float hover = HoverProgress();
				const float press = PressProgress();
				context->FillRoundedRectangle(rounded, fill);
				auto* outlineBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.55f + 0.45f * FocusProgress());
				context->DrawRoundedRectangle(rounded, outlineBrush, 1.0f + FocusProgress());
				const D2D1_RECT_F textRect = D2D1::RectF(bounds_.left + textPaddingX_, bounds_.top + textPaddingY_, bounds_.right - textPaddingX_, bounds_.bottom - textPaddingY_);
				TextStyle effectiveStyle = textStyle_;
				effectiveStyle.horizontalAlign = horizontalAlign_;
				effectiveStyle.verticalAlign = verticalAlign_;
				effectiveStyle.color = ApplyBrushOpacity(textStyle_->color, enabled_ ? 1.0f : 0.5f);
				auto* layout = layoutCache_.GetOrCreate(dwriteFactory_.Get(), format_.Get(), text_.Get(), textRect.right - textRect.left, textRect.bottom - textRect.top, &effectiveStyle);
				auto* styledBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, effectiveStyle.color);
				if (layout) {
					context->DrawTextLayout(D2D1::Point2F(textRect.left, textRect.top), layout, styledBrush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
			}

			Property<std::wstring>& text;
			TextStyleProperty& textStyle;
			Property<HorizontalAlign>& horizontalAlign;
			Property<VerticalAlign>& verticalAlign;
			Property<float>& textPaddingX;
			Property<float>& textPaddingY;

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				bool shouldFire = pressed_ && PointInRect(bounds_, point);
				UIComponent::OnPointerUp(point);
				if (shouldFire && onClick_) {
					onClick_();
				}
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if ((key == VK_SPACE || key == VK_RETURN) && onClick_) {
					onClick_();
				}
			}

		private:
			Property<std::wstring> text_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty primaryFillColor_;
			ColorProperty secondaryFillColor_;
			ColorProperty outlineColor_;
			TextStyleProperty textStyle_;
			std::function<void()> onClick_;
			bool primary_ = false;
			Property<HorizontalAlign> horizontalAlign_;
			Property<VerticalAlign> verticalAlign_;
			Property<float> textPaddingX_;
			Property<float> textPaddingY_;
			mutable TextLayoutCache layoutCache_;
		};

		class ImageFrame final : public UIComponent {
		public:
			ImageFrame(const D2D1_COLOR_F& outlineColor, const D2D1_COLOR_F& accentColor, const D2D1_COLOR_F& mutedColor)
				: outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				  accentColor_(MakeColorProperty(accentColor, [this]() { MarkContentChanged(); })),
				  mutedColor_(MakeColorProperty(mutedColor, [this]() { MarkContentChanged(); })),
				  scrollX_(0.0f, [this]() { MarkCacheDirty(); }),
				  scrollY_(0.0f, [this]() { MarkCacheDirty(); }),
				  hScrollBar_(ScrollOrientation::Horizontal, mutedColor, accentColor, outlineColor, 0.0f, 1.0f / 1.65f, nullptr),
				  vScrollBar_(ScrollOrientation::Vertical, mutedColor, accentColor, outlineColor, 0.0f, 1.0f / 1.75f, nullptr),
				  scrollX(scrollX_),
				  scrollY(scrollY_) {
				hScrollBar_.SetSuppressOutline(true);
				vScrollBar_.SetSuppressOutline(true);
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			CursorKind Cursor() const override { return CursorKind::Arrow; }
			bool IsAnimating() const override {
				return UIComponent::IsAnimating() || hScrollBar_.IsAnimating() || vScrollBar_.IsAnimating();
			}
			bool WantsFrameTick() const override {
				return IsAnimating()
					|| HorizontalScrollRevealActive() || VerticalScrollRevealActive()
					|| HorizontalScrollNeedsFadeOut() || VerticalScrollNeedsFadeOut();
			}

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"horizontalScrollbarVisibility", 0.0f);
				RegisterAnimationSlot(L"verticalScrollbarVisibility", 0.0f);
				hScrollBar_.AttachAnimationSystem(animator_);
				vScrollBar_.AttachAnimationSystem(animator_);
			}

			void ApplyScrollOffset(float x, float y) {
				scrollX_ = Clamp01(x);
				scrollY_ = Clamp01(y);
				MarkCacheDirty();
			}

			void Render(ID2D1DeviceContext* context) override {
				const auto metrics = ComputeMetrics();
				UpdateScrollBarAnimations(metrics);
				auto rounded = D2D1::RoundedRect(bounds_, 14.0f, 14.0f);
				context->FillRoundedRectangle(rounded, PrepareSharedBrush(context, SharedBrushSlot::Primary, mutedColor_));
				const float offsetX = (metrics.contentWidth - metrics.viewportWidth) * scrollX_;
				const float offsetY = (metrics.contentHeight - metrics.viewportHeight) * scrollY_;
				context->PushAxisAlignedClip(metrics.viewport, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				for (int row = 0; row < 5; ++row) {
					for (int col = 0; col < 8; ++col) {
						const float tileW = metrics.contentWidth / 8.0f;
						const float tileH = metrics.contentHeight / 5.0f;
						const float left = metrics.viewport.left + tileW * col - offsetX;
						const float top = metrics.viewport.top + tileH * row - offsetY;
						const float alpha = ((row + col) % 2 == 0) ? 0.18f : 0.08f;
						context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left, top, left + tileW - 8.0f, top + tileH - 8.0f), 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, alpha));
					}
				}
				auto* accentBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, 0.78f);
				context->DrawLine(D2D1::Point2F(metrics.viewport.left + 16.0f - offsetX, metrics.viewport.top + metrics.contentHeight * 0.72f - offsetY), D2D1::Point2F(metrics.viewport.left + metrics.contentWidth * 0.45f - offsetX, metrics.viewport.top + metrics.contentHeight * 0.34f - offsetY), accentBrush, 2.0f);
				context->DrawLine(D2D1::Point2F(metrics.viewport.left + metrics.contentWidth * 0.45f - offsetX, metrics.viewport.top + metrics.contentHeight * 0.34f - offsetY), D2D1::Point2F(metrics.viewport.left + metrics.contentWidth - 16.0f - offsetX, metrics.viewport.top + metrics.contentHeight * 0.64f - offsetY), accentBrush, 2.0f);
				context->PopAxisAlignedClip();

				const D2D1_RECT_F baseViewport = InflateRect(bounds_, 12.0f);
				if (metrics.renderHorizontal) {
					hScrollBar_.bounds = D2D1::RectF(baseViewport.left, baseViewport.bottom - kScrollGutter, baseViewport.right, baseViewport.bottom);
					hScrollBar_.SetPageSize(1.0f / 1.65f);
					hScrollBar_.SetVisibilityOpacity(metrics.horizontalOpacity);
					hScrollBar_.SetExternalState(horizontalScrollHovered_ || dragMode_ == DragMode::Horizontal, dragMode_ == DragMode::Horizontal);
					hScrollBar_.ApplyExternalValue(scrollX_);
					hScrollBar_.Render(context);
				}
				if (metrics.renderVertical) {
					vScrollBar_.bounds = D2D1::RectF(baseViewport.right - kScrollGutter, baseViewport.top, baseViewport.right, baseViewport.bottom);
					vScrollBar_.SetPageSize(1.0f / 1.75f);
					vScrollBar_.SetVisibilityOpacity(metrics.verticalOpacity);
					vScrollBar_.SetExternalState(verticalScrollHovered_ || dragMode_ == DragMode::Vertical, dragMode_ == DragMode::Vertical);
					vScrollBar_.ApplyExternalValue(scrollY_);
					vScrollBar_.Render(context);
				}
				context->DrawRoundedRectangle(rounded, PrepareSharedBrush(context, SharedBrushSlot::Tertiary, outlineColor_, 0.55f), 1.0f);
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
				const auto metrics = ComputeMetrics();
				dragMode_ = DragMode::None;
				if (metrics.showHorizontal && metrics.horizontalScroll.HitThumb(point)) {
					dragMode_ = DragMode::Horizontal;
					TouchHorizontalScrollReveal();
				}
				else if (metrics.showVertical && metrics.verticalScroll.HitThumb(point)) {
					dragMode_ = DragMode::Vertical;
					TouchVerticalScrollReveal();
				}
				if (dragMode_ != DragMode::None) {
					dragOrigin_ = point;
					originScrollX_ = scrollX_;
					originScrollY_ = scrollY_;
				}
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				if (!pressed_ || dragMode_ == DragMode::None) {
					return;
				}
				const auto metrics = ComputeMetrics();
				if (dragMode_ == DragMode::Horizontal) {
					TouchHorizontalScrollReveal();
					const auto track = metrics.horizontalScroll.TrackBounds();
					const auto thumb = metrics.horizontalScroll.ThumbBounds();
					const float trackWidth = (std::max)(1.0f, (track.right - track.left) - (thumb.right - thumb.left));
					ApplyScrollOffset(Clamp01(originScrollX_ + (point.x - dragOrigin_.x) / trackWidth), scrollY_);
					return;
				}
				TouchVerticalScrollReveal();
				const auto track = metrics.verticalScroll.TrackBounds();
				const auto thumb = metrics.verticalScroll.ThumbBounds();
				const float trackHeight = (std::max)(1.0f, (track.bottom - track.top) - (thumb.bottom - thumb.top));
				ApplyScrollOffset(scrollX_, Clamp01(originScrollY_ + (point.y - dragOrigin_.y) / trackHeight));
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				dragMode_ = DragMode::None;
				UIComponent::OnPointerUp(point);
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				if (!hovered && dragMode_ == DragMode::None) {
					AssignAndDirty(horizontalScrollHovered_, false);
					AssignAndDirty(verticalScrollHovered_, false);
				}
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!PointInRect(bounds_, point)) {
					return false;
				}
				const float previous = scrollY_;
				ApplyScrollOffset(scrollX_, Clamp01(scrollY_ + (delta > 0 ? -0.05f : 0.05f)));
				const bool changed = !NearlyEqual(previous, scrollY_, 0.0001f);
				if (changed) {
					TouchVerticalScrollReveal();
				}
				return changed;
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (key == VK_LEFT) ApplyScrollOffset(Clamp01(scrollX_ - 0.04f), scrollY_);
				if (key == VK_RIGHT) ApplyScrollOffset(Clamp01(scrollX_ + 0.04f), scrollY_);
				if (key == VK_UP) ApplyScrollOffset(scrollX_, Clamp01(scrollY_ - 0.04f));
				if (key == VK_DOWN) ApplyScrollOffset(scrollX_, Clamp01(scrollY_ + 0.04f));
			}

			Property<float>& scrollX;
			Property<float>& scrollY;

		private:
			struct Metrics {
				D2D1_RECT_F viewport{ D2D1::RectF() };
				float viewportWidth = 0.0f;
				float viewportHeight = 0.0f;
				float contentWidth = 0.0f;
				float contentHeight = 0.0f;
				bool showHorizontal = false;
				bool showVertical = false;
				bool renderHorizontal = false;
				bool renderVertical = false;
				float horizontalOpacity = 0.0f;
				float verticalOpacity = 0.0f;
				ScrollbarState horizontalScroll{ ScrollOrientation::Horizontal };
				ScrollbarState verticalScroll{ ScrollOrientation::Vertical };
			};

			enum class DragMode {
				None,
				Horizontal,
				Vertical,
			};

			Metrics ComputeMetrics() const {
				Metrics metrics;
				const D2D1_RECT_F baseViewport = InflateRect(bounds_, 12.0f);
				metrics.viewport = baseViewport;
				const float rawWidth = (std::max)(1.0f, baseViewport.right - baseViewport.left);
				const float rawHeight = (std::max)(1.0f, baseViewport.bottom - baseViewport.top);
				metrics.contentWidth = rawWidth * 1.65f;
				metrics.contentHeight = rawHeight * 1.75f;
				metrics.showHorizontal = metrics.contentWidth > rawWidth + 1.0f;
				metrics.showVertical = metrics.contentHeight > rawHeight + 1.0f;
				metrics.horizontalOpacity = HorizontalScrollOpacity();
				metrics.verticalOpacity = VerticalScrollOpacity();
				metrics.renderHorizontal = metrics.showHorizontal || metrics.horizontalOpacity > 0.01f;
				metrics.renderVertical = metrics.showVertical || metrics.verticalOpacity > 0.01f;
				if (metrics.renderVertical) {
					metrics.viewport.right -= kScrollGutter;
				}
				if (metrics.renderHorizontal) {
					metrics.viewport.bottom -= kScrollGutter;
				}
				metrics.viewportWidth = (std::max)(1.0f, metrics.viewport.right - metrics.viewport.left);
				metrics.viewportHeight = (std::max)(1.0f, metrics.viewport.bottom - metrics.viewport.top);
				if (metrics.renderHorizontal) {
					metrics.horizontalScroll.viewport = baseViewport;
					metrics.horizontalScroll.contentExtent = metrics.contentWidth;
					metrics.horizontalScroll.offset = scrollX_ * (std::max)(0.0f, metrics.contentWidth - metrics.viewportWidth);
					metrics.horizontalScroll.hovered = horizontalScrollHovered_ || dragMode_ == DragMode::Horizontal;
					metrics.horizontalScroll.dragging = dragMode_ == DragMode::Horizontal;
				}
				if (metrics.renderVertical) {
					metrics.verticalScroll.viewport = baseViewport;
					metrics.verticalScroll.contentExtent = metrics.contentHeight;
					metrics.verticalScroll.offset = scrollY_ * (std::max)(0.0f, metrics.contentHeight - metrics.viewportHeight);
					metrics.verticalScroll.hovered = verticalScrollHovered_ || dragMode_ == DragMode::Vertical;
					metrics.verticalScroll.dragging = dragMode_ == DragMode::Vertical;
				}
				return metrics;
			}

			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				const auto metrics = ComputeMetrics();
				AssignAndDirty(horizontalScrollHovered_, metrics.showHorizontal && metrics.horizontalScroll.HitTrack(point));
				AssignAndDirty(verticalScrollHovered_, metrics.showVertical && metrics.verticalScroll.HitTrack(point));
				if (horizontalScrollHovered_) {
					TouchHorizontalScrollReveal();
				}
				if (verticalScrollHovered_) {
					TouchVerticalScrollReveal();
				}
				if (horizontalScrollHovered_ || verticalScrollHovered_) {
					return CursorKind::Arrow;
				}
				return CursorKind::Arrow;
			}

			float HorizontalScrollOpacity() const {
				return AnimationSlotValue(L"horizontalScrollbarVisibility", 0.0f);
			}

			float VerticalScrollOpacity() const {
				return AnimationSlotValue(L"verticalScrollbarVisibility", 0.0f);
			}

			bool HorizontalScrollRevealActive() const {
				return horizontalScrollRevealUntil_ > std::chrono::steady_clock::now();
			}

			bool VerticalScrollRevealActive() const {
				return verticalScrollRevealUntil_ > std::chrono::steady_clock::now();
			}

			bool HorizontalScrollNeedsFadeOut() const {
				return HorizontalScrollOpacity() > 0.01f && !horizontalScrollHovered_
					&& !HorizontalScrollRevealActive() && dragMode_ != DragMode::Horizontal;
			}

			bool VerticalScrollNeedsFadeOut() const {
				return VerticalScrollOpacity() > 0.01f && !verticalScrollHovered_
					&& !VerticalScrollRevealActive() && dragMode_ != DragMode::Vertical;
			}

			void TouchHorizontalScrollReveal() const {
				horizontalScrollRevealUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(650);
			}

			void TouchVerticalScrollReveal() const {
				verticalScrollRevealUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(650);
			}

			void UpdateScrollBarAnimations(const Metrics& metrics) {
				const bool horizontalVisible = metrics.showHorizontal && (horizontalScrollHovered_ || dragMode_ == DragMode::Horizontal || HorizontalScrollRevealActive() || hovered_);
				const bool verticalVisible = metrics.showVertical && (verticalScrollHovered_ || dragMode_ == DragMode::Vertical || VerticalScrollRevealActive() || hovered_);
				if (horizontalVisible != horizontalScrollBarVisibleTarget_) {
					horizontalScrollBarVisibleTarget_ = horizontalVisible;
					AnimateSlotLinear(L"horizontalScrollbarVisibility", horizontalVisible ? 1.0f : 0.0f, 0.16);
				}
				if (verticalVisible != verticalScrollBarVisibleTarget_) {
					verticalScrollBarVisibleTarget_ = verticalVisible;
					AnimateSlotLinear(L"verticalScrollbarVisibility", verticalVisible ? 1.0f : 0.0f, 0.16);
				}
			}

			ColorProperty outlineColor_;
			ColorProperty accentColor_;
			ColorProperty mutedColor_;
			Property<float> scrollX_;
			Property<float> scrollY_;
			ScrollBar hScrollBar_;
			ScrollBar vScrollBar_;
			mutable bool horizontalScrollHovered_ = false;
			mutable bool verticalScrollHovered_ = false;
			bool horizontalScrollBarVisibleTarget_ = false;
			bool verticalScrollBarVisibleTarget_ = false;
			mutable std::chrono::steady_clock::time_point horizontalScrollRevealUntil_{};
			mutable std::chrono::steady_clock::time_point verticalScrollRevealUntil_{};
			DragMode dragMode_ = DragMode::None;
			D2D1_POINT_2F dragOrigin_{ 0.0f, 0.0f };
			float originScrollX_ = 0.0f;
			float originScrollY_ = 0.0f;
			static constexpr float kScrollGutter = 18.0f;
		};

		class ImageButton final : public UIComponent {
		public:
			ImageButton(std::wstring text,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				std::function<void()> onClick)
				: text_(std::move(text), [this]() { MarkContentChanged(); }),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  surfaceColor_(MakeColorProperty(surfaceColor, [this]() { MarkContentChanged(); })),
				  accentColor_(MakeColorProperty(accentColor, [this]() { MarkContentChanged(); })),
				  outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  horizontalAlign_(HorizontalAlign::Left, [this]() { MarkContentChanged(); }),
				  verticalAlign_(VerticalAlign::Center, [this]() { MarkContentChanged(); }),
				  onClick_(std::move(onClick)),
				  text(text_),
				  textStyle(textStyle_),
				  horizontalAlign(horizontalAlign_),
				  verticalAlign(verticalAlign_) {
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			CursorKind Cursor() const override { return CursorKind::Hand; }

			void Render(ID2D1DeviceContext* context) override {
				auto rounded = D2D1::RoundedRect(bounds_, 12.0f, 12.0f);
				context->FillRoundedRectangle(rounded, PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_, 1.0f - 0.12f * HoverProgress() - 0.08f * PressProgress()));
				context->DrawRoundedRectangle(rounded, PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.55f + 0.45f * FocusProgress()), 1.0f + FocusProgress());
				const D2D1_RECT_F imageRect = D2D1::RectF(bounds_.left + 12.0f, bounds_.top + 8.0f, bounds_.left + 48.0f, bounds_.bottom - 8.0f);
				context->FillRoundedRectangle(D2D1::RoundedRect(imageRect, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, accentColor_, 0.25f));
				auto* accentBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, accentColor_, 0.85f);
				context->DrawLine(D2D1::Point2F(imageRect.left + 8.0f, imageRect.bottom - 10.0f), D2D1::Point2F(imageRect.left + 18.0f, imageRect.top + 16.0f), accentBrush, 2.0f);
				context->DrawLine(D2D1::Point2F(imageRect.left + 18.0f, imageRect.top + 16.0f), D2D1::Point2F(imageRect.right - 8.0f, imageRect.bottom - 12.0f), accentBrush, 2.0f);
				context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(imageRect.right - 12.0f, imageRect.top + 12.0f), 4.0f, 4.0f), accentBrush);
				const D2D1_RECT_F textRect = D2D1::RectF(imageRect.right + 12.0f, bounds_.top + 6.0f, bounds_.right - 12.0f, bounds_.bottom - 6.0f);
				TextStyle effectiveStyle = textStyle_;
				effectiveStyle.horizontalAlign = horizontalAlign_;
				effectiveStyle.verticalAlign = verticalAlign_;
				effectiveStyle.color = textStyle_->color;
				auto* layout = layoutCache_.GetOrCreate(dwriteFactory_.Get(), format_.Get(), text_.Get(), textRect.right - textRect.left, textRect.bottom - textRect.top, &effectiveStyle);
				auto* styledBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, effectiveStyle.color);
				if (layout) {
					context->DrawTextLayout(D2D1::Point2F(textRect.left, textRect.top), layout, styledBrush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
			}

			void OnPointerDown(D2D1_POINT_2F point) override { UIComponent::OnPointerDown(point); }
			void OnPointerUp(D2D1_POINT_2F point) override {
				bool shouldFire = pressed_ && PointInRect(bounds_, point);
				UIComponent::OnPointerUp(point);
				if (shouldFire && onClick_) {
					onClick_();
				}
			}
			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if ((key == VK_SPACE || key == VK_RETURN) && onClick_) {
					onClick_();
				}
			}

			Property<std::wstring>& text;
			TextStyleProperty& textStyle;
			Property<HorizontalAlign>& horizontalAlign;
			Property<VerticalAlign>& verticalAlign;

		private:
			Property<std::wstring> text_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty surfaceColor_;
			ColorProperty accentColor_;
			ColorProperty outlineColor_;
			TextStyleProperty textStyle_;
			std::function<void()> onClick_;
			Property<HorizontalAlign> horizontalAlign_;
			Property<VerticalAlign> verticalAlign_;
			mutable TextLayoutCache layoutCache_;
		};

		class Checkbox final : public UIComponent {
		public:
			Checkbox(std::wstring text,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& outlineColor,
				bool initialValue,
				std::function<void(bool)> onChanged)
				: text_(std::move(text), [this]() { MarkContentChanged(); }),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  surfaceColor_(MakeColorProperty(surfaceColor, [this]() { MarkContentChanged(); })),
				  accentColor_(MakeColorProperty(accentColor, [this]() { MarkContentChanged(); })),
				  outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				  checked_(initialValue, [this]() { MarkCacheDirty(); }),
				  onChanged_(std::move(onChanged)),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  text(text_),
				  checked(checked_),
				  textStyle(textStyle_) {
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || checkAnimation_.IsAnimating(); }

			void OnAttachAnimations() override {
				if (animator_) {
					animator_->Attach(checkAnimation_, checked_ ? 1.0f : 0.0f);
				}
			}

			void Render(ID2D1DeviceContext* context) override {
				D2D1_RECT_F box = D2D1::RectF(bounds_.left, bounds_.top + 7.0f, bounds_.left + 22.0f, bounds_.top + 29.0f);
				TextStyle effectiveStyle = textStyle_.Get();
				effectiveStyle.verticalAlign = VerticalAlign::Center;
				context->FillRoundedRectangle(D2D1::RoundedRect(box, 6.0f, 6.0f), PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				context->DrawRoundedRectangle(D2D1::RoundedRect(box, 6.0f, 6.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.55f + 0.45f * FocusProgress()), 1.0f + FocusProgress());
				const float check = checkAnimation_.Value();
				if (check > 0.01f) {
					context->FillRoundedRectangle(D2D1::RoundedRect(InflateRect(box, 3.0f), 4.0f, 4.0f), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, accentColor_, 0.45f + 0.35f * check + 0.2f * HoverProgress()));
				}
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, effectiveStyle.color), text_.Get(), D2D1::RectF(box.right + 12.0f, bounds_.top, bounds_.right, bounds_.bottom), &effectiveStyle);
			}

			void OnPointerDown(D2D1_POINT_2F point) override { UIComponent::OnPointerDown(point); }
			void OnPointerUp(D2D1_POINT_2F point) override {
				if (pressed_ && PointInRect(bounds_, point)) {
					checked_ = !checked_;
					Animate(checkAnimation_, checked_ ? 1.0f : 0.0f, 0.14);
					if (onChanged_) {
						onChanged_(checked_);
					}
				}
				UIComponent::OnPointerUp(point);
			}
			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (key == VK_SPACE) {
					checked_ = !checked_;
					Animate(checkAnimation_, checked_ ? 1.0f : 0.0f, 0.14);
					if (onChanged_) {
						onChanged_(checked_);
					}
				}
			}

			Property<std::wstring>& text;
			Property<bool>& checked;
			TextStyleProperty& textStyle;

		private:
			Property<std::wstring> text_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty surfaceColor_;
			ColorProperty accentColor_;
			ColorProperty outlineColor_;
			TextStyleProperty textStyle_;
			Property<bool> checked_;
			UIAnimation checkAnimation_{};
			std::function<void(bool)> onChanged_;
		};

		class RadioButton final : public UIComponent {
		public:
			RadioButton(std::wstring text,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& outlineColor,
				std::shared_ptr<Property<int>> selectedValue,
				int ownValue,
				std::function<void(int)> onChanged)
				: text_(std::move(text), [this]() { MarkContentChanged(); }),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  surfaceColor_(MakeColorProperty(surfaceColor, [this]() { MarkContentChanged(); })),
				  accentColor_(MakeColorProperty(accentColor, [this]() { MarkContentChanged(); })),
				  outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				  selectedValue_(std::move(selectedValue)),
				  ownValue_(ownValue),
				  onChanged_(std::move(onChanged)),
				  selected_(selectedValue_ && selectedValue_->Get() == ownValue_, [this]() { MarkCacheDirty(); }),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  text(text_),
				  selected(selected_),
				  textStyle(textStyle_) {
				if (selectedValue_) {
						selectedValue_->AddOnDirty([this]() { SyncSelectionState(); });
				}
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || selectionAnimation_.IsAnimating(); }

			void OnAttachAnimations() override {
				if (animator_) {
					animator_->Attach(selectionAnimation_, selected_ ? 1.0f : 0.0f);
				}
			}

			void Render(ID2D1DeviceContext* context) override {
				const float cx = bounds_.left + 11.0f;
				const float cy = bounds_.top + 18.0f;
				TextStyle effectiveStyle = textStyle_.Get();
				effectiveStyle.verticalAlign = VerticalAlign::Center;
				context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 10.0f, 10.0f), PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 10.0f, 10.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.55f + 0.45f * FocusProgress()), 1.0f + FocusProgress());
				const float selected = selectionAnimation_.Value();
				if (selected > 0.01f) {
					context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 3.0f + selected * 2.0f, 3.0f + selected * 2.0f), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, accentColor_, 0.5f + 0.3f * selected + 0.2f * HoverProgress()));
				}
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, effectiveStyle.color), text_.Get(), D2D1::RectF(bounds_.left + 30.0f, bounds_.top, bounds_.right, bounds_.bottom), &effectiveStyle);
			}

			void OnPointerDown(D2D1_POINT_2F point) override { UIComponent::OnPointerDown(point); }
			void OnPointerUp(D2D1_POINT_2F point) override {
				if (pressed_ && PointInRect(bounds_, point)) {
					ActivateSelection();
				}
				UIComponent::OnPointerUp(point);
			}
			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (key == VK_SPACE || key == VK_RETURN) {
					ActivateSelection();
				}
			}

			Property<std::wstring>& text;
			Property<bool>& selected;
			TextStyleProperty& textStyle;

		private:
			void SyncSelectionState() {
				const bool isSelected = selectedValue_ && selectedValue_->Get() == ownValue_;
				if (selected_ != isSelected) {
					selected_ = isSelected;
					Animate(selectionAnimation_, isSelected ? 1.0f : 0.0f, 0.14);
					return;
				}
				MarkCacheDirty();
			}

			void ActivateSelection() {
				const bool wasSelected = selectedValue_ && selectedValue_->Get() == ownValue_;
				if (selectedValue_) {
					(*selectedValue_) = ownValue_;
					if (wasSelected) {
						selectedValue_->Touch();
					}
				}
				if (onChanged_) {
					onChanged_(ownValue_);
				}
			}

			Property<std::wstring> text_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty surfaceColor_;
			ColorProperty accentColor_;
			ColorProperty outlineColor_;
			TextStyleProperty textStyle_;
			std::shared_ptr<Property<int>> selectedValue_;
			int ownValue_ = 0;
			Property<bool> selected_;
			UIAnimation selectionAnimation_{};
			std::function<void(int)> onChanged_;
		};

		class Slider final : public UIComponent {
		public:
			Slider(std::wstring label,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& outlineColor,
				float initialValue,
				std::function<void(float)> onChanged)
				: label_(std::move(label), [this]() { MarkContentChanged(); }),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  surfaceColor_(MakeColorProperty(surfaceColor, [this]() { MarkContentChanged(); })),
				  accentColor_(MakeColorProperty(accentColor, [this]() { MarkContentChanged(); })),
				  outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				  value_(Clamp01(initialValue), [this]() { MarkCacheDirty(); }),
				  onChanged_(std::move(onChanged)),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  label(label_),
				  value(value_),
				  textStyle(textStyle_) {
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || valueAnimation_.IsAnimating(); }

			void OnAttachAnimations() override {
				if (animator_) {
					animator_->Attach(valueAnimation_, value_);
				}
			}

			void Render(ID2D1DeviceContext* context) override {
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, textStyle_->color), label_.Get(), D2D1::RectF(bounds_.left, bounds_.top, bounds_.right, bounds_.top + 18.0f), &textStyle_.Get());
				D2D1_RECT_F track = TrackBounds();
				context->FillRoundedRectangle(D2D1::RoundedRect(track, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				const float value = valueAnimation_.Value();
				D2D1_RECT_F fill = D2D1::RectF(track.left, track.top, track.left + (track.right - track.left) * value, track.bottom);
				context->FillRoundedRectangle(D2D1::RoundedRect(fill, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_));
				context->DrawRoundedRectangle(D2D1::RoundedRect(track, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, outlineColor_, 0.45f + 0.55f * FocusProgress()), 1.0f + FocusProgress());
				float handleX = fill.right;
				const float handleRadius = 7.0f + HoverProgress() + PressProgress();
				context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(handleX, (track.top + track.bottom) * 0.5f), handleRadius, handleRadius), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, outlineColor_));
			}

			void OnPointerDown(D2D1_POINT_2F point) override { UIComponent::OnPointerDown(point); UpdateValue(point); }
			void OnPointerMove(D2D1_POINT_2F point) override { if (pressed_) UpdateValue(point); }
			void OnPointerUp(D2D1_POINT_2F point) override { if (pressed_) UpdateValue(point); UIComponent::OnPointerUp(point); }
			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!PointInRect(bounds_, point)) {
					return false;
				}
				ApplyValue(value_ + (delta > 0 ? 0.03f : -0.03f));
				return true;
			}
			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (key == VK_LEFT || key == VK_DOWN) ApplyValue(value_ - 0.02f);
				if (key == VK_RIGHT || key == VK_UP) ApplyValue(value_ + 0.02f);
			}

		private:
			D2D1_RECT_F TrackBounds() const {
				if (!trackBoundsValid_
					|| !detail::NearlyEqual(cachedTrackBoundsHost_.left, bounds_.left, 0.01f)
					|| !detail::NearlyEqual(cachedTrackBoundsHost_.top, bounds_.top, 0.01f)
					|| !detail::NearlyEqual(cachedTrackBoundsHost_.right, bounds_.right, 0.01f)
					|| !detail::NearlyEqual(cachedTrackBoundsHost_.bottom, bounds_.bottom, 0.01f)) {
					cachedTrackBoundsHost_ = bounds_;
					cachedTrackBounds_ = D2D1::RectF(bounds_.left, bounds_.top + 20.0f, bounds_.right, bounds_.top + 32.0f);
					trackBoundsValid_ = true;
				}
				return cachedTrackBounds_;
			}
			void UpdateValue(D2D1_POINT_2F point) {
				D2D1_RECT_F track = TrackBounds();
				float width = (std::max)(1.0f, track.right - track.left);
				ApplyValue((point.x - track.left) / width);
			}
			void ApplyValue(float value) {
				value_ = Clamp01(value);
				Animate(valueAnimation_, value_, 0.12);
				if (onChanged_) onChanged_(value_);
			}

			Property<std::wstring>& label;
			Property<float>& value;
			TextStyleProperty& textStyle;

			Property<std::wstring> label_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty surfaceColor_;
			ColorProperty accentColor_;
			ColorProperty outlineColor_;
			TextStyleProperty textStyle_;
			Property<float> value_{};
			UIAnimation valueAnimation_{};
			mutable bool trackBoundsValid_ = false;
			mutable D2D1_RECT_F cachedTrackBoundsHost_{ D2D1::RectF() };
			mutable D2D1_RECT_F cachedTrackBounds_{ D2D1::RectF() };
			std::function<void(float)> onChanged_;
		};

		class ProgressBar final : public UIComponent {
		public:
			ProgressBar(std::wstring label,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& textColor,
				UIAnimation* animation)
				: label_(std::move(label), [this]() { MarkContentChanged(); }),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  surfaceColor_(MakeColorProperty(surfaceColor, [this]() { MarkContentChanged(); })),
				  accentColor_(MakeColorProperty(accentColor, [this]() { MarkContentChanged(); })),
				  animation_(animation),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  label(label_),
				  textStyle(textStyle_) {
			}

			bool IsDynamic() const override { return true; }
			bool SupportsCachedRendering() const override { return false; }

			void Render(ID2D1DeviceContext* context) override {
				float progress = Clamp01(animation_ ? animation_->Value() : 0.0f);
				const int progressPercent = static_cast<int>(progress * 100.0f);
				if (cachedProgressPercent_ != progressPercent) {
					std::wstringstream ss;
					ss << label_.Get() << L"  " << progressPercent << L"%";
					cachedProgressLabel_ = ss.str();
					cachedProgressPercent_ = progressPercent;
				}
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, textStyle_->color), cachedProgressLabel_, D2D1::RectF(bounds_.left, bounds_.top, bounds_.right, bounds_.top + 18.0f), &textStyle_.Get());
				D2D1_RECT_F track = D2D1::RectF(bounds_.left, bounds_.top + 20.0f, bounds_.right, bounds_.top + 32.0f);
				context->FillRoundedRectangle(D2D1::RoundedRect(track, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				D2D1_RECT_F fill = D2D1::RectF(track.left, track.top, track.left + (track.right - track.left) * progress, track.bottom);
				context->FillRoundedRectangle(D2D1::RoundedRect(fill, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_));
			}

			Property<std::wstring>& label;
			TextStyleProperty& textStyle;

		private:
			Property<std::wstring> label_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty surfaceColor_;
			ColorProperty accentColor_;
			UIAnimation* animation_ = nullptr;
			TextStyleProperty textStyle_;
			mutable int cachedProgressPercent_ = -1;
			mutable std::wstring cachedProgressLabel_;
		};

		class TextInput final : public UIComponent {
		public:
			class ReadLock {
			public:
				ReadLock(std::shared_lock<std::shared_mutex> lk,
					const std::wstring& t, size_t a, size_t c)
					: lk_(std::move(lk)), text_(&t), anchor_(a), caret_(c) {}

				std::wstring_view Text() const noexcept { return *text_; }
				size_t Length()  const noexcept { return text_->size(); }
				size_t Anchor()  const noexcept { return anchor_; }
				size_t Caret()   const noexcept { return caret_; }
				size_t SelectionStart()  const noexcept { return (std::min)(anchor_, caret_); }
				size_t SelectionLength() const noexcept { return (std::max)(anchor_, caret_) - SelectionStart(); }

			private:
				std::shared_lock<std::shared_mutex> lk_;
				const std::wstring* text_;
				size_t anchor_, caret_;
			};

			ReadLock LockRead() const {
				std::shared_lock lk(textMutex_);
				return ReadLock(std::move(lk), text_, selectionAnchor_, caret_);
			}

			size_t TextLength() const {
				std::shared_lock lk(textMutex_);
				return text_.size();
			}

			size_t TextCaret() const {
				std::shared_lock lk(textMutex_);
				return caret_;
			}

			std::pair<size_t, size_t> TextSelection() const {
				std::shared_lock lk(textMutex_);
				return { selectionAnchor_, caret_ };
			}
			// 把光标夹到视口顶部（拖动滚动条/点轨道后用），保证"看得见的内容就是打字落点"。
			void ClampCaretToScrollAnchor() {
				const size_t target = (std::min)(scrollAnchor_, text_.size());
				if (caret_ == target && selectionAnchor_ == target) {
					return;
				}
				caret_ = target;
				selectionAnchor_ = target;
				desiredCaretX_.reset();
				MarkSelectionMetricsDirty();
				PublishSharedTextStoreSelectionOnly();
				ResetCaretBlink();
			}
			// 测试用：仅在设置了 FUSION_UI_TEST_DUMP 时，按 120ms 节流把滚动几何写入文件。
			void MaybeDumpScrollState() const {
				static const std::wstring dumpPath = [] {
					wchar_t buffer[MAX_PATH]{};
					const DWORD len = GetEnvironmentVariableW(L"FUSION_UI_TEST_DUMP", buffer, MAX_PATH);
					return len > 0 ? std::wstring(buffer, buffer + len) : std::wstring{};
				}();
				if (dumpPath.empty()) {
					return;
				}
				if (std::chrono::steady_clock::now() - lastDumpAt_ < std::chrono::milliseconds(120)) {
					return;
				}
				lastDumpAt_ = std::chrono::steady_clock::now();
				DumpMultilineScrollState(dumpPath);
			}
			// 自动化测试探针：把多行滚动的几何与状态写成一行，供 selftest 读回。
			// 只有在设置了 FUSION_UI_TEST_DUMP 环境变量时才会被调用，生产路径无开销。
			void DumpMultilineScrollState(const std::wstring& path) const {
				std::shared_lock lk(textMutex_);
				const auto visual = ComputeVisualState();
				const auto track = visual.verticalScroll.TrackBounds();
				const auto thumb = visual.verticalScroll.ThumbBounds();
				const size_t caretLocal = caret_ > multilineLayoutOffset_ ? caret_ - multilineLayoutOffset_ : 0;
				float caretY = -1.0f;
				float caretLineHeight = 0.0f;
				if (visual.layout) {
					const UINT32 index = static_cast<UINT32>(
						(std::min)(caretLocal, static_cast<size_t>(visual.renderText.size())));
					FLOAT caretX = 0.0f;
					DWRITE_HIT_TEST_METRICS metrics{};
					visual.layout->HitTestTextPosition(index, FALSE, &caretX, &caretY, &metrics);
					caretY = metrics.top;
					caretLineHeight = metrics.height;
				}
				std::ofstream lf(path, std::ios::app);
				lf << "text=" << text_.size()
					<< " caret=" << caret_
					<< " anchor=" << scrollAnchor_
					<< " win=" << multilineLayoutOffset_
					<< " scrollY=" << scrollY_
					<< " box=" << visual.box.left << "," << visual.box.top << "," << visual.box.right << "," << visual.box.bottom
					<< " content=" << visual.content.left << "," << visual.content.top << "," << visual.content.right << "," << visual.content.bottom
					<< " track=" << track.left << "," << track.top << "," << track.right << "," << track.bottom
					<< " thumb=" << thumb.left << "," << thumb.top << "," << thumb.right << "," << thumb.bottom
					<< " layoutH=" << visual.metrics.height
					<< " viewH=" << (visual.content.bottom - visual.content.top)
					<< " caretLocal=" << caretLocal
					<< " caretY=" << caretY
					<< " lineH=" << caretLineHeight
					<< " undo=" << undoStack_.size() << " redo=" << redoStack_.size() << " ime=" << (imeActive_ ? 1 : 0) << " compose=" << (compositionUndo_.tsfComposing ? 1 : 0) << " focused=" << (focused_ ? 1 : 0) << " caretOpacity=" << caretOpacityAnimation_.Value() << " drag=" << static_cast<int>(scrollDragMode_) << " selAnchor=" << selectionAnchor_ << " showV=" << visual.showVerticalScroll
					<< " maxScrollY=" << visual.maxScrollY << "\n";
			}

			// TSF 合成开始 / 结束：合成期间的写入不压栈，结束时合并成一条。
			void TsfCompositionStarted() {
				std::unique_lock lk(textMutex_);
				compositionUndo_.tsfComposing = true;
				compositionUndo_.active = false;
				compositionUndo_.removed.clear();
			}

			void TsfCompositionEnded() {
				std::unique_lock lk(textMutex_);
				compositionUndo_.tsfComposing = false;
				if (!compositionUndo_.active) {
					return;
				}
				const size_t start = (std::min)(compositionUndo_.start, text_.size());
				const size_t removedLen = compositionUndo_.removed.size();
				size_t insertedLen = 0;
				if (text_.size() + removedLen >= compositionUndo_.lengthBefore) {
					insertedLen = text_.size() - compositionUndo_.lengthBefore + removedLen;
				}
				insertedLen = (std::min)(insertedLen, text_.size() - start);
				EditRecord record;
				record.start = start;
				record.removed = compositionUndo_.removed;
				record.inserted = text_.substr(start, insertedLen);
				record.caretBefore = (std::min)(compositionUndo_.caretBefore, text_.size());
				compositionUndo_.active = false;
				compositionUndo_.removed.clear();
				// 合成被取消时 removed 与 inserted 相同，压进去只会让第一次撤销空转。
				if (record.removed == record.inserted) {
					return;
				}
				redoStack_.clear();
				undoStack_.push_back(std::move(record));
				if (undoStack_.size() > kUndoLimit) {
					undoStack_.erase(undoStack_.begin());
				}
			}

			// 测试专用：按 TSF 的真实写入顺序跑一遍合成（逐段拼音 → 上屏），
			// 让没有输入法可用的机器也能覆盖“合成合并成一条撤销记录”这条路径。
			// 只有设置了 FUSION_UI_TEST_DUMP 时才会由 WM_APP+0x51 调到这里。
			void SimulateTsfComposition(std::wstring_view pinyin, std::wstring_view committed) {
				size_t start = 0;
				{
					std::unique_lock lk(textMutex_);
					start = (std::min)(caret_, text_.size());
				}
				TsfCompositionStarted();
				const LONG begin = static_cast<LONG>(start);
				LONG currentLen = 0;
				for (size_t i = 1; i <= pinyin.size(); ++i) {
					TsfReplaceRange(begin, begin + currentLen, pinyin.substr(0, i));
					currentLen = static_cast<LONG>(i);
				}
				TsfReplaceRange(begin, begin + currentLen, committed);
				TsfCompositionEnded();
			}

			SharedTextStoreChange TsfReplaceRange(LONG start, LONG end, std::wstring_view repl) {
				std::unique_lock lk(textMutex_);
				const LONG len = static_cast<LONG>(text_.size());
				const LONG s = (std::min)((std::max)(start, 0L), len);
				const LONG e = (std::min)((std::max)(end, s), len);
				if (compositionUndo_.tsfComposing) {
					// 合成期间 TSF 每敲一个拼音都会改写这段文本。这里只记下合成前的原文，
					// 不压撤销栈；合成结束时由 TsfCompositionEnded 合并成一条记录。
					if (!compositionUndo_.active) {
						compositionUndo_.active = true;
						compositionUndo_.start = static_cast<size_t>(s);
						compositionUndo_.lengthBefore = text_.size();
						compositionUndo_.caretBefore = caret_;
						compositionUndo_.removed = text_.substr(static_cast<size_t>(s), static_cast<size_t>(e - s));
					}
				}
				else {
					RecordEdit(static_cast<size_t>(s), std::wstring_view(text_).substr(static_cast<size_t>(s), static_cast<size_t>(e - s)), repl, caret_);
				}
				text_.replace(static_cast<size_t>(s), static_cast<size_t>(e - s),
					repl.data(), repl.size());
				lastEditAt_ = std::chrono::steady_clock::now();
				const LONG newCaret = s + static_cast<LONG>(repl.size());
				selectionAnchor_ = static_cast<size_t>(newCaret);
				caret_ = static_cast<size_t>(newCaret);
				desiredCaretX_.reset();
				// 走 TSF 写入时同样要让内容层失效，否则粘贴/输入法上屏后画面还是旧文本，
				// 而滚动量程已经按新文本算，看起来就是"滚动条不动、内容不跟手"。
				++textVersion_;
				MarkSelectionMetricsDirty();
				MarkContentChanged();
				ensureCaretVisible_ = true;
				return SharedTextStoreChange{ s, e, newCaret };
			}

			void TsfSetSelection(LONG anchor, LONG caret) {
				std::unique_lock lk(textMutex_);
				const LONG len = static_cast<LONG>(text_.size());
				selectionAnchor_ = static_cast<size_t>((std::clamp)(anchor, 0L, len));
				caret_ = static_cast<size_t>((std::clamp)(caret, 0L, len));
				// TSF 驱动的光标移动（Ctrl+Home / Ctrl+End / 方向键 / 选区）同样要
				// 把视图滚到光标处并刷新缓存，否则视觉上停在旧位置。
				desiredCaretX_.reset();
				ensureCaretVisible_ = true;
				MarkSelectionMetricsDirty();
				MarkContentChanged();
				ResetCaretBlink();
			}

			void TsfSetState(std::wstring_view text, size_t anchor, size_t caret) {
				std::unique_lock lk(textMutex_);
				text_.assign(text.begin(), text.end());
				undoStack_.clear();
				redoStack_.clear();
				compositionUndo_ = CompositionUndoState{};
				// 文本被外部整体替换后，滚动锚点必须回到开头，否则视图会停在旧位置。
				scrollAnchor_ = 0;
				scrollY_ = 0.0f;
				const size_t len = text_.size();
				selectionAnchor_ = (std::min)(anchor, len);
				caret_ = (std::min)(caret, len);
				desiredCaretX_.reset();
				ensureCaretVisible_ = true;
				++textVersion_;
				MarkSelectionMetricsDirty();
				MarkContentChanged();
				ResetCaretBlink();
			}

			TextInput(std::wstring label,
				std::wstring placeholder,
				std::wstring initialText,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& mutedColor,
				const D2D1_COLOR_F& selectionColor,
				bool multiline,
				std::function<void(std::wstring_view)> onChanged)
				: label_(std::move(label)), placeholder_(std::move(placeholder)), text_(std::move(initialText)),
				dwriteFactory_(std::move(dwriteFactory)), format_(std::move(format)),
				surfaceColor_(surfaceColor), outlineColor_(outlineColor), textColor_(textColor),
				mutedColor_(mutedColor), selectionColor_(selectionColor), multiline_(multiline),
				onChanged_(std::move(onChanged)),
				textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor_), [this]() { styleOverride_ = true; InvalidateTextLayoutState(); MarkContentChanged(); })),
				labelStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), mutedColor_), [this]() { labelStyleOverride_ = true; MarkContentChanged(); })) {
				caret_ = text_.size();
				selectionAnchor_ = caret_;
			}

			bool IsDynamic() const override { return true; }
			bool SupportsCachedRendering() const override { return false; }
			bool IsFocusable() const override { return true; }
			CursorKind Cursor() const override { return CursorKind::IBeam; }
			bool IsAnimating() const override {
				return UIComponent::IsAnimating() || caretOpacityAnimation_.IsAnimating() || horizontalScrollVisibilityAnimation_.IsAnimating() || verticalScrollVisibilityAnimation_.IsAnimating()
					|| hScrollBar_.IsAnimating() || vScrollBar_.IsAnimating();
			}

			bool WantsFrameTick() const override {
				std::shared_lock textLk(textMutex_);
				const auto now = std::chrono::steady_clock::now();
				const bool caretNeedsTick = focused_
					&& (caretOpacityAnimation_.IsAnimating() || now >= nextCaretBlinkToggle_);
				return caretNeedsTick
					|| IsAnimating()
					|| HorizontalScrollRevealActive()
					|| VerticalScrollRevealActive()
					|| dragAutoScrollDir_ != 0;
			}

			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				const D2D1_RECT_F box = TextBounds();
				if (!PointInRect(box, point)) {
					return CursorKind::Arrow;
				}
				if (hasVerticalScroll_ && PointInRect(lastVerticalScrollTrack_, point)) {
					return CursorKind::Arrow;
				}
				if (hasHorizontalScroll_ && PointInRect(lastHorizontalScrollTrack_, point)) {
					return CursorKind::Arrow;
				}
				return CursorKind::IBeam;
			}

			void SyncFromSharedTextStore() {
				std::unique_lock textLk(textMutex_);
				tsfCompActive_ = g_TextStoreCompositionActive.load(std::memory_order_relaxed);
				tsfCompStart_ = static_cast<size_t>(g_TextStoreCompositionStart.load(std::memory_order_relaxed));
				tsfCompEnd_ = static_cast<size_t>(g_TextStoreCompositionEnd.load(std::memory_order_relaxed));
				lastTsfCompActive_ = tsfCompActive_;
				lastTsfCompStart_ = tsfCompStart_;
				lastTsfCompEnd_ = tsfCompEnd_;
				imeActive_ = false;
				imeComposition_.clear();
				compositionReplaceLength_ = 0;
				imeCursorPos_ = 0;
				desiredCaretX_.reset();
				ensureCaretVisible_ = true;
				++textVersion_;
				MarkSelectionMetricsDirty();
				InvalidateTextLayoutState();
				MarkContentChanged();
				ResetCaretBlink();
			}

			void BindImeWindow(HWND hwnd) {
				std::unique_lock textLk(textMutex_);
				if (!hwnd || imeWindow_ == hwnd) return;
				imeWindow_ = hwnd;
				if (focused_) {
					CalculateAndPublishImeCaretImmediate(ComputeVisualState());
				}
			}

			void ApplyStyledRanges(std::vector<StyledTextRange> ranges) {
				styledRanges_ = std::move(ranges);
				InvalidateTextLayoutState();
				MarkContentChanged();
			}

			void OnAttachAnimations() override {
				if (animator_) {
					animator_->Attach(caretOpacityAnimation_, 1.0f);
					animator_->Attach(horizontalScrollVisibilityAnimation_, 0.0f);
					animator_->Attach(verticalScrollVisibilityAnimation_, 0.0f);
				}
				hScrollBar_.AttachAnimationSystem(animator_);
				vScrollBar_.AttachAnimationSystem(animator_);
			}

			void Render(ID2D1DeviceContext* context) override {
				// 拖拽自动滚动要在拿到共享锁之前推进状态（它需要写锁）。
				AdvanceDragAutoScroll();
				std::shared_lock textLk(textMutex_);
				UpdateCaretBlink();
				auto visual = ComputeVisualState();

				float horizontalScrollOpacity = visual.horizontalOpacity;
				float verticalScrollOpacity = visual.verticalOpacity;
				if (!multiline_ && HorizontalOverflowHintActive() && horizontalScrollOpacity < 0.01f) {
					horizontalScrollOpacity = 1.0f;
				}
				if (multiline_ && VerticalOverflowHintActive() && verticalScrollOpacity < 0.01f) {
					verticalScrollOpacity = 1.0f;
				}

				UpdateScrollbarVisibilityAnimations(visual);
				SyncScrollOffsets(visual.layout, visual.content);
				if (multiline_) { MaybeDumpScrollState(); }

				if (focused_ && imeWindow_) {
					CalculateAndPublishImeCaretImmediate(visual);
				}

				if (!multiline_) {
					const float visibleWidth = (std::max)(1.0f, visual.content.right - visual.content.left);
					const float drawMaxScrollX = (std::max)(0.0f,
						MeasureSingleLineContentWidth(visual.renderText) - visibleWidth + 4.0f);
					const float clampedScrollX = (std::clamp)(scrollX_, 0.0f, drawMaxScrollX);
					if (!NearlyEqual(clampedScrollX, scrollX_, 0.001f)) {
						scrollX_ = clampedScrollX;
					}
				}

				// origin：内容坐标 (0,0) 映射到视口的锚点
				float originY = visual.content.top - scrollY_;
				if (!multiline_) {
					const float visibleHeight = (std::max)(1.0f, visual.content.bottom - visual.content.top);
					const float textHeight = (std::max)(visual.metrics.height, detail::kLineHeight);
					originY = visual.content.top
						+ (std::max)(0.0f, std::floor((visibleHeight - textHeight) * 0.5f))
						- scrollY_;
				}
				const D2D1_POINT_2F origin = D2D1::Point2F(visual.content.left - scrollX_, originY);

				// ========== 内容层失效判定：【R13】只判三条 ==========
				const size_t currentLimit = multiline_ ? MultilineLayoutLimit() : SingleLineLayoutLimit();
				const bool layoutChanged = (staticLayerTextVersion_ != textVersion_);
				const bool windowStartChanged = (staticLayerWindowStart_ != singleLineLayoutOffset_)
					|| (staticLayerMultilineWindowStart_ != multilineLayoutOffset_);
				const bool limitChanged = (staticLayerLayoutLimit_ != currentLimit);
				const bool staticDirty = !staticLayerCache_
					|| layoutChanged || windowStartChanged || limitChanged;

				if (staticDirty) {
					ComPtr<ID2D1Image> prevTarget;
					context->GetTarget(&prevTarget);
					staticLayerCache_.Reset();
					context->CreateCommandList(&staticLayerCache_);
					if (staticLayerCache_) {
						context->SetTarget(staticLayerCache_.Get());
						RenderContentLayer(context, visual);   // 内容坐标系录制
						context->SetTarget(prevTarget.Get());
						staticLayerCache_->Close();
					}
					staticLayerTextVersion_ = textVersion_;
					staticLayerWindowStart_ = singleLineLayoutOffset_;
					staticLayerMultilineWindowStart_ = multilineLayoutOffset_;
					staticLayerLayoutLimit_ = currentLimit;
				}

				// ========== 每帧：Chrome（标签 + 框 + 边框）==========
				DrawChrome(context, visual);

				// ========== 每帧：内容区 ==========
				context->PushAxisAlignedClip(visual.content, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

				// 1. 选区（在 glyph 下层）
				DrawSelection(context, visual.layout, origin, visual.content,
					PrepareSharedBrush(context, SharedBrushSlot::Primary, selectionColor_));

				// 2. 内容层回放（用滚动变换映射到视口）
				if (staticLayerCache_) {
					context->SetTransform(D2D1::Matrix3x2F::Translation(origin.x, origin.y));
					context->DrawImage(staticLayerCache_.Get());
					context->SetTransform(D2D1::Matrix3x2F::Identity());
				}

				// 3. IME 下划线 / Placeholder（在 glyph 上层）
				if (visual.renderText.empty()) {
					DrawPlaceholder(context, visual);
				}
				else {
					DrawImeUnderline(context, visual.layout, origin, visual.content,
						PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_));
				}

				// ========== 每帧：光标（必须在内容裁切内绘制）==========
				// DrawCaret 用的是分片内坐标加滚动原点，一旦光标所在行被滚出可视区，
				// 它的 y 就会落到内容矩形之外。放在 PopAxisAlignedClip 之后画，
				// 光标会被原样画到输入框外面，也就是肉眼看到的「光标出界」。
				if (focused_ && caretOpacityAnimation_.Value() > 0.15f) {
					DrawCaret(context, visual.layout, origin,
						styleOverride_ ? textStyle_->color : textColor_,
						caretOpacityAnimation_.Value());
				}

				context->PopAxisAlignedClip();

				// ========== 每帧：滚动条 ==========
				DrawScrollbars(context, visual, horizontalScrollOpacity, verticalScrollOpacity);
				// 命中测试要用与屏幕一致的窗口/滚动，而不是重新算一次视觉状态。
				// 必须每帧更新：以前这段被写在光标绘制分支里，光标一闪烁熄灭
				// 命中缓存就停止刷新，点选会用到上一帧甚至上一个分片的几何。
				handleVisual_ = visual;
				handleScrollX_ = scrollX_;
				handleScrollY_ = scrollY_;
				handleOffset_ = LayoutOffset();
				handleVersion_ = textVersion_;
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				std::unique_lock textLk(textMutex_);
				auto visual = ComputeVisualState();
				if (visual.showHorizontalScroll && visual.horizontalScroll.HitTrack(point)) {
					UIComponent::OnPointerDown(point);
					scrollDragMode_ = ScrollDragMode::Horizontal;
					AssignAndDirty(horizontalScrollHovered_, true);
					TouchHorizontalScrollReveal();
					ensureCaretVisible_ = false;
					dragOrigin_ = point;
					originScrollX_ = scrollX_;
					if (!visual.horizontalScroll.HitThumb(point)) {
						const float nextScrollX = (std::clamp)(ScrollbarOffsetForPointer(visual.horizontalScroll, point.x), 0.0f, visual.maxScrollX);
						if (!NearlyEqual(nextScrollX, scrollX_, 0.001f)) {
							scrollX_ = nextScrollX;
							MarkCacheDirty();
						}
						originScrollX_ = scrollX_;
					}
					ResetCaretBlink();
					return;
				}
				// 轨道本身只有几个逻辑像素宽，很难抓；把右内侧整条护栏都算作滚动条命中区。
				const bool inVerticalGutter = multiline_ && visual.showVerticalScroll
					&& point.x >= visual.box.right - (kScrollGutter + 10.0f) && point.x <= visual.box.right
					&& point.y >= visual.box.top && point.y <= visual.box.bottom;
				if (visual.showVerticalScroll && (visual.verticalScroll.HitTrack(point) || inVerticalGutter)) {
					UIComponent::OnPointerDown(point);
					scrollDragMode_ = ScrollDragMode::Vertical;
					AssignAndDirty(verticalScrollHovered_, true);
					TouchVerticalScrollReveal();
					ensureCaretVisible_ = false;
					dragOrigin_ = point;
					originScrollY_ = scrollY_;
					if (!visual.verticalScroll.HitThumb(point)) {
						const float viewportPx = (std::max)(1.0f, visual.box.bottom - visual.box.top);
						const float nextOffset = (std::clamp)(
							ScrollbarOffsetForPointer(visual.verticalScroll, point.y),
							0.0f, visual.verticalScroll.MaxOffset());
						const size_t nextAnchor = AnchorForScrollOffset(nextOffset, viewportPx);
						if (nextAnchor != scrollAnchor_) {
							scrollAnchor_ = nextAnchor;
							MarkCacheDirty();
							ClampCaretToScrollAnchor();
						}
						originScrollY_ = scrollY_;
					}
					ResetCaretBlink();
					return;
				}

				UIComponent::OnPointerDown(point);
				draggingSelection_ = true;
				const size_t index = HitTestText(point);
				caret_ = index;
				selectionAnchor_ = index;
				MarkSelectionMetricsDirty();
				desiredCaretX_.reset();
				ensureCaretVisible_ = false;
				PublishSharedTextStoreSelectionOnly();
				if (imeActive_ && imeWindow_) {
					CalculateAndPublishImeCaretImmediate(ComputeVisualState());
				}
				ResetCaretBlink();
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				std::unique_lock textLk(textMutex_);
				if (scrollDragMode_ != ScrollDragMode::None && pressed_) {
					auto visual = ComputeVisualState();
					if (scrollDragMode_ == ScrollDragMode::Horizontal && visual.showHorizontalScroll) {
						TouchHorizontalScrollReveal();
						const auto track = visual.horizontalScroll.TrackBounds();
						const auto thumb = visual.horizontalScroll.ThumbBounds();
						const float travel = (std::max)(1.0f, (track.right - track.left) - (thumb.right - thumb.left));
						const float nextScrollX = (std::clamp)(originScrollX_ + ((point.x - dragOrigin_.x) / travel) * visual.maxScrollX, 0.0f, visual.maxScrollX);
						if (!NearlyEqual(nextScrollX, scrollX_, 0.001f)) {
							scrollX_ = nextScrollX;
							MarkCacheDirty();
						}
						ensureCaretVisible_ = false;
						return;
					}
					// 拖拽一旦开始就跟着指针走：不依赖 showVerticalScroll，
					// 否则锚点移到文档边缘时该标志抖动会让拖动"中途卡住"。
					if (scrollDragMode_ == ScrollDragMode::Vertical && visual.renderVerticalScroll) {
						TouchVerticalScrollReveal();
						const float viewportPx = (std::max)(1.0f, visual.box.bottom - visual.box.top);
						const float nextOffset = (std::clamp)(
							ScrollbarOffsetForPointer(visual.verticalScroll, point.y),
							0.0f, visual.verticalScroll.MaxOffset());
						const size_t nextAnchor = AnchorForScrollOffset(nextOffset, viewportPx);
						if (nextAnchor != scrollAnchor_) {
							scrollAnchor_ = nextAnchor;
							MarkCacheDirty();
							ClampCaretToScrollAnchor();
						}
						ensureCaretVisible_ = false;
						return;
					}
				}
				if (draggingSelection_) {
					dragAutoScrollPoint_ = point;
					int dir = 0;
					// 只有多行输入框才有「拖到框外继续滚」这回事：单行输入框纵向拖出去
					// 仍然走命中测试，行为与以前一致。
					if (multiline_) {
						const auto dragVisual = ComputeVisualState();
						if (point.y < dragVisual.content.top) {
							dir = -1;
						}
						else if (point.y > dragVisual.content.bottom) {
							dir = 1;
						}
					}
					dragAutoScrollDir_ = dir;
					if (dir != 0) {
						// 指针已经拖到框外：先把活动端顶到边缘，之后每帧继续滚。
						ExtendSelectionToEdge(static_cast<float>(dir), point.x);
						lastAutoScrollAt_ = std::chrono::steady_clock::now();
						return;
					}
					const size_t newCaret = HitTestText(point);
					if (newCaret != caret_) {
						caret_ = newCaret;
						MarkSelectionMetricsDirty();
						PublishSharedTextStoreSelectionOnly();
						desiredCaretX_.reset();
						ensureCaretVisible_ = true;
						if (imeActive_ && imeWindow_) {
							CalculateAndPublishImeCaretImmediate(ComputeVisualState());
						}
						ResetCaretBlink();
					}
				}
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				std::unique_lock textLk(textMutex_);
				if (scrollDragMode_ != ScrollDragMode::None) {
					scrollDragMode_ = ScrollDragMode::None;
					UIComponent::OnPointerUp(point);
					return;
				}
				UIComponent::OnPointerUp(point);
				draggingSelection_ = false;
				dragAutoScrollDir_ = 0;
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				if (!hovered && scrollDragMode_ == ScrollDragMode::None) {
					AssignAndDirty(horizontalScrollHovered_, false);
					AssignAndDirty(verticalScrollHovered_, false);
				}
			}

			// 按可视行数滚动多行视图，返回实际滚动的行数（被文档边界夹住时小于请求值）。
			// 用与滚动条拖动同一套「字符 <-> 偏移」模型，所以拖拽自动滚动和拖滚动条
			// 走到的是同一个锚点区间，不会一个能滚到底、一个提前停住。
			float ScrollByLines(float lines) {
				if (!multiline_ || text_.empty() || NearlyEqual(lines, 0.0f, 0.001f)) {
					return 0.0f;
				}
				auto visual = ComputeVisualState();
				const float viewportPx = (std::max)(1.0f, visual.box.bottom - visual.box.top);
				const float visibleChars = (std::max)(1.0f, VisibleCharsFor(viewportPx));
				const float lineHeight = (std::max)(1.0f, EstimateLineHeight());
				const size_t total = text_.size();
				// 与滚动条拖动同一套模型：锚点最多到「总字数 - 一屏字数」，再往后视图不动。
				const size_t visibleCount = static_cast<size_t>(visibleChars);
				const size_t maxAnchor = (total > visibleCount) ? (total - visibleCount) : 0;
				const float charsPerLine = (std::max)(1.0f, visibleChars * lineHeight / viewportPx);
				const float current = static_cast<float>(scrollAnchor_);
				const float target = (std::clamp)(current + charsPerLine * lines, 0.0f,
					static_cast<float>(maxAnchor));
				const size_t nextAnchor = static_cast<size_t>(std::lround(target));
				if (nextAnchor == scrollAnchor_) {
					return 0.0f;
				}
				const size_t previous = scrollAnchor_;
				scrollAnchor_ = nextAnchor;
				lastScrollAt_ = std::chrono::steady_clock::now();
				ensureCaretVisible_ = false;
				MarkCacheDirty();
				return (static_cast<float>(nextAnchor) - static_cast<float>(previous)) / charsPerLine;
			}

			// 把选区的活动端放到视口的上/下边缘。配合滚动就得到「持续扩大选区」：
			// 锚点不动，活动端每滚一行换一行，选区只增不减。
			void ExtendSelectionToEdge(float direction, float pointerX) {
				auto visual = ComputeVisualState();
				if (!visual.layout) {
					return;
				}
				const float y = (direction < 0.0f)
					? visual.content.top + 1.0f
					: visual.content.bottom - 1.0f;
				const float minX = visual.content.left + 1.0f;
				const float maxX = (std::max)(minX, visual.content.right - 1.0f);
				const D2D1_POINT_2F hit{ (std::clamp)(pointerX, minX, maxX), y };
				const size_t index = HitTestText(hit);
				if (index == caret_) {
					return;
				}
				caret_ = index;
				desiredCaretX_.reset();
				MarkSelectionMetricsDirty();
				PublishSharedTextStoreSelectionOnly();
				ResetCaretBlink();
			}

			// 拖拽到框外后视图要自己继续滚：指针停着不动也得滚，所以只能由帧循环驱动。
			void AdvanceDragAutoScroll() {
				if (dragAutoScrollDir_ == 0) {
					return;
				}
				std::unique_lock textLk(textMutex_);
				if (!pressed_ || !draggingSelection_) {
					dragAutoScrollDir_ = 0;
					return;
				}
				const auto now = std::chrono::steady_clock::now();
				if (now - lastAutoScrollAt_ < std::chrono::milliseconds(28)) {
					return;
				}
				lastAutoScrollAt_ = now;
				const float moved = ScrollByLines(dragAutoScrollDir_ > 0 ? 1.0f : -1.0f);
				ExtendSelectionToEdge(static_cast<float>(dragAutoScrollDir_), dragAutoScrollPoint_.x);
				if (moved == 0.0f) {
					// 已经滚到文档尽头：停止请求帧，选区停在边缘。
					dragAutoScrollDir_ = 0;
				}
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				std::unique_lock textLk(textMutex_);
				if (!multiline_ && (singleLineLayoutOffset_ > 0 || text_.size() > SingleLineLayoutLimit())) {
					const float visibleW = (std::max)(1.0f, bounds_.right - bounds_.left - 24.0f);
					const size_t charsPerScreen = (std::max)(size_t(1),
						static_cast<size_t>(visibleW / 8.0f));
					if (delta > 0) {
						const size_t step = (std::min)(charsPerScreen, caret_);
						if (step > 0) MoveCaret(caret_ - step, false);
					}
					else {
						const size_t room = text_.size() - caret_;
						const size_t step = (std::min)(charsPerScreen, room);
						if (step > 0) MoveCaret(caret_ + step, false);
					}
					return true;
				}
				auto visual = ComputeVisualState();
				if (!PointInRect(visual.box, point)) {
					return false;
				}
				if (multiline_) {
					if (!visual.showVerticalScroll) {
						return false;
					}
					const bool hadSelection = (caret_ != selectionAnchor_);
					const size_t caretSnapshot = caret_;
					const size_t anchorSnapshot = selectionAnchor_;
					const size_t before = scrollAnchor_;
					const size_t total = text_.size();
					if (visual.layout && total > 0) {
						const size_t windowStart = multilineLayoutOffset_;
						const size_t anchorLocal = (scrollAnchor_ > windowStart) ? (scrollAnchor_ - windowStart) : 0;
						FLOAT anchorX = 0.0f;
						FLOAT anchorY = 0.0f;
						DWRITE_HIT_TEST_METRICS anchorMetrics{};
						if (SUCCEEDED(visual.layout->HitTestTextPosition(
							static_cast<UINT32>(anchorLocal), FALSE, &anchorX, &anchorY, &anchorMetrics))) {
							const float stepY = EstimateLineHeight() * 3.0f * (delta > 0 ? -1.0f : 1.0f);
							const float viewportH = (std::max)(1.0f, visual.content.bottom - visual.content.top);
							// 视图能滚到的最大锚点高度。超过它视图就跟不动了，
							// 再推锚点只会把光标一点点挤出可视区，这就是「光标出界」。
							const float maxAnchorY = (std::max)(0.0f, visual.metrics.height + EstimateLineHeight() - viewportH);
							const float targetY = (std::clamp)(anchorY + stepY, 0.0f, maxAnchorY);
							BOOL trailing = FALSE;
							BOOL inside = FALSE;
							DWRITE_HIT_TEST_METRICS metrics{};
							if (SUCCEEDED(visual.layout->HitTestPoint(0.0f, targetY, &trailing, &inside, &metrics))) {
								const size_t target = windowStart + metrics.textPosition;
								scrollAnchor_ = (std::min)(target, total - 1);
							}
						}
					}
					lastScrollAt_ = std::chrono::steady_clock::now();
					ensureCaretVisible_ = false;
					if (scrollAnchor_ != before) {
						MarkCacheDirty();
					}
					if (hadSelection) {
						// 有选区时不收掉选区：锚点保持不动，活动端贴到滚动方向的视口边缘，
						// 于是每滚一格选区就长一截——与拖拽自动滚动同一套语义。
						caret_ = caretSnapshot;
						selectionAnchor_ = anchorSnapshot;
						ExtendSelectionToEdge((delta > 0) ? -1.0f : 1.0f, point.x);
					}
					else if (scrollAnchor_ != before) {
						// 没有选区时保持老行为：光标跟着视图走，否则滚轮只挪视图，
						// 光标被留在可视区外，打字时视图又猛跳回去。
						const std::ptrdiff_t shift = static_cast<std::ptrdiff_t>(scrollAnchor_) - static_cast<std::ptrdiff_t>(before);
						const std::ptrdiff_t limit = static_cast<std::ptrdiff_t>(total);
						const std::ptrdiff_t shifted = static_cast<std::ptrdiff_t>(caret_) + shift;
						const size_t nextCaret = static_cast<size_t>((std::clamp)(shifted, std::ptrdiff_t(0), limit));
						if (nextCaret != caret_ || selectionAnchor_ != nextCaret) {
							caret_ = nextCaret;
							selectionAnchor_ = nextCaret;
							desiredCaretX_.reset();
							MarkSelectionMetricsDirty();
							PublishSharedTextStoreSelectionOnly();
							ResetCaretBlink();
						}
					}
					TouchVerticalScrollReveal();
					// 输入框内可滚动时始终消费滚轮，即使已到边界。
					// 否则事件会冒泡给外层滚动容器，把输入框整块滚出视口，
					// 表现为光标与内容错位。
					return true;
				}
				if (!visual.showHorizontalScroll) {
					return false;
				}
				const float previous = scrollX_;
				scrollX_ = (std::clamp)(scrollX_ + (delta > 0 ? -32.0f : 32.0f), 0.0f, visual.maxScrollX);
				ensureCaretVisible_ = false;
				const bool changed = !NearlyEqual(previous, scrollX_, 0.05f);
				if (changed) {
					MarkCacheDirty();
				}
				TouchHorizontalScrollReveal();
				return true;
			}

			void OnKeyDown(WPARAM key, const KeyModifiers& modifiers) override {
				std::unique_lock textLk(textMutex_);
				if (modifiers.ctrl) {
					switch (key) {
					case 'A':
					case 'a':
						selectionAnchor_ = 0;
						caret_ = text_.size();
						MarkSelectionMetricsDirty();
						PublishSharedTextStoreSelectionOnly();
						desiredCaretX_.reset();
						ensureCaretVisible_ = true;
						MarkCacheDirty();
						ResetCaretBlink();
						return;
					case 'C':
					case 'c':
						if (HasSelection()) {
							WriteClipboardText(std::wstring_view(text_.data() + SelectionStart(), SelectionLength()));
						}
						return;
					case 'X':
					case 'x':
						if (HasSelection()) {
							WriteClipboardText(std::wstring_view(text_.data() + SelectionStart(), SelectionLength()));
							DeleteSelection();
						}
						return;
					case 'V':
					case 'v':
						InsertText(GetClipboardText());
						return;
					case 'Z':
					case 'z':
						// Ctrl+Shift+Z 与 Ctrl+Y 都做重做。
						if (modifiers.shift) {
							Redo();
						}
						else {
							Undo();
						}
						return;
					case 'Y':
					case 'y':
						Redo();
						return;
					default:
						break;
					}
				}
				switch (key) {
				case VK_BACK:
					if (DeleteSelection()) {
						return;
					}
					if (caret_ > 0) {
						RecordEdit(caret_ - 1, std::wstring_view(text_).substr(caret_ - 1, 1), {}, caret_);
						text_.erase(caret_ - 1, 1);
						lastEditAt_ = std::chrono::steady_clock::now();
						--caret_;
						selectionAnchor_ = caret_;
						++textVersion_;
						MarkSelectionMetricsDirty();
						desiredCaretX_.reset();
						NotifyChanged();
					}
					break;
				case VK_DELETE:
					if (DeleteSelection()) {
						return;
					}
					if (caret_ < text_.size()) {
						RecordEdit(caret_, std::wstring_view(text_).substr(caret_, 1), {}, caret_);
						text_.erase(caret_, 1);
						lastEditAt_ = std::chrono::steady_clock::now();
						++textVersion_;
						desiredCaretX_.reset();
						NotifyChanged();
					}
					break;
				case VK_LEFT:
					MoveCaret(caret_ > 0 ? caret_ - 1 : 0, modifiers.shift);
					break;
				case VK_RIGHT:
					MoveCaret((std::min)(caret_ + 1, text_.size()), modifiers.shift);
					break;
				case VK_HOME:
					// 无论文本多长，Home / End 都直接把视图带到内容开头 / 结尾
					MoveCaret(0, modifiers.shift);
					break;
				case VK_END:
					MoveCaret(text_.size(), modifiers.shift);
					break;
				case VK_UP:
					if (multiline_) {
						MoveCaret(MoveVertical(-1), modifiers.shift, true);
					}
					break;
				case VK_DOWN:
					if (multiline_) {
						MoveCaret(MoveVertical(1), modifiers.shift, true);
					}
					break;
				case VK_PRIOR:
					if (multiline_) {
						MoveCaretByPage(-1, modifiers.shift);
					}
					break;
				case VK_NEXT:
					if (multiline_) {
						MoveCaretByPage(1, modifiers.shift);
					}
					break;
				default:
					break;
				}
				ensureCaretVisible_ = true;
				ResetCaretBlink();
			}

			void OnChar(wchar_t ch) override {
				// ShouldDeferCharToIme 会查询 IMM32 状态，必须在 textMutex_ 之外执行
				if (ShouldDeferCharToIme(ch)) {
					return;
				}
				std::unique_lock textLk(textMutex_);
				if (ch == L'\r') {
					if (multiline_) {
						InsertText(L"\n");
					}
					return;
				}
				if (ch == L'\b' || ch == 0x7F) {
					return;
				}
				if (!multiline_ && (ch == L'\n' || ch == L'\t')) {
					return;
				}
				if (std::iswprint(ch) || (multiline_ && ch == L'\n')) {
					std::wstring value(1, ch);
					InsertText(value);
				}
			}

			struct VisualState;

			// IME 光标发布必须复用调用方已算好的 VisualState。
			// 早先这里自己再调一次 ComputeVisualState：该函数会顺带改写
			// multilineLayoutOffset_ / scrollY_ / windowTopPx 等中间量，
			// 于是同一帧里「绘制用的 visual」和「缓存判定用的 offset」来自
			// 两次不同计算，逻辑上互相错位，表现为滚动后画面停在旧窗口。
			void CalculateAndPublishImeCaretImmediate(const VisualState& visual) {
				HWND hwnd = imeWindow_ ? imeWindow_ : GetActiveWindow();
				if (!hwnd) return;
				imeWindow_ = hwnd;
				if (!visual.layout) return;

				FLOAT caretX = 0.0f;
				FLOAT caretY = 0.0f;
				DWRITE_HIT_TEST_METRICS caretMetrics{};
				if (FAILED(visual.layout->HitTestTextPosition(static_cast<UINT32>(LayoutCaret()), FALSE, &caretX, &caretY, &caretMetrics))) {
					caretMetrics.height = multiline_ ? 18.0f : detail::kLineHeight;
					caretX = 1.0f;
					caretY = 2.0f;
				}

				float originY = visual.content.top - scrollY_;
				if (!multiline_) {
					const float visibleHeight = (std::max)(1.0f, visual.content.bottom - visual.content.top);
					const float textHeight = (std::max)(visual.metrics.height, detail::kLineHeight);
					originY = visual.content.top + (std::max)(0.0f, std::floor((visibleHeight - textHeight) * 0.5f)) - scrollY_;
				}
				const float originX = visual.content.left - scrollX_;

				const float dpiScale = (std::max)(0.5f, static_cast<float>(GetDpiForWindow(hwnd)) / 96.0f);
				const LONG clientX = static_cast<LONG>(std::lround((originX + caretX) * dpiScale));
				const LONG clientY = static_cast<LONG>(std::lround((originY + caretY) * dpiScale));
				const LONG lineHeight = static_cast<LONG>(std::lround((std::max)(caretMetrics.height, detail::kLineHeight) * dpiScale));

				POINT screenCaretPt{ clientX, clientY };
				ClientToScreen(hwnd, &screenCaretPt);

				g_ImeCaretScreenX.store(screenCaretPt.x, std::memory_order_relaxed);
				g_ImeCaretScreenY.store(screenCaretPt.y, std::memory_order_relaxed);
				g_ImeCaretClientX.store(clientX, std::memory_order_relaxed);
				g_ImeCaretClientY.store(clientY, std::memory_order_relaxed);
				g_ImeCaretLineHeight.store(static_cast<int32_t>(lineHeight), std::memory_order_relaxed);
				g_ImeCaretValid.store(true, std::memory_order_release);
			}

			void OnFocus(bool focused) override {
				std::unique_lock textLk(textMutex_);
				UIComponent::OnFocus(focused);
				if (!focused) {
					draggingSelection_ = false;
					scrollDragMode_ = ScrollDragMode::None;
					g_ImeCaretValid.store(false, std::memory_order_release);
					AnimateLinear(caretOpacityAnimation_, 0.0f, 0.08);
					caretTargetVisible_ = false;
					return;
				}
				PublishSharedTextStoreText();
				CalculateAndPublishImeCaretImmediate(ComputeVisualState());
				ensureCaretVisible_ = true;
				ResetCaretBlink();
			}

			void OnImeStart(HWND hwnd) override {
				std::unique_lock textLk(textMutex_);
				imeActive_ = true;
				imeWindow_ = hwnd;
				compositionAnchor_ = SelectionStart();
				compositionReplaceLength_ = HasSelection() ? SelectionLength() : 0;
				imeComposition_.clear();
				imeCursorPos_ = 0;
				PublishSharedTextStoreText();
				CalculateAndPublishImeCaretImmediate(ComputeVisualState());
				ResetCaretBlink();
			}

			void OnImeComposition(HWND hwnd, LPARAM lParam) override {
				// ---- 锁外：IMM32 读 ----
				std::wstring result;
				std::wstring composition;
				LONG cursorPos = 0;
				{
					HIMC ctx = ImmGetContext(hwnd);
					if (!ctx) return;
					if ((lParam & GCS_RESULTSTR) != 0) {
						const LONG bytes = ImmGetCompositionStringW(ctx, GCS_RESULTSTR, nullptr, 0);
						if (bytes > 0) {
							result.resize(static_cast<size_t>(bytes / sizeof(wchar_t)));
							ImmGetCompositionStringW(ctx, GCS_RESULTSTR, result.data(), bytes);
						}
					}
					if ((lParam & GCS_COMPSTR) != 0) {
						const LONG bytes = ImmGetCompositionStringW(ctx, GCS_COMPSTR, nullptr, 0);
						if (bytes > 0) {
							composition.resize(static_cast<size_t>(bytes / sizeof(wchar_t)));
							ImmGetCompositionStringW(ctx, GCS_COMPSTR, composition.data(), bytes);
						}
					}
					if ((lParam & GCS_CURSORPOS) != 0) {
						const LONG r = ImmGetCompositionStringW(ctx, GCS_CURSORPOS, nullptr, 0);
						if (r >= 0) cursorPos = static_cast<LONG>(r & 0xFFFF);
					}
					ImmReleaseContext(hwnd, ctx);
				}

				// ---- 锁内：纯内存 ----
				std::unique_lock textLk(textMutex_);
				if (!imeActive_) {
					imeActive_ = true;
					imeWindow_ = hwnd;
					compositionAnchor_ = SelectionStart();
					compositionReplaceLength_ = HasSelection() ? SelectionLength() : 0;
					imeComposition_.clear();
					imeCursorPos_ = 0;
					PublishSharedTextStoreText();
				}
				imeWindow_ = hwnd;
				if (!result.empty()) {
					ReplaceRange(compositionAnchor_, compositionReplaceLength_, result);
					imeComposition_.clear();
					imeActive_ = false;
					compositionReplaceLength_ = 0;
					PublishSharedTextStoreText();
				}
				else {
					imeComposition_ = std::move(composition);
					imeCursorPos_ = cursorPos;
					InvalidateTextLayoutState();
					MarkContentChanged();
					ensureCaretVisible_ = true;
					ResetCaretBlink();
				}
				CalculateAndPublishImeCaretImmediate(ComputeVisualState());
			}

			void OnImeEnd(HWND hwnd) override {
				std::unique_lock textLk(textMutex_);
				imeActive_ = false;
				imeComposition_.clear();
				compositionReplaceLength_ = 0;
				imeWindow_ = nullptr;
				PublishSharedTextStoreText();
				InvalidateTextLayoutState();
				MarkContentChanged();
				ResetCaretBlink();
			}

			void RefreshImeWindowPosition(HWND hwnd) override {
				std::unique_lock textLk(textMutex_);
				if (!focused_ || !hwnd) return;
				imeWindow_ = hwnd;
				CalculateAndPublishImeCaretImmediate(ComputeVisualState());
			}

			static constexpr LONG CandidateWindowUnderlineSpacingPx() noexcept {
				return 8L;
			}

			class ClippedTextRenderer final : public IDWriteTextRenderer {
				ULONG refCount_ = 1;
				ID2D1DeviceContext* context_ = nullptr;
				ID2D1Brush* brush_ = nullptr;
				float clipTop_ = 0.0f;
				float clipBottom_ = 0.0f;
			public:
				ClippedTextRenderer(ID2D1DeviceContext* ctx, ID2D1Brush* brush, float top, float bottom)
					: context_(ctx), brush_(brush), clipTop_(top), clipBottom_(bottom) {
				}

				IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
					if (!ppv) return E_INVALIDARG;
					if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWritePixelSnapping) || riid == __uuidof(IDWriteTextRenderer)) {
						*ppv = static_cast<IDWriteTextRenderer*>(this);
						AddRef();
						return S_OK;
					}
					*ppv = nullptr;
					return E_NOINTERFACE;
				}
				IFACEMETHODIMP_(ULONG) AddRef() override { return ++refCount_; }
				IFACEMETHODIMP_(ULONG) Release() override {
					ULONG r = --refCount_;
					if (!r) delete this;
					return r;
				}
				IFACEMETHODIMP IsPixelSnappingDisabled(void*, BOOL* disabled) override {
					*disabled = FALSE;
					return S_OK;
				}
				IFACEMETHODIMP GetCurrentTransform(void*, DWRITE_MATRIX* transform) override {
					D2D1_MATRIX_3X2_F m;
					context_->GetTransform(&m);
					transform->m11 = m._11; transform->m12 = m._12;
					transform->m21 = m._21; transform->m22 = m._22;
					transform->dx = m._31; transform->dy = m._32;
					return S_OK;
				}
				IFACEMETHODIMP GetPixelsPerDip(void*, FLOAT* pixelsPerDip) override {
					float dpiX, dpiY;
					context_->GetDpi(&dpiX, &dpiY);
					*pixelsPerDip = dpiX / 96.0f;
					return S_OK;
				}

				IFACEMETHODIMP DrawGlyphRun(
					void*,
					FLOAT baselineOriginX,
					FLOAT baselineOriginY,
					DWRITE_MEASURING_MODE measuringMode,
					const DWRITE_GLYPH_RUN* glyphRun,
					const DWRITE_GLYPH_RUN_DESCRIPTION*,
					IUnknown* clientDrawingEffect) override {

					if (baselineOriginY + 15.0f < clipTop_ || baselineOriginY - 30.0f > clipBottom_) {
						return S_OK;
					}

					ID2D1Brush* drawBrush = clientDrawingEffect ? static_cast<ID2D1Brush*>(clientDrawingEffect) : brush_;
					context_->DrawGlyphRun(D2D1::Point2F(baselineOriginX, baselineOriginY), glyphRun, drawBrush, measuringMode);
					return S_OK;
				}

				IFACEMETHODIMP DrawUnderline(void*, FLOAT, FLOAT, const DWRITE_UNDERLINE*, IUnknown*) override { return S_OK; }
				IFACEMETHODIMP DrawStrikethrough(void*, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH*, IUnknown*) override { return S_OK; }
				IFACEMETHODIMP DrawInlineObject(void*, FLOAT, FLOAT, IDWriteInlineObject*, BOOL, BOOL, IUnknown*) override { return S_OK; }
			};

		private:
			bool ShouldDeferCharToIme(wchar_t ch) const {
				if (!imeWindow_ || ch == L'\r' || ch == L'\n' || ch == L'\b' || ch == 0x7F) {
					return false;
				}
				if (!((ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z'))) {
					return false;
				}
				HIMC context = ImmGetContext(imeWindow_);
				if (!context) {
					return false;
				}
				DWORD conversion = 0;
				DWORD sentence = 0;
				const BOOL imeOpen = ImmGetOpenStatus(context);
				const BOOL hasConversion = ImmGetConversionStatus(context, &conversion, &sentence);
				ImmReleaseContext(imeWindow_, context);
				return imeOpen && hasConversion && ((conversion & IME_CMODE_NATIVE) != 0);
			}

			static constexpr float kScrollGutter = 18.0f;
			static constexpr float kSingleLineScrollGutter = 12.0f;

			enum class ScrollDragMode {
				None,
				Horizontal,
				Vertical,
			};

			struct VisualState {
				std::wstring_view renderText;
				D2D1_RECT_F box{ D2D1::RectF() };
				D2D1_RECT_F content{ D2D1::RectF() };
				IDWriteTextLayout* layout = nullptr;
				DWRITE_TEXT_METRICS metrics{};
				float maxScrollX = 0.0f;
				float maxScrollY = 0.0f;
				bool showHorizontalScroll = false;
				bool showVerticalScroll = false;
				bool renderHorizontalScroll = false;
				bool renderVerticalScroll = false;
				float horizontalOpacity = 0.0f;
				float verticalOpacity = 0.0f;
				ScrollbarState horizontalScroll{ ScrollOrientation::Horizontal };
				ScrollbarState verticalScroll{ ScrollOrientation::Vertical };
			};

			bool HasSelection() const { return caret_ != selectionAnchor_; }
			size_t SelectionStart() const { return (std::min)(caret_, selectionAnchor_); }
			size_t SelectionLength() const { return (std::max)(caret_, selectionAnchor_) - SelectionStart(); }
			D2D1_RECT_F TextBounds() const { return D2D1::RectF(bounds_.left, bounds_.top + 20.0f, bounds_.right, bounds_.bottom); }

			float MeasureMultilineContentHeight(IDWriteTextLayout* layout, const DWRITE_TEXT_METRICS& metrics) const {
				if (!layout) return 0.0f;
				return metrics.height;
			}

			VisualState ComputeVisualState() const {
				VisualState state;
				state.renderText = DisplayText();
				{
					const size_t limit = multiline_ ? MultilineLayoutLimit() : SingleLineLayoutLimit();
					if (limit > 0 && state.renderText.size() > limit) {
						const size_t total = state.renderText.size();
						const size_t caret = DisplayCaret();
						size_t start = 0;
						if (multiline_) {
							// 多行排版窗口由「滚动锚点」驱动：锚点是视口顶部对应的全文偏移。
							// 窗口只负责给 DWrite 一个可排版的分片，视口位置由 scrollAnchor_ 决定，
							// 这样滚动条映射的是全文而不是分片，量程不会随分片大小跳动。
							// 锚点落在分片中间区时不重新切分片，否则打字每按一键都要重建排版。
							const size_t lead = limit / 4;
							if (scrollAnchor_ >= total) scrollAnchor_ = total > 0 ? total - 1 : 0;
							start = multilineLayoutOffset_;
							if (start + limit > total) start = total - limit;
							if (start >= total) start = 0;
							if (scrollAnchor_ < start + lead || scrollAnchor_ + lead > start + limit) {
								start = (scrollAnchor_ > lead) ? (scrollAnchor_ - lead) : 0;
								if (start + limit > total) start = total - limit;
							}
							// 锚点必须留在分片内，避免滚动位置和可见分片脱节。
							if (scrollAnchor_ < start) start = (scrollAnchor_ > lead) ? (scrollAnchor_ - lead) : 0;
							if (scrollAnchor_ + 1 > start + limit) start = (scrollAnchor_ + 1 > limit) ? (scrollAnchor_ + 1 - limit) : 0;
						}
						else {
							start = (caret > limit / 2) ? (caret - limit / 2) : 0;
							if (start + limit > total) start = total - limit;
						}
						singleLineLayoutOffset_ = multiline_ ? 0 : start;
						multilineLayoutOffset_ = multiline_ ? start : 0;
						state.renderText = state.renderText.substr(start, limit);
					}
					else {
						singleLineLayoutOffset_ = 0;
						multilineLayoutOffset_ = 0;
					}
				}
				state.box = TextBounds();
				state.horizontalOpacity = multiline_ ? 0.0f : horizontalScrollVisibilityAnimation_.Value();
				state.verticalOpacity = multiline_ ? verticalScrollVisibilityAnimation_.Value() : 0.0f;

				state.content = multiline_
					? InflateRect(state.box, 12.0f)
					: D2D1::RectF(state.box.left + 12.0f, state.box.top + 6.0f, state.box.right - 12.0f, state.box.bottom - 6.0f);

				if (hasVerticalScroll_) {
					state.content.right -= kScrollGutter;
				}
				if (hasHorizontalScroll_) {
					state.content.bottom -= kSingleLineScrollGutter;
				}

				state.layout = CreateLayout(state.renderText, state.content);
				state.metrics = state.layout ? cachedTextLayoutMetrics_ : DWRITE_TEXT_METRICS{};

				if (multiline_) {
					const float viewH = state.content.bottom - state.content.top;
					// 滚动条是否存在只看「全文比视口长多少」，不看当前分片是否溢出：
					// 分片大小随滚动锚点变化，用分片判断会让滚动条、滚轮、拖拽在
					// 文档某些位置突然失效（表现为滚动卡住、拖不动）。
					const bool needsScroll = static_cast<float>(text_.size()) > VisibleCharsFor(viewH) + 1.0f;
					state.maxScrollY = needsScroll ? 1.0f : 0.0f;

					if (needsScroll != hasVerticalScroll_) {
						hasVerticalScroll_ = needsScroll;
						state.content = InflateRect(state.box, 12.0f);
						if (hasVerticalScroll_) state.content.right -= kScrollGutter;
						state.layout = CreateLayout(state.renderText, state.content);
						state.metrics = state.layout ? cachedTextLayoutMetrics_ : DWRITE_TEXT_METRICS{};
					}

					state.showVerticalScroll = hasVerticalScroll_;
					UpdateVerticalOverflowCue(state.showVerticalScroll, state.maxScrollY);
					state.renderVerticalScroll = state.showVerticalScroll || VerticalOverflowHintActive() || state.verticalOpacity > 0.01f;
					if (state.renderVerticalScroll) {
						state.verticalScroll = MakeVerticalScrollState(state.box, (std::max)(1.0f, state.maxScrollY), state.content.bottom - state.content.top);
						lastVerticalScrollTrack_ = state.verticalScroll.TrackBounds();
					}
				}
				else {
					float contentWidth = MeasureSingleLineContentWidth(state.renderText);
					state.maxScrollX = (std::max)(0.0f, contentWidth - (state.content.right - state.content.left) + 8.0f);
					const bool needsScroll = state.maxScrollX > 0.5f;

					if (needsScroll != hasHorizontalScroll_) {
						hasHorizontalScroll_ = needsScroll;
						state.content = D2D1::RectF(state.box.left + 12.0f, state.box.top + 6.0f, state.box.right - 12.0f, state.box.bottom - 6.0f);
						if (hasHorizontalScroll_) state.content.bottom -= kSingleLineScrollGutter;
						state.layout = CreateLayout(state.renderText, state.content);
						state.metrics = state.layout ? cachedTextLayoutMetrics_ : DWRITE_TEXT_METRICS{};
						state.maxScrollX = (std::max)(0.0f, MeasureSingleLineContentWidth(state.renderText) - (state.content.right - state.content.left) + 8.0f);
					}

					state.showHorizontalScroll = hasHorizontalScroll_;
					UpdateHorizontalOverflowCue(state.showHorizontalScroll, state.maxScrollX);
					state.renderHorizontalScroll = state.showHorizontalScroll || HorizontalOverflowHintActive() || state.horizontalOpacity > 0.01f;
					if (state.renderHorizontalScroll) {
						state.horizontalScroll = MakeHorizontalScrollState(state.box, (std::max)(1.0f, state.maxScrollX), state.content.right - state.content.left);
						lastHorizontalScrollTrack_ = state.horizontalScroll.TrackBounds();
					}
				}

				return state;
			}

			// 内容坐标系：原点 (0,0) 对应 renderText 的第一个 glyph 的 layout 起点
			// 由外层 Render 用 SetTransform(Translation(origin)) 映射到视口
			// 【R12】只画 glyph。不画 Chrome / 选区 / 下划线 / 滚动条 / 光标。
			void RenderContentLayer(ID2D1DeviceContext* context, const VisualState& visual) {
				if (!context || !visual.layout || visual.renderText.empty()) {
					return;
				}
				if (multiline_) {
					auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary,
						styleOverride_ ? textStyle_->color : textColor_);
					const float contentHeight = (std::max)(visual.metrics.height, detail::kLineHeight);
					ClippedTextRenderer renderer(context, brush, 0.0f, contentHeight);
					visual.layout->Draw(nullptr, &renderer, 0.0f, 0.0f);
				}
				else {
					const float textHeight = (std::max)(detail::kLineHeight + 2.0f, visual.metrics.height);
					const float textWidth = MeasureSingleLineContentWidth(visual.renderText) + 24.0f;
					const D2D1_RECT_F textRect = D2D1::RectF(0.0f, 0.0f, textWidth, textHeight);
					context->DrawTextW(visual.renderText.data(),
						static_cast<UINT32>(visual.renderText.size()),
						format_.Get(), textRect,
						PrepareSharedBrush(context, SharedBrushSlot::Tertiary,
							styleOverride_ ? textStyle_->color : textColor_),
						D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
				}
			}

			// 视口层：每帧画。标签 + 框 + 边框。
			void DrawChrome(ID2D1DeviceContext* context, const VisualState&) {
				const D2D1_RECT_F labelRect = D2D1::RectF(bounds_.left, bounds_.top, bounds_.right, bounds_.top + 18.0f);
				auto* labelLayout = labelLayoutCache_.GetOrCreate(
					dwriteFactory_.Get(), format_.Get(), label_,
					labelRect.right - labelRect.left, labelRect.bottom - labelRect.top,
					labelStyleOverride_ ? &labelStyle_.Get() : nullptr);
				if (labelLayout) {
					context->DrawTextLayout(D2D1::Point2F(labelRect.left, labelRect.top),
						labelLayout,
						PrepareSharedBrush(context, SharedBrushSlot::Secondary,
							labelStyleOverride_ ? labelStyle_->color : mutedColor_),
						D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}

				// ---- 框 + 边框 ----
				D2D1_RECT_F box = TextBounds();
				if (focused_) {
					context->FillRoundedRectangle(
						D2D1::RoundedRect(
							D2D1::RectF(box.left - 1.0f, box.top - 1.0f,
								box.right + 1.0f, box.bottom + 1.0f),
							12.0f, 12.0f),
						PrepareSharedBrush(context, SharedBrushSlot::Primary, selectionColor_, 0.12f));
				}
				context->FillRoundedRectangle(
					D2D1::RoundedRect(box, 12.0f, 12.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				context->DrawRoundedRectangle(
					D2D1::RoundedRect(box, 12.0f, 12.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_,
						0.58f + FocusProgress() * 0.42f),
					focused_ ? 1.8f : 1.0f);
			}

			// 视口层：每帧画。placeholder 只在无文本时出现。
			void DrawPlaceholder(ID2D1DeviceContext* context, const VisualState& visual) {
				D2D1_RECT_F placeholderRect = visual.content;
				if (!multiline_) {
					const float textHeight = detail::kLineHeight + 2.0f;
					const float top = visual.content.top
						+ (std::max)(0.0f, std::floor(((visual.content.bottom - visual.content.top) - textHeight) * 0.5f));
					placeholderRect = D2D1::RectF(visual.content.left, top,
						visual.content.right, top + textHeight);
				}
				context->DrawTextW(placeholder_.c_str(), static_cast<UINT32>(placeholder_.size()),
					format_.Get(), placeholderRect,
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, mutedColor_));
			}

			// 覆盖层：每帧画。滚动条几何由 VisualState 提供，透明度由视图动画驱动。
			void DrawScrollbars(ID2D1DeviceContext* context,
				const VisualState& visual,
				float hOpacity,
				float vOpacity) {
				if (visual.renderHorizontalScroll) {
					const auto& hs = visual.horizontalScroll;
					const float hExt = hs.contentExtent > 0.01f ? hs.contentExtent : 1.0f;
					const float hVp = hs.viewport.right - hs.viewport.left;
					hScrollBar_.bounds = hs.viewport;
					hScrollBar_.SetPageSize((std::clamp)(hVp / hExt, 0.05f, 1.0f));
					hScrollBar_.SetInset(hs.inset);
					hScrollBar_.SetEdgePadding(hs.edgePadding);
					hScrollBar_.SetVisibilityOpacity(hOpacity);
					hScrollBar_.SetExternalState(hs.hovered, hs.dragging);
					hScrollBar_.ApplyExternalValue(
						hs.MaxOffset() > 0.01f ? hs.offset / hs.MaxOffset() : 0.0f);
					hScrollBar_.Render(context);
				}
				if (multiline_) {
					const bool forceVerticalCue = VerticalOverflowHintActive();
					if (visual.renderVerticalScroll || forceVerticalCue) {
						auto vScroll = visual.verticalScroll;
						float effectiveVerticalOpacity = vOpacity;
						if (forceVerticalCue && effectiveVerticalOpacity < 0.01f) {
							effectiveVerticalOpacity = 1.0f;
						}
						const float vExt = vScroll.contentExtent > 0.01f ? vScroll.contentExtent : 1.0f;
						const float vVp = vScroll.viewport.bottom - vScroll.viewport.top;
						vScrollBar_.bounds = vScroll.viewport;
						vScrollBar_.SetPageSize((std::clamp)(vVp / vExt, 0.05f, 1.0f));
						vScrollBar_.SetInset(vScroll.inset);
						vScrollBar_.SetEdgePadding(vScroll.edgePadding);
						vScrollBar_.SetVisibilityOpacity(effectiveVerticalOpacity);
						vScrollBar_.SetExternalState(vScroll.hovered, vScroll.dragging);
						vScrollBar_.ApplyExternalValue(vScroll.MaxOffset() > 0.01f
							? vScroll.offset / vScroll.MaxOffset() : 0.0f);
						vScrollBar_.Render(context);
					}
				}
			}

			void UpdateScrollbarVisibilityAnimations(const VisualState& visual) {
				const bool horizontalVisible = visual.renderHorizontalScroll && (horizontalScrollHovered_ || scrollDragMode_ == ScrollDragMode::Horizontal || HorizontalScrollRevealActive() || hovered_);
				const bool verticalVisible = visual.renderVerticalScroll && (verticalScrollHovered_ || scrollDragMode_ == ScrollDragMode::Vertical || VerticalScrollRevealActive() || hovered_);
				if (!multiline_) {
					if (horizontalVisible != horizontalScrollVisibleTarget_) {
						horizontalScrollVisibleTarget_ = horizontalVisible;
						AnimateLinear(horizontalScrollVisibilityAnimation_, horizontalVisible ? 1.0f : 0.0f, 0.16);
					}
				}
				if (multiline_) {
					if (verticalVisible != verticalScrollVisibleTarget_) {
						verticalScrollVisibleTarget_ = verticalVisible;
						AnimateLinear(verticalScrollVisibilityAnimation_, verticalVisible ? 1.0f : 0.0f, 0.16);
					}
				}
			}

			bool HorizontalOverflowHintActive() const { return horizontalHintMaxScroll_ > 0.5f && HorizontalScrollRevealActive(); }
			bool VerticalOverflowHintActive() const { return verticalHintMaxScroll_ > 0.5f && VerticalScrollRevealActive(); }

			void UpdateHorizontalOverflowCue(bool overflowing, float maxScroll) const {
				if (overflowing) lastHorizontalMaxScroll_ = maxScroll;
				if (overflowing != previousHorizontalOverflow_) {
					horizontalHintMaxScroll_ = overflowing ? maxScroll : lastHorizontalMaxScroll_;
					TouchHorizontalScrollReveal();
					previousHorizontalOverflow_ = overflowing;
				}
				else if (overflowing) {
					horizontalHintMaxScroll_ = maxScroll;
				}
			}

			void UpdateVerticalOverflowCue(bool overflowing, float maxScroll) const {
				if (overflowing) lastVerticalMaxScroll_ = maxScroll;
				if (overflowing != previousVerticalOverflow_) {
					verticalHintMaxScroll_ = overflowing ? maxScroll : lastVerticalMaxScroll_;
					TouchVerticalScrollReveal();
					previousVerticalOverflow_ = overflowing;
				}
				else if (overflowing) {
					verticalHintMaxScroll_ = maxScroll;
				}
			}

			bool HorizontalScrollRevealActive() const { return horizontalScrollRevealUntil_ > std::chrono::steady_clock::now(); }
			bool VerticalScrollRevealActive() const { return verticalScrollRevealUntil_ > std::chrono::steady_clock::now(); }

			void TouchHorizontalScrollReveal() const {
				horizontalScrollRevealUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(650);
			}

			void TouchVerticalScrollReveal() const {
				verticalScrollRevealUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(650);
			}

			size_t SingleLineLayoutLimit() const {
				const float visibleW = (std::max)(1.0f, bounds_.right - bounds_.left);
				const size_t visibleChars = static_cast<size_t>(visibleW / 4.0f) + 1;
				const size_t window = visibleChars * 3;
				return (std::clamp)(window, size_t(512), size_t(8192));
			}

			// 多行的大文本窗口：可见行数 × 每行估算字符数 × 3，夹在 [16K, 64K]。
			// 超过此长度时只把光标附近的一段交给 DWrite 布局，避免在数百万字符上
			// 反复做全文排版（单次全文 CreateTextLayout 在 Debug 下可达数秒）。
			size_t MultilineLayoutLimit() const {
				const float visibleH = (std::max)(1.0f, bounds_.bottom - bounds_.top);
				const size_t visibleLines = static_cast<size_t>(visibleH / detail::kLineHeight) + 1;
				const size_t visibleChars = (std::max)(visibleLines, size_t(8)) * 80;
				// 分片只承担「给 DWrite 一段可排版文本」，能滚多远由滚动锚点决定，
				// 所以分片不必再为滚动范围放宽。越小，重排和重录内容层越便宜。
				return (std::clamp)(visibleChars * 2, size_t(1024), size_t(2048));
			}

			size_t SingleLineBlinkDisableThreshold() const {
				return size_t(1024);
			}

			// 返回引用：调用者必须已持 textMutex_
			const std::wstring& DisplayText() const { return text_; }
			size_t DisplayCaret() const { return caret_; }

			size_t LayoutOffset() const { return multiline_ ? multilineLayoutOffset_ : singleLineLayoutOffset_; }

			size_t LayoutCaret() const {
				const size_t c = DisplayCaret();
				const size_t offset = LayoutOffset();
				if (offset == 0) return c;
				return (c >= offset) ? (c - offset) : 0;
			}

			IDWriteTextLayout* CreateLayout(std::wstring_view renderText, const D2D1_RECT_F& content) const {
				if (!multiline_ && renderText.size() > SingleLineLayoutLimit()) {
					renderText = renderText.substr(0, SingleLineLayoutLimit());
				}
				const float width = multiline_ ? (content.right - content.left) : (std::max)(content.right - content.left, MeasureSingleLineContentWidth(renderText) + 24.0f);
				const float height = multiline_ ? 1000000.0f : (content.bottom - content.top);
				const auto wrapping = multiline_ ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP;
				const bool hasOverride = styleOverride_;
				auto rectEqual = [](const D2D1_RECT_F& lhs, const D2D1_RECT_F& rhs) {
					return detail::NearlyEqual(lhs.left, rhs.left, 0.01f)
						&& detail::NearlyEqual(lhs.top, rhs.top, 0.01f)
						&& detail::NearlyEqual(lhs.right, rhs.right, 0.01f)
						&& detail::NearlyEqual(lhs.bottom, rhs.bottom, 0.01f);
					};
				const bool layoutMatches = cachedTextLayoutValid_
					&& cachedLayoutTextVersion_ == textVersion_
					&& cachedLayoutText_.size() == renderText.size()
					&& std::equal(cachedLayoutText_.begin(), cachedLayoutText_.end(), renderText.begin())
					&& rectEqual(cachedLayoutContentRect_, content)
					&& detail::NearlyEqual(cachedLayoutWidth_, width, 0.01f)
					&& detail::NearlyEqual(cachedLayoutHeight_, height, 0.01f)
					&& cachedLayoutWrapping_ == wrapping
					&& cachedLayoutHasStyleOverride_ == hasOverride
					&& (!hasOverride || detail::TextStyleEqual(cachedLayoutStyle_, textStyle_))
					&& detail::StyledRangesEqual(cachedLayoutRanges_, styledRanges_);
				if (!layoutMatches) {
					cachedTextLayout_ = contentLayoutCache_.GetOrCreate(dwriteFactory_.Get(), format_.Get(), renderText, width, height, hasOverride ? &textStyle_.Get() : nullptr, styledRanges_, wrapping);
					cachedLayoutTextVersion_ = textVersion_;
					cachedLayoutText_.assign(renderText.begin(), renderText.end());
					cachedLayoutContentRect_ = content;
					cachedLayoutWidth_ = width;
					cachedLayoutHeight_ = height;
					cachedLayoutWrapping_ = wrapping;
					cachedLayoutHasStyleOverride_ = hasOverride;
					cachedLayoutStyle_ = textStyle_;
					cachedLayoutRanges_ = styledRanges_;
					cachedTextLayoutMetrics_ = {};
					if (cachedTextLayout_) {
						cachedTextLayout_->GetMetrics(&cachedTextLayoutMetrics_);
					}
					cachedTextLayoutValid_ = true;
				}
				return cachedTextLayout_;
			}

			float MeasureSingleLineContentWidth(std::wstring_view renderText) const {
				const size_t kMaxMeasure = SingleLineLayoutLimit();
				if (renderText.size() > kMaxMeasure) {
					renderText = renderText.substr(0, kMaxMeasure);
				}
				if (multiline_) return 0.0f;
				const bool hasOverride = styleOverride_;
				const bool cacheHit = cachedSingleLineWidthValid_
					&& cachedSingleLineText_ == renderText
					&& cachedSingleLineHasStyleOverride_ == hasOverride
					&& (!hasOverride || detail::TextStyleEqual(cachedSingleLineStyle_, textStyle_));
				if (!cacheHit) {
					const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), renderText, hasOverride ? &textStyle_.Get() : nullptr, DWRITE_WORD_WRAPPING_NO_WRAP);
					cachedSingleLineText_.assign(renderText.begin(), renderText.end());
					cachedSingleLineHasStyleOverride_ = hasOverride;
					cachedSingleLineStyle_ = textStyle_;
					cachedSingleLineWidth_ = (std::max)(1.0f, metrics.widthIncludingTrailingWhitespace + 2.0f);
					cachedSingleLineWidthValid_ = true;
				}
				return cachedSingleLineWidth_;
			}

			void InvalidateTextLayoutState() {
				cachedTextLayoutValid_ = false;
				cachedSingleLineWidthValid_ = false;
				MarkSelectionMetricsDirty();
			}

			void MarkSelectionMetricsDirty() const {
				selectionMetricsDirty_ = true;
			}

			void ShiftStyledRanges(size_t start, ptrdiff_t delta, size_t removedLength = 0) {
				if (styledRanges_.empty()) return;
				std::vector<StyledTextRange> updated;
				updated.reserve(styledRanges_.size());
				for (auto range : styledRanges_) {
					const size_t rangeEnd = range.start + range.length;
					if (removedLength > 0 && rangeEnd <= start) {
						updated.push_back(range);
						continue;
					}
					if (removedLength > 0 && range.start >= start + removedLength) {
						range.start = static_cast<size_t>(static_cast<ptrdiff_t>(range.start) + delta);
						updated.push_back(range);
						continue;
					}
					if (removedLength > 0) {
						const size_t newStart = range.start < start ? range.start : start;
						const size_t preservedPrefix = range.start < start ? start - range.start : 0;
						const size_t preservedSuffix = rangeEnd > start + removedLength ? rangeEnd - (start + removedLength) : 0;
						range.start = newStart;
						range.length = preservedPrefix + preservedSuffix;
						if (range.length > 0) updated.push_back(range);
						continue;
					}
					if (range.start >= start) {
						range.start = static_cast<size_t>(static_cast<ptrdiff_t>(range.start) + delta);
					}
					else if (rangeEnd > start) {
						range.length = static_cast<size_t>(static_cast<ptrdiff_t>(range.length) + delta);
					}
					updated.push_back(range);
				}
				styledRanges_ = std::move(updated);
			}

			void DrawSelection(ID2D1DeviceContext* context, IDWriteTextLayout* layout, D2D1_POINT_2F origin, const D2D1_RECT_F& viewportClip, ID2D1SolidColorBrush* selectionBrush) {
				if (!layout || imeActive_ || !HasSelection()) return;
				const size_t offset = LayoutOffset();
				const size_t textLength = DisplayText().size();
				const size_t windowStart = offset;
				const size_t windowSize = offset > 0
					? (multiline_ ? MultilineLayoutLimit() : SingleLineLayoutLimit())
					: textLength;
				const size_t windowEnd = windowStart + (std::min)(windowSize, textLength - (std::min)(windowStart, textLength));
				size_t absStart = (std::min)(SelectionStart(), textLength);
				size_t absEnd = absStart + (std::min)(SelectionLength(), textLength - absStart);
				if (absEnd <= windowStart || absStart >= windowEnd) {
					cachedSelectionMetrics_.clear();
					selectionMetricsDirty_ = true;
					return;
				}
				absStart = (std::max)(absStart, windowStart);
				absEnd = (std::min)(absEnd, windowEnd);
				const size_t start = absStart - windowStart;
				const size_t length = absEnd - absStart;
				if (length == 0) {
					cachedSelectionMetrics_.clear();
					selectionMetricsDirty_ = true;
					return;
				}
				if (selectionMetricsDirty_
					|| cachedSelectionLayout_ != layout
					|| start != cachedSelectionStart_
					|| length != cachedSelectionLength_) {
					cachedSelectionMetrics_.clear();
					UINT32 actualCount = 0;
					HRESULT hr = layout->HitTestTextRange(static_cast<UINT32>(start), static_cast<UINT32>(length), 0.0f, 0.0f, nullptr, 0, &actualCount);
					if (FAILED(hr) && hr != E_NOT_SUFFICIENT_BUFFER && hr != HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)) return;
					if (actualCount > 0) {
						cachedSelectionMetrics_.resize(actualCount);
						hr = layout->HitTestTextRange(static_cast<UINT32>(start), static_cast<UINT32>(length), 0.0f, 0.0f, cachedSelectionMetrics_.data(), actualCount, &actualCount);
						if (FAILED(hr)) {
							cachedSelectionMetrics_.clear();
							return;
						}
						cachedSelectionMetrics_.resize(actualCount);
					}
					cachedSelectionLayout_ = layout;
					cachedSelectionStart_ = start;
					cachedSelectionLength_ = length;
					selectionMetricsDirty_ = false;
				}

				selectionBrush->SetOpacity(0.18f + FocusProgress() * 0.18f);
				const float clipTop = viewportClip.top;
				const float clipBottom = viewportClip.bottom;
				for (const auto& metric : cachedSelectionMetrics_) {
					const float rTop = origin.y + metric.top;
					const float rBottom = rTop + metric.height;
					if (rBottom < clipTop || rTop > clipBottom) continue;
					context->FillRectangle(D2D1::RectF(origin.x + metric.left, rTop, origin.x + metric.left + metric.width, rBottom), selectionBrush);
				}
			}

			void DrawImeUnderline(ID2D1DeviceContext* context, IDWriteTextLayout* layout, D2D1_POINT_2F origin, const D2D1_RECT_F& viewportClip, ID2D1SolidColorBrush* outlineBrush) {
				if (!layout || !tsfCompActive_ || tsfCompEnd_ <= tsfCompStart_) return;
				const size_t offset = LayoutOffset();
				const size_t windowSize = offset > 0
					? (multiline_ ? MultilineLayoutLimit() : SingleLineLayoutLimit())
					: text_.size();
				const size_t windowEnd = (std::min)(offset + (std::min)(windowSize, text_.size()), text_.size());
				size_t absStart = (std::max)((std::min)(tsfCompStart_, text_.size()), offset);
				size_t absEnd = (std::min)(tsfCompEnd_, windowEnd);
				if (absEnd <= absStart) return;
				const UINT32 start = static_cast<UINT32>(absStart - offset);
				const UINT32 length = static_cast<UINT32>(absEnd - absStart);
				if (length == 0) return;

				UINT32 actualCount = 0;
				HRESULT hr = layout->HitTestTextRange(start, length, 0.0f, 0.0f, nullptr, 0, &actualCount);
				if (FAILED(hr) && hr != E_NOT_SUFFICIENT_BUFFER && hr != HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)) return;
				if (actualCount == 0) return;

				std::vector<DWRITE_HIT_TEST_METRICS> metrics(actualCount);
				hr = layout->HitTestTextRange(start, length, 0.0f, 0.0f, metrics.data(), actualCount, &actualCount);
				if (FAILED(hr)) return;
				metrics.resize(actualCount);
				for (const auto& metric : metrics) {
					const float lineY = origin.y + metric.top + metric.height + 1.0f;
					if (lineY < viewportClip.top || lineY > viewportClip.bottom) continue;
					context->DrawLine(D2D1::Point2F(origin.x + metric.left, lineY), D2D1::Point2F(origin.x + metric.left + metric.width, lineY), outlineBrush, 1.0f);
				}
			}

			void DrawCaret(ID2D1DeviceContext* context, IDWriteTextLayout* layout, D2D1_POINT_2F origin, const D2D1_COLOR_F& caretColor, float opacity) {
				FLOAT x = origin.x;
				FLOAT y = origin.y;
				DWRITE_HIT_TEST_METRICS metrics{};
				if (!layout || FAILED(layout->HitTestTextPosition(static_cast<UINT32>(LayoutCaret()), FALSE, &x, &y, &metrics))) {
					metrics.height = multiline_ ? 18.0f : detail::kLineHeight;
					x = origin.x + 1.0f;
					y = origin.y + 2.0f;
				}
				else {
					x += origin.x;
					y += origin.y;
				}
				auto* caretBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, caretColor, opacity);
				if (caretBrush) {
					context->FillRectangle(D2D1::RectF(x, y, x + 1.0f, y + (std::max)(metrics.height, 18.0f)), caretBrush);
				}
			}

			void SyncScrollOffsets(IDWriteTextLayout* layout, const D2D1_RECT_F& content) {
				if (!multiline_ && singleLineLayoutOffset_ > 0) {
					FLOAT cx = 0.0f, cy = 0.0f;
					DWRITE_HIT_TEST_METRICS cm{};
					if (layout && SUCCEEDED(layout->HitTestTextPosition(
						static_cast<UINT32>(LayoutCaret()), FALSE, &cx, &cy, &cm))) {
						const float visibleW = (std::max)(1.0f, content.right - content.left);
						DWRITE_TEXT_METRICS tm{};
						layout->GetMetrics(&tm);
						const float windowW = (std::max)(visibleW,
							tm.widthIncludingTrailingWhitespace + 8.0f);
						if (cx < scrollX_ + 4.0f) {
							scrollX_ = (std::max)(0.0f, cx - 4.0f);
						}
						else if (cx + 2.0f > scrollX_ + visibleW - 4.0f) {
							scrollX_ = (std::min)(
								(std::max)(0.0f, windowW - visibleW),
								cx + 2.0f - visibleW + 4.0f);
						}
					}
					ensureCaretVisible_ = false;
					return;
				}
				if (!layout) return;
				const float previousScrollX = scrollX_;
				const float previousScrollY = scrollY_;
				DWRITE_TEXT_METRICS textMetrics{};
				layout->GetMetrics(&textMetrics);
				const float visibleWidth = (std::max)(1.0f, content.right - content.left);
				const float visibleHeight = (std::max)(1.0f, content.bottom - content.top);
				if (multiline_) {
					// 视口偏移由滚动锚点在分片里的 y 决定；滚动条映射的是全文偏移，
					// 所以分片大小变化不会改变滚动条量程。
					const size_t windowStart = multilineLayoutOffset_;
					const size_t anchorLocal = (scrollAnchor_ > windowStart) ? (scrollAnchor_ - windowStart) : 0;
					FLOAT anchorX = 0.0f;
					FLOAT anchorY = 0.0f;
					DWRITE_HIT_TEST_METRICS anchorMetrics{};
					if (SUCCEEDED(layout->HitTestTextPosition(
						static_cast<UINT32>(anchorLocal), FALSE, &anchorX, &anchorY, &anchorMetrics))) {
						scrollY_ = anchorY;
					}
					// 末尾留一行空白：否则滚到文档末尾时最后一行刚好压在裁切边上，
					// 表现为「最后一行被切掉一半、光标压在框外」。
					const float maxScrollY = (std::max)(0.0f, textMetrics.height + EstimateLineHeight() - visibleHeight);
					scrollY_ = (std::clamp)(scrollY_, 0.0f, maxScrollY);
					if (ensureCaretVisible_) {
						// 光标不在视口内时只挪锚点，下一帧按新锚点重新切分片。
						FLOAT caretX = 0.0f;
						FLOAT caretY = 0.0f;
						DWRITE_HIT_TEST_METRICS caretMetrics{};
						if (SUCCEEDED(layout->HitTestTextPosition(static_cast<UINT32>(LayoutCaret()), FALSE, &caretX, &caretY, &caretMetrics))) {
							if (caretY < scrollY_ + 1.0f) {
								scrollAnchor_ = (caret_ > 0) ? (caret_ - 1) : 0;
								MarkCacheDirty();
							}
							else if (caretY + caretMetrics.height > scrollY_ + visibleHeight - 1.0f) {
								scrollAnchor_ = caret_;
								MarkCacheDirty();
							}
						}
						ensureCaretVisible_ = false;
					}
					if (!NearlyEqual(previousScrollY, scrollY_, 0.001f)) {
						MarkCacheDirty();
					}
					return;
				}
				const float contentWidth = MeasureSingleLineContentWidth(DisplayText());
				const float maxScrollX = (std::max)(0.0f, contentWidth - visibleWidth + 8.0f);
				scrollX_ = (std::clamp)(scrollX_, 0.0f, maxScrollX);
				if (!ensureCaretVisible_) return;

				FLOAT caretX = 0.0f;
				FLOAT caretY = 0.0f;
				DWRITE_HIT_TEST_METRICS caretMetrics{};
				if (SUCCEEDED(layout->HitTestTextPosition(static_cast<UINT32>(LayoutCaret()), FALSE, &caretX, &caretY, &caretMetrics))) {
					if (caretX < scrollX_ + 4.0f) {
						scrollX_ = (std::max)(0.0f, caretX - 4.0f);
					}
					else if (caretX + 2.0f > scrollX_ + visibleWidth - 4.0f) {
						scrollX_ = (std::min)(maxScrollX, caretX + 2.0f - visibleWidth + 4.0f);
					}
				}
				scrollX_ = (std::clamp)(scrollX_, 0.0f, maxScrollX);
				if (!NearlyEqual(previousScrollX, scrollX_, 0.001f)) {
					MarkCacheDirty();
				}
				ensureCaretVisible_ = false;
			}

			ScrollbarState MakeHorizontalScrollState(const D2D1_RECT_F& box, float maxScrollX, float) const {
				ScrollbarState state{ ScrollOrientation::Horizontal };
				state.viewport = box;
				state.contentExtent = (box.right - box.left) + (std::max)(0.0f, maxScrollX);
				state.offset = scrollX_;
				state.inset = 12.0f;
				state.edgePadding = 2.0f;
				state.hovered = horizontalScrollHovered_ || scrollDragMode_ == ScrollDragMode::Horizontal;
				state.dragging = scrollDragMode_ == ScrollDragMode::Horizontal;
				return state;
			}

			// 多行滚动条用「等效像素」作量程：以视口能容纳的字符数为基准换算，
			// 这样排版分片在打字(1.5k)与空闲(16k)之间切换时，滚动条比例保持不变。
			float EstimateCharsPerLine() const {
				const float fontSize = (std::max)(8.0f, format_ ? format_->GetFontSize() : 16.0f);
				const float innerWidth = (std::max)(1.0f, bounds_.right - bounds_.left - 24.0f);
				return (std::max)(4.0f, innerWidth / fontSize);
			}

			float EstimateLineHeight() const {
				const float fontSize = (std::max)(8.0f, format_ ? format_->GetFontSize() : 16.0f);
				return (std::max)(10.0f, fontSize * 1.45f);
			}

			float VisibleCharsFor(float viewportPx) const {
				const float lines = (std::max)(1.0f, viewportPx / EstimateLineHeight());
				return (std::max)(1.0f, lines * EstimateCharsPerLine());
			}

			// 滚动条偏移（等效像素）换回全文锚点：滚动条拖到哪，视口顶部就挪到哪。
			size_t AnchorForScrollOffset(float offsetPx, float viewportPx) const {
				const size_t total = text_.size();
				if (total == 0) return 0;
				const float visibleChars = VisibleCharsFor(viewportPx);
				const float anchor = offsetPx * visibleChars / (std::max)(1.0f, viewportPx);
				const float clamped = (std::clamp)(anchor, 0.0f, static_cast<float>(total - 1));
				return static_cast<size_t>(clamped);
			}

			ScrollbarState MakeVerticalScrollState(const D2D1_RECT_F& box, float maxScrollY, float) const {
				ScrollbarState state{ ScrollOrientation::Vertical };
				state.viewport = box;
				if (multiline_) {
					const float viewportPx = (std::max)(1.0f, box.bottom - box.top);
					const float visibleChars = VisibleCharsFor(viewportPx);
					const float totalChars = static_cast<float>((std::max)(text_.size(), size_t(1)));
					state.contentExtent = viewportPx * (totalChars / visibleChars);
					const float maxOffset = (std::max)(0.0f, state.contentExtent - viewportPx);
					const float anchorOffset = viewportPx * (static_cast<float>(scrollAnchor_) / visibleChars);
					state.offset = (std::max)(0.0f, (std::min)(maxOffset, anchorOffset));
				}
				else {
					state.contentExtent = (box.bottom - box.top) + (std::max)(0.0f, maxScrollY);
					state.offset = scrollY_;
				}
				state.inset = 12.0f;
				state.edgePadding = 2.0f;
				state.hovered = verticalScrollHovered_ || scrollDragMode_ == ScrollDragMode::Vertical;
				state.dragging = scrollDragMode_ == ScrollDragMode::Vertical;
				return state;
			}

			void UpdateCaretBlink() {
				if (!focused_) return;
				const auto now = std::chrono::steady_clock::now();
				if (now >= nextCaretBlinkToggle_) {
					caretTargetVisible_ = !caretTargetVisible_;
					AnimateLinear(caretOpacityAnimation_, caretTargetVisible_ ? 1.0f : 0.0f, 0.12);
					nextCaretBlinkToggle_ = now + std::chrono::milliseconds(530);
				}
			}

			void ResetCaretBlink() {
				caretTargetVisible_ = true;
				AnimateLinear(caretOpacityAnimation_, 1.0f, 0.06);
				nextCaretBlinkToggle_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(700);
			}

			size_t HitTestText(D2D1_POINT_2F point) const {
				// 用上一帧真正绘制出来的窗口与滚动位置做命中，而不是重新算一次视觉状态：
				// 重算会顺带滑动排版窗口，命中结果就和屏幕对不上，表现为"点同一处视图乱跳"。
				const bool useHandle = handleVisual_.layout != nullptr && handleVersion_ == textVersion_;
				VisualState fresh{};
				IDWriteTextLayout* layout = nullptr;
				D2D1_RECT_F content{};
				DWRITE_TEXT_METRICS metricsForHeight{};
				float scrollX = scrollX_;
				float scrollY = scrollY_;
				size_t offset = LayoutOffset();
				if (useHandle) {
					layout = handleVisual_.layout;
					content = handleVisual_.content;
					metricsForHeight = handleVisual_.metrics;
					scrollX = handleScrollX_;
					scrollY = handleScrollY_;
					offset = handleOffset_;
				}
				else {
					fresh = ComputeVisualState();
					layout = fresh.layout;
					content = fresh.content;
					metricsForHeight = fresh.metrics;
				}
				if (!layout) return text_.size();
				BOOL trailing = FALSE;
				BOOL inside = FALSE;
				DWRITE_HIT_TEST_METRICS metrics{};
				float originY = content.top - scrollY;
				if (!multiline_) {
					const float visibleHeight = (std::max)(1.0f, content.bottom - content.top);
					const float textHeight = (std::max)(metricsForHeight.height, detail::kLineHeight);
					originY = content.top + (std::max)(0.0f, std::floor((visibleHeight - textHeight) * 0.5f)) - scrollY;
				}
				const float localX = point.x - content.left + scrollX;
				const float localY = point.y - originY;
				if (FAILED(layout->HitTestPoint(localX, localY, &trailing, &inside, &metrics))) {
					return text_.size();
				}
				size_t index = metrics.textPosition + (trailing ? metrics.length : 0);
				index += offset;
				return (std::min)(index, text_.size());
			}

			bool DeleteSelection() {
				if (!HasSelection()) return false;
				const size_t start = SelectionStart();
				ShiftStyledRanges(start, -static_cast<ptrdiff_t>(SelectionLength()), SelectionLength());
				RecordEdit(start, std::wstring_view(text_).substr(start, SelectionLength()), {}, caret_);
				text_.erase(start, SelectionLength());
				lastEditAt_ = std::chrono::steady_clock::now();
				caret_ = start;
				selectionAnchor_ = start;
				++textVersion_;
				MarkSelectionMetricsDirty();
				ensureCaretVisible_ = true;
				NotifyChanged();
				return true;
			}

			// 差分撤销：只记 (起点, 被删内容, 插入内容)，不存全文快照。
			// 117 万字符的文档里，全文快照每按一个键就是 2MB 以上。
			struct EditRecord {
				size_t start = 0;
				std::wstring removed;
				std::wstring inserted;
				size_t caretBefore = 0;
			};

			void RecordEdit(size_t start, std::wstring_view removed, std::wstring_view inserted, size_t caretBefore) {
				// 把原内容替换成同样的内容（合成结束时 TSF 常这样补一枪）不是可撤销的编辑，
				// 否则第一次 Ctrl+Z 会空转一次。
				if (removed == inserted) {
					return;
				}
				EditRecord record;
				record.start = start;
				record.removed.assign(removed.begin(), removed.end());
				record.inserted.assign(inserted.begin(), inserted.end());
				record.caretBefore = caretBefore;
				// 新编辑一旦产生，原来的重做分支就不再成立。
				redoStack_.clear();
				undoStack_.push_back(std::move(record));
				if (undoStack_.size() > kUndoLimit) {
					undoStack_.erase(undoStack_.begin());
				}
			}

			// 合成中的内容不在撤销路径上：Win32 输入框撤销的只有已经上屏的文本。
			// 只有真的存在合成串时才挡撤销：imeActive_ 若因 OnImeEnd 未到而悬着，
			// 按旧写法会把撤销永久禁掉。
			bool IsComposing() const { return compositionUndo_.tsfComposing || (imeActive_ && !imeComposition_.empty()); }

			void Undo() {
				if (IsComposing() || undoStack_.empty()) {
					return;
				}
				EditRecord record = std::move(undoStack_.back());
				undoStack_.pop_back();
				text_.replace(record.start, record.inserted.size(), record.removed);
				lastEditAt_ = std::chrono::steady_clock::now();
				caret_ = (std::min)(record.caretBefore, text_.size());
				selectionAnchor_ = caret_;
				redoStack_.push_back(std::move(record));
				if (redoStack_.size() > kUndoLimit) {
					redoStack_.erase(redoStack_.begin());
				}
				++textVersion_;
				desiredCaretX_.reset();
				MarkSelectionMetricsDirty();
				ensureCaretVisible_ = true;
				MarkContentChanged();
				PublishSharedTextStoreText();
				ResetCaretBlink();
				NotifyChanged();
			}

			void Redo() {
				if (IsComposing() || redoStack_.empty()) {
					return;
				}
				EditRecord record = std::move(redoStack_.back());
				redoStack_.pop_back();
				text_.replace(record.start, record.removed.size(), record.inserted);
				lastEditAt_ = std::chrono::steady_clock::now();
				caret_ = (std::min)(record.start + record.inserted.size(), text_.size());
				selectionAnchor_ = caret_;
				undoStack_.push_back(std::move(record));
				if (undoStack_.size() > kUndoLimit) {
					undoStack_.erase(undoStack_.begin());
				}
				++textVersion_;
				desiredCaretX_.reset();
				MarkSelectionMetricsDirty();
				ensureCaretVisible_ = true;
				MarkContentChanged();
				PublishSharedTextStoreText();
				ResetCaretBlink();
				NotifyChanged();
			}

			void ReplaceRange(size_t start, size_t length, std::wstring_view replacement) {
				const size_t undoStart = start;
				const size_t undoCaret = caret_;
				const std::wstring undoRemoved =
					(length > 0 && start <= text_.size()) ? text_.substr(start, (std::min)(length, text_.size() - start)) : std::wstring{};
				if (length > 0) {
					ShiftStyledRanges(start, -static_cast<ptrdiff_t>(length), length);
				}
				if (!replacement.empty()) {
					ShiftStyledRanges(start, static_cast<ptrdiff_t>(replacement.size()));
				}
				text_.replace(start, length, replacement.data(), replacement.size());
				RecordEdit(undoStart, undoRemoved, replacement, undoCaret);
				lastEditAt_ = std::chrono::steady_clock::now();
				caret_ = start + replacement.size();
				selectionAnchor_ = caret_;
				++textVersion_;
				MarkSelectionMetricsDirty();
				ensureCaretVisible_ = true;
				PublishSharedTextStoreText();
				ResetCaretBlink();
				NotifyChanged();
			}

			void InsertText(std::wstring_view value) {
				if (value.empty()) return;
				const size_t start = HasSelection() ? SelectionStart() : caret_;
				const size_t length = HasSelection() ? SelectionLength() : 0;
				ReplaceRange(start, length, value);
				imeActive_ = false;
				imeComposition_.clear();
				compositionReplaceLength_ = 0;
				desiredCaretX_.reset();
			}

			void MoveCaret(size_t index, bool extendSelection, bool preserveDesiredColumn = false) {
				const size_t previousCaret = caret_;
				const size_t previousAnchor = selectionAnchor_;
				caret_ = (std::min)(index, text_.size());
				if (!extendSelection) {
					selectionAnchor_ = caret_;
				}
				if (previousCaret != caret_ || previousAnchor != selectionAnchor_) {
					MarkSelectionMetricsDirty();
					PublishSharedTextStoreSelectionOnly();
				}
				if (!preserveDesiredColumn) {
					desiredCaretX_.reset();
				}
				ensureCaretVisible_ = true;
				if (imeActive_ && imeWindow_) {
					CalculateAndPublishImeCaretImmediate(ComputeVisualState());
				}
				ResetCaretBlink();
			}

			// PageUp/PageDown：按可视行数整页移动光标，并保持目标列。
			void MoveCaretByPage(int direction, bool extendSelection) {
				const size_t startCaret = caret_;
				auto visual = ComputeVisualState();
				const float viewportH = (std::max)(1.0f, visual.content.bottom - visual.content.top);
				float lineHeight = EstimateLineHeight();
				if (visual.layout) {
					FLOAT probeX = 0.0f;
					FLOAT probeY = 0.0f;
					DWRITE_HIT_TEST_METRICS probe{};
					if (SUCCEEDED(visual.layout->HitTestTextPosition(
						static_cast<UINT32>(LayoutCaret()), FALSE, &probeX, &probeY, &probe))) {
						if (probe.height > 1.0f) {
							lineHeight = probe.height;
						}
						// 首次翻页以光标当前列作为目标列，避免跳到行首。
						if (!desiredCaretX_.has_value()) {
							desiredCaretX_ = probeX;
						}
					}
				}
				const int visibleLines = (std::max)(2, static_cast<int>(viewportH / (std::max)(1.0f, lineHeight)));
				size_t target = caret_;
				for (int step = 0; step < visibleLines - 1; ++step) {
					caret_ = target;
					const size_t next = MoveVertical(direction);
					if (next == target) {
						break;
					}
					target = next;
				}
				caret_ = startCaret;
				const auto savedDesiredX = desiredCaretX_;
				MoveCaret(target, extendSelection, true);
				desiredCaretX_ = savedDesiredX;
			}

			size_t MoveVerticalByLineBreak(int direction) const {
				const size_t currentLineStart = text_.rfind(L'\n', caret_ == 0 ? 0 : caret_ - 1);
				const size_t lineStart = currentLineStart == std::wstring::npos ? 0 : currentLineStart + 1;
				const size_t lineEnd = text_.find(L'\n', caret_);
				const size_t column = caret_ - lineStart;
				if (direction < 0) {
					if (lineStart == 0) return 0;
					const size_t prevEnd = lineStart - 1;
					const size_t prevBreak = text_.rfind(L'\n', prevEnd == 0 ? 0 : prevEnd - 1);
					const size_t prevStart = prevBreak == std::wstring::npos ? 0 : prevBreak + 1;
					return prevStart + (std::min)(column, prevEnd - prevStart);
				}
				if (lineEnd == std::wstring::npos) return text_.size();
				const size_t nextStart = lineEnd + 1;
				const size_t nextEnd = text_.find(L'\n', nextStart);
				const size_t boundedNextEnd = nextEnd == std::wstring::npos ? text_.size() : nextEnd;
				return nextStart + (std::min)(column, boundedNextEnd - nextStart);
			}

			size_t MoveVertical(int direction) const {
				auto visual = ComputeVisualState();
				if (!visual.layout) return MoveVerticalByLineBreak(direction);
				FLOAT caretX = 0.0f;
				FLOAT caretY = 0.0f;
				DWRITE_HIT_TEST_METRICS caretMetrics{};
				if (FAILED(visual.layout->HitTestTextPosition(static_cast<UINT32>(LayoutCaret()), FALSE, &caretX, &caretY, &caretMetrics))) {
					return MoveVerticalByLineBreak(direction);
				}
				const float lineHeight = (std::max)(caretMetrics.height, detail::kLineHeight);
				const float targetX = desiredCaretX_.has_value() ? *desiredCaretX_ : caretX;
				desiredCaretX_ = targetX;
				const float targetY = direction < 0
					? (std::max)(0.0f, caretY - lineHeight * 0.5f)
					: caretY + lineHeight * 1.5f;
				BOOL trailing = FALSE;
				BOOL inside = FALSE;
				DWRITE_HIT_TEST_METRICS targetMetrics{};
				if (FAILED(visual.layout->HitTestPoint(targetX, targetY, &trailing, &inside, &targetMetrics))) {
					return direction < 0 ? 0 : text_.size();
				}
				const size_t index = targetMetrics.textPosition + (trailing ? targetMetrics.length : 0) + LayoutOffset();
				return (std::min)(index, text_.size());
			}

			void NotifyChanged() {
				MarkSelectionMetricsDirty();
				InvalidateTextLayoutState();
				PublishSharedTextStoreText();
				MarkContentChanged();
				if (onChanged_) {
					onChanged_(text_);
				}
			}

			void PublishSharedTextStoreText() const {}
			void PublishSharedTextStoreSelectionOnly() const {}

			std::wstring label_;
			std::wstring placeholder_;
			mutable std::shared_mutex textMutex_;
			std::wstring text_;
			uint64_t textVersion_ = 1;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			D2D1_COLOR_F surfaceColor_{};
			D2D1_COLOR_F outlineColor_{};
			D2D1_COLOR_F textColor_{};
			D2D1_COLOR_F mutedColor_{};
			D2D1_COLOR_F selectionColor_{};
			bool multiline_ = false;
			mutable size_t singleLineLayoutOffset_ = 0;
			mutable size_t multilineLayoutOffset_ = 0;
			// 最近一次编辑/滚动时间：打字期间把多行排版窗口收窄，滚动时立刻放宽。
			mutable std::chrono::steady_clock::time_point lastEditAt_{};
			mutable std::chrono::steady_clock::time_point lastScrollAt_{};
			// 拖拽自动滚动：指针拖到框外后每隔约 28ms 滚一行，选区活动端始终贴边缘。
			int dragAutoScrollDir_ = 0;
			D2D1_POINT_2F dragAutoScrollPoint_{};
			std::chrono::steady_clock::time_point lastAutoScrollAt_{};
			static constexpr size_t kUndoLimit = 200;
			std::vector<EditRecord> undoStack_;
			std::vector<EditRecord> redoStack_;
			// TSF 合成期间的撤销合并：合成中每次拼音改写都不压栈，
			// 合成结束时把整段合成压成一条记录，撤销一次即可去掉上屏内容。
			struct CompositionUndoState {
				bool tsfComposing = false;
				bool active = false;
				size_t start = 0;
				size_t lengthBefore = 0;
				size_t caretBefore = 0;
				std::wstring removed;
			};
			CompositionUndoState compositionUndo_;

			// 内容层缓存：只在内容本身变化时重建
			// 失效条件：textVersion_ / singleLineLayoutOffset_ / multilineLayoutOffset_ / SingleLineLayoutLimit()
			// 注意：滚动 / 选区 / 视口尺寸 / 滚动条透明度 变化均不触发重建
			mutable ComPtr<ID2D1CommandList> staticLayerCache_;
			mutable uint64_t staticLayerTextVersion_ = 0;
			mutable size_t   staticLayerWindowStart_ = SIZE_MAX;
			mutable size_t   staticLayerMultilineWindowStart_ = SIZE_MAX;
			mutable size_t   staticLayerLayoutLimit_ = 0;

			float scrollX_ = 0.0f;
			float scrollY_ = 0.0f;
			size_t caret_ = 0;
			size_t selectionAnchor_ = 0;
			bool draggingSelection_ = false;
			// 点击命中的那一帧不改窗口起点，避免"点一下视图就被甩走"。
			// 多行：视口顶部对应的全文偏移。滚动条、滚轮、光标跟随都通过它定位。
			mutable size_t scrollAnchor_ = 0;
			mutable std::chrono::steady_clock::time_point lastDumpAt_{};
			// 上一帧实际绘制的窗口与滚动位置，供点击命中复用，保证"点到哪就是哪"。
			mutable VisualState handleVisual_{};
			mutable float handleScrollX_ = 0.0f;
			mutable float handleScrollY_ = 0.0f;
			mutable size_t handleOffset_ = 0;
			mutable uint64_t handleVersion_ = 0;
			ScrollDragMode scrollDragMode_ = ScrollDragMode::None;
			D2D1_POINT_2F dragOrigin_{ 0.0f, 0.0f };
			float originScrollX_ = 0.0f;
			float originScrollY_ = 0.0f;
			mutable bool horizontalScrollHovered_ = false;
			mutable bool verticalScrollHovered_ = false;
			mutable std::chrono::steady_clock::time_point horizontalScrollRevealUntil_{};
			mutable std::chrono::steady_clock::time_point verticalScrollRevealUntil_{};
			bool horizontalScrollVisibleTarget_ = false;
			bool verticalScrollVisibleTarget_ = false;
			mutable bool previousHorizontalOverflow_ = false;
			mutable bool previousVerticalOverflow_ = false;
			mutable float lastHorizontalMaxScroll_ = 0.0f;
			mutable float lastVerticalMaxScroll_ = 0.0f;
			mutable float horizontalHintMaxScroll_ = 0.0f;
			mutable float verticalHintMaxScroll_ = 0.0f;
			mutable bool hasVerticalScroll_ = false;
			mutable bool hasHorizontalScroll_ = false;
			mutable D2D1_RECT_F lastVerticalScrollTrack_{ D2D1::RectF() };
			mutable D2D1_RECT_F lastHorizontalScrollTrack_{ D2D1::RectF() };
			bool ensureCaretVisible_ = true;
			bool imeActive_ = false;
			bool caretTargetVisible_ = true;
			UIAnimation caretOpacityAnimation_{};
			UIAnimation horizontalScrollVisibilityAnimation_{};
			UIAnimation verticalScrollVisibilityAnimation_{};
			ScrollBar hScrollBar_{ ScrollOrientation::Horizontal, outlineColor_, selectionColor_, outlineColor_, 0.0f, 0.5f, nullptr };
			ScrollBar vScrollBar_{ ScrollOrientation::Vertical, outlineColor_, selectionColor_, outlineColor_, 0.0f, 0.5f, nullptr };
			std::chrono::steady_clock::time_point nextCaretBlinkToggle_ = std::chrono::steady_clock::now();
			std::wstring imeComposition_;
			LONG imeCursorPos_ = 0;
			HWND imeWindow_ = nullptr;
			size_t compositionAnchor_ = 0;
			size_t compositionReplaceLength_ = 0;
			mutable std::optional<float> desiredCaretX_;
			std::function<void(std::wstring_view)> onChanged_;
			TextStyleProperty textStyle_;
			TextStyleProperty labelStyle_;
			bool styleOverride_ = false;
			bool labelStyleOverride_ = false;
			std::vector<StyledTextRange> styledRanges_;
			mutable bool cachedTextLayoutValid_ = false;
			mutable IDWriteTextLayout* cachedTextLayout_ = nullptr;
			mutable DWRITE_TEXT_METRICS cachedTextLayoutMetrics_{};
			mutable uint64_t cachedLayoutTextVersion_ = 0;
			mutable std::wstring cachedLayoutText_;
			mutable D2D1_RECT_F cachedLayoutContentRect_{ D2D1::RectF() };
			mutable float cachedLayoutWidth_ = 0.0f;
			mutable float cachedLayoutHeight_ = 0.0f;
			mutable DWRITE_WORD_WRAPPING cachedLayoutWrapping_ = DWRITE_WORD_WRAPPING_NO_WRAP;
			mutable bool cachedLayoutHasStyleOverride_ = false;
			mutable TextStyle cachedLayoutStyle_{};
			mutable std::vector<StyledTextRange> cachedLayoutRanges_;
			mutable bool cachedSingleLineWidthValid_ = false;
			mutable std::wstring cachedSingleLineText_;
			mutable bool cachedSingleLineHasStyleOverride_ = false;
			mutable bool selectionMetricsDirty_ = true;
			mutable std::vector<DWRITE_HIT_TEST_METRICS> cachedSelectionMetrics_;
			mutable IDWriteTextLayout* cachedSelectionLayout_ = nullptr;
			mutable size_t cachedSelectionStart_ = 0;
			mutable size_t cachedSelectionLength_ = 0;
			mutable TextStyle cachedSingleLineStyle_{};
			mutable float cachedSingleLineWidth_ = 0.0f;
			mutable TextLayoutCache labelLayoutCache_;
			mutable TextLayoutCache contentLayoutCache_;

			LONG cachedImeX_ = -1, cachedImeY_ = -1, cachedImeH_ = -1;
			bool tsfCompActive_ = false;
			size_t tsfCompStart_ = 0;
			size_t tsfCompEnd_ = 0;
			bool lastTsfCompActive_ = false;
			size_t lastTsfCompStart_ = 0;
			size_t lastTsfCompEnd_ = 0;
		};

		class ListBox final : public UIComponent {
		public:
			ListBox(std::vector<std::wstring> items,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				std::function<void(std::wstring_view)> onChanged)
				: items_(std::move(items)), dwriteFactory_(std::move(dwriteFactory)), format_(std::move(format)), surfaceColor_(surfaceColor), accentColor_(accentColor), outlineColor_(outlineColor), textColor_(textColor), onChanged_(std::move(onChanged)), textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor_), [this]() { textStyleOverride_ = true; MarkContentChanged(); })) {
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || embeddedBar_.IsAnimating(); }
			bool WantsFrameTick() const override {
				return IsAnimating() || ScrollRevealActive() || ScrollBarOpacity() > 0.01f || scrollBarHovered_ || draggingScroll_;
			}

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"scrollbarVisibility", 0.0f);
				embeddedBar_.AttachAnimationSystem(animator_);
			}

			void BindOnScrollChanged(std::function<void(float)> onScrollChanged) {
				onScrollChanged_ = std::move(onScrollChanged);
			}

			void ApplyScrollNormalized(float value) {
				const size_t maxOffset = items_.size() > VisibleRows() ? items_.size() - VisibleRows() : 0;
				topIndex_ = static_cast<size_t>(Clamp01(value) * static_cast<float>(maxOffset));
				NotifyScrollChanged();
				MarkCacheDirty();
			}

			float ScrollNormalized() const {
				const size_t maxOffset = items_.size() > VisibleRows() ? items_.size() - VisibleRows() : 0;
				if (maxOffset == 0) {
					return 0.0f;
				}
				return static_cast<float>(topIndex_) / static_cast<float>(maxOffset);
			}

			void Render(ID2D1DeviceContext* context) override {
				UpdateScrollBarAnimation(ShouldRevealScrollBar());
				context->FillRoundedRectangle(D2D1::RoundedRect(bounds_, 12.0f, 12.0f), PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				context->DrawRoundedRectangle(D2D1::RoundedRect(bounds_, 12.0f, 12.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.5f + 0.5f * FocusProgress()), 1.0f + FocusProgress());
				constexpr float kRowStride = 26.0f;
				const bool showScrollBar = NeedsScrollBar();
				const bool renderScrollBar = showScrollBar || ScrollBarOpacity() > 0.01f;
				D2D1_RECT_F content = InflateRect(bounds_, 10.0f);
				if (renderScrollBar) {
					content.right -= kScrollGutter;
				}
				context->PushAxisAlignedClip(content, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				for (size_t row = 0; row < VisibleRows(); ++row) {
					size_t index = topIndex_ + row;
					if (index >= items_.size()) {
						break;
					}
					const float rowTop = content.top + row * kRowStride;
					D2D1_RECT_F rowRect = D2D1::RectF(content.left + 2.0f, rowTop + 2.0f, content.right - 2.0f, rowTop + kRowStride - 2.0f);
					const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), items_[index], textStyleOverride_ ? &textStyle_.Get() : nullptr);
					const float textTop = rowRect.top + (std::max)(0.0f, std::floor(((rowRect.bottom - rowRect.top) - (std::max)(metrics.height, detail::kLineHeight)) * 0.5f));
					const D2D1_RECT_F textRect = D2D1::RectF(rowRect.left + 12.0f, textTop, rowRect.right - 12.0f, textTop + (std::max)(metrics.height, detail::kLineHeight) + 1.0f);
					if (index == selectedIndex_) {
						context->FillRoundedRectangle(D2D1::RoundedRect(rowRect, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, 0.16f + 0.12f * FocusProgress()));
					}
					if (hoveredRow_ && *hoveredRow_ == index) {
						context->FillRoundedRectangle(D2D1::RoundedRect(rowRect, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, 0.08f + 0.08f * HoverProgress()));
					}
					DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, textStyleOverride_ ? textStyle_->color : textColor_), items_[index], textRect, textStyleOverride_ ? &textStyle_.Get() : nullptr);
				}
				context->PopAxisAlignedClip();
				if (renderScrollBar) {
					const auto state = MakeScrollState();
					const float ext = state.contentExtent > 0.01f ? state.contentExtent : 1.0f;
					const float vp = state.viewport.bottom - state.viewport.top;
					embeddedBar_.bounds = state.viewport;
					embeddedBar_.SetPageSize((std::clamp)(vp / ext, 0.05f, 1.0f));
					embeddedBar_.SetInset(state.inset);
					embeddedBar_.SetEdgePadding(state.edgePadding);
					embeddedBar_.SetVisibilityOpacity(ScrollBarOpacity());
					embeddedBar_.SetExternalState(state.hovered, state.dragging);
					embeddedBar_.ApplyExternalValue(state.MaxOffset() > 0.01f ? state.offset / state.MaxOffset() : 0.0f);
					embeddedBar_.Render(context);
				}
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
				if (NeedsScrollBar() && MakeScrollState().HitThumb(point)) {
					draggingScroll_ = true;
					AssignAndDirty(scrollBarHovered_, true);
					TouchScrollReveal();
					dragOriginY_ = point.y;
					originTopIndex_ = topIndex_;
					return;
				}
				SelectRow(RowFromPoint(point));
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				draggingScroll_ = false;
				AssignAndDirty(scrollBarHovered_, NeedsScrollBar() && MakeScrollState().HitTrack(point));
				if (scrollBarHovered_) {
					TouchScrollReveal();
				}
				UIComponent::OnPointerUp(point);
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				if (draggingScroll_ && NeedsScrollBar()) {
					TouchScrollReveal();
					const auto state = MakeScrollState();
					const auto track = state.TrackBounds();
					const auto thumb = state.ThumbBounds();
					const float thumbHeight = thumb.bottom - thumb.top;
					const float trackHeight = (std::max)(1.0f, (track.bottom - track.top) - thumbHeight);
					const size_t maxOffset = items_.size() > VisibleRows() ? items_.size() - VisibleRows() : 0;
					if (maxOffset > 0) {
						const float deltaRatio = (point.y - dragOriginY_) / trackHeight;
						const size_t nextTopIndex = (std::min)(maxOffset, static_cast<size_t>((std::max)(0.0f, std::round(originTopIndex_ + deltaRatio * maxOffset))));
						if (nextTopIndex != topIndex_) {
							topIndex_ = nextTopIndex;
							NotifyScrollChanged();
							MarkCacheDirty();
						}
					}
					return;
				}
				AssignAndDirty(hoveredRow_, RowFromPoint(point));
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				if (!hovered && !draggingScroll_) {
					AssignAndDirty(scrollBarHovered_, false);
				}
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!PointInRect(bounds_, point) || !NeedsScrollBar()) {
					return false;
				}
				const size_t previous = topIndex_;
				if (delta > 0 && topIndex_ > 0) {
					--topIndex_;
				}
				else if (delta < 0 && topIndex_ + VisibleRows() < items_.size()) {
					++topIndex_;
				}
				const bool changed = previous != topIndex_;
				if (changed) {
					NotifyScrollChanged();
					MarkCacheDirty();
					TouchScrollReveal();
				}
				return changed;
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (items_.empty()) {
					return;
				}
				if (key == VK_UP && selectedIndex_ > 0) {
					SelectIndex(selectedIndex_ - 1);
				}
				if (key == VK_DOWN && selectedIndex_ + 1 < items_.size()) {
					SelectIndex(selectedIndex_ + 1);
				}
			}

		private:
			float ScrollBarOpacity() const {
				return AnimationSlotValue(L"scrollbarVisibility", 0.0f);
			}

			bool ScrollRevealActive() const {
				return scrollRevealUntil_ > std::chrono::steady_clock::now();
			}

			void TouchScrollReveal() const {
				scrollRevealUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(650);
			}

			bool ShouldRevealScrollBar() const {
				return NeedsScrollBar() && (scrollBarHovered_ || draggingScroll_ || ScrollRevealActive());
			}

			void UpdateScrollBarAnimation(bool visible) {
				if (visible == scrollBarVisibleTarget_) {
					return;
				}
				scrollBarVisibleTarget_ = visible;
				AnimateSlotLinear(L"scrollbarVisibility", visible ? 1.0f : 0.0f, 0.16);
			}

			bool NeedsScrollBar() const {
				return items_.size() > VisibleRows();
			}

			size_t VisibleRows() const {
				return static_cast<size_t>((std::max)(1.0f, std::floor((bounds_.bottom - bounds_.top - 20.0f) / 26.0f)));
			}

			ScrollbarState MakeScrollState() const {
				ScrollbarState state{ ScrollOrientation::Vertical };
				state.viewport = bounds_;
				state.contentExtent = static_cast<float>(items_.size()) * 26.0f + 20.0f;
				state.offset = static_cast<float>(topIndex_) * 26.0f;
				state.inset = 10.0f;
				state.edgePadding = 2.0f;
				state.hovered = scrollBarHovered_ || draggingScroll_;
				state.dragging = draggingScroll_;
				return state;
			}

			CursorKind Cursor() const override { return CursorKind::Arrow; }

			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				AssignAndDirty(scrollBarHovered_, NeedsScrollBar() && MakeScrollState().HitTrack(point));
				if (scrollBarHovered_) {
					TouchScrollReveal();
				}
				const_cast<ListBox*>(this)->UpdateScrollBarAnimation(ShouldRevealScrollBar());
				return CursorKind::Arrow;
			}

			std::optional<size_t> RowFromPoint(D2D1_POINT_2F point) const {
				if (!PointInRect(bounds_, point)) {
					return std::nullopt;
				}
				const float relativeY = point.y - bounds_.top - 10.0f;
				if (relativeY < 0.0f) {
					return std::nullopt;
				}
				size_t row = static_cast<size_t>(relativeY / 26.0f);
				if (row >= VisibleRows()) {
					return std::nullopt;
				}
				return topIndex_ + row;
			}

			void SelectRow(std::optional<size_t> row) {
				if (row && *row < items_.size()) {
					SelectIndex(*row);
				}
			}

			void SelectIndex(size_t index) {
				const size_t previousSelectedIndex = selectedIndex_;
				const size_t previousTopIndex = topIndex_;
				selectedIndex_ = index;
				if (selectedIndex_ < topIndex_) {
					topIndex_ = selectedIndex_;
				}
				if (selectedIndex_ >= topIndex_ + VisibleRows()) {
					topIndex_ = selectedIndex_ - VisibleRows() + 1;
				}
				if (onChanged_) {
					onChanged_(items_[selectedIndex_]);
				}
				if (previousSelectedIndex != selectedIndex_ || previousTopIndex != topIndex_) {
					MarkCacheDirty();
				}
			}

			void NotifyScrollChanged() {
				if (onScrollChanged_) {
					onScrollChanged_(ScrollNormalized());
				}
			}

			std::vector<std::wstring> items_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			D2D1_COLOR_F surfaceColor_{};
			D2D1_COLOR_F accentColor_{};
			D2D1_COLOR_F outlineColor_{};
			D2D1_COLOR_F textColor_{};
			TextStyleProperty textStyle_;
			bool textStyleOverride_ = false;
			size_t selectedIndex_ = 0;
			size_t topIndex_ = 0;
			std::optional<size_t> hoveredRow_;
			mutable bool scrollBarHovered_ = false;
			bool draggingScroll_ = false;
			bool scrollBarVisibleTarget_ = false;
			float dragOriginY_ = 0.0f;
			size_t originTopIndex_ = 0;
			mutable std::chrono::steady_clock::time_point scrollRevealUntil_{};
			std::function<void(std::wstring_view)> onChanged_;
			std::function<void(float)> onScrollChanged_;
			ScrollBar embeddedBar_{ ScrollOrientation::Vertical, surfaceColor_, accentColor_, outlineColor_, 0.0f, 0.5f, nullptr };
			static constexpr float kScrollGutter = 18.0f;
		};

		class ChipStrip final : public UIComponent {
		public:
			ChipStrip(std::wstring label,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				ComPtr<IDWriteTextFormat> captionFormat,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				std::vector<std::wstring> items)
				: label_(std::move(label)), dwriteFactory_(std::move(dwriteFactory)), format_(std::move(format)), captionFormat_(std::move(captionFormat)), surfaceColor_(surfaceColor), accentColor_(accentColor), outlineColor_(outlineColor), textColor_(textColor), labelStyle_(MakeTextStyleProperty(CaptureTextStyle(captionFormat_.Get(), textColor_), [this]() { labelStyleOverride_ = true; MarkContentChanged(); })), itemStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor_), [this]() { itemStyleOverride_ = true; MarkContentChanged(); })), items_(std::move(items)) {
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || embeddedBar_.IsAnimating(); }
			bool WantsFrameTick() const override {
				return IsAnimating() || ScrollRevealActive() || ScrollBarOpacity() > 0.01f || scrollBarHovered_ || draggingScroll_;
			}

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"scrollbarVisibility", 0.0f);
				embeddedBar_.AttachAnimationSystem(animator_);
			}

			void Render(ID2D1DeviceContext* context) override {
				DrawStyledText(context, dwriteFactory_.Get(), captionFormat_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, labelStyleOverride_ ? labelStyle_->color : textColor_), label_, D2D1::RectF(bounds_.left, bounds_.top, bounds_.right, bounds_.top + 18.0f), labelStyleOverride_ ? &labelStyle_.Get() : nullptr);
				UpdateScrollBarAnimation(ShouldRevealScrollBar());
				const bool showScroll = NeedsScrollBar();
				const bool renderScroll = showScroll || ScrollBarOpacity() > 0.01f;
				D2D1_RECT_F viewport = D2D1::RectF(bounds_.left, bounds_.top + 22.0f, bounds_.right, bounds_.bottom);
				D2D1_RECT_F contentViewport = viewport;
				if (renderScroll) {
					contentViewport.bottom -= kScrollGutter;
				}
				context->FillRoundedRectangle(D2D1::RoundedRect(viewport, 12.0f, 12.0f), PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				context->DrawRoundedRectangle(D2D1::RoundedRect(viewport, 12.0f, 12.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.45f + 0.45f * FocusProgress()), 1.0f + FocusProgress());
				context->PushAxisAlignedClip(D2D1::RectF(contentViewport.left + 8.0f, contentViewport.top + 8.0f, contentViewport.right - 8.0f, contentViewport.bottom - 8.0f), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				float x = contentViewport.left + 12.0f - scrollOffset_;
				const float laneHeight = (std::max)(1.0f, contentViewport.bottom - contentViewport.top);
				for (size_t index = 0; index < items_.size(); ++index) {
					const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), items_[index], itemStyleOverride_ ? &itemStyle_.Get() : nullptr);
					const float pillWidth = (std::max)(68.0f, metrics.widthIncludingTrailingWhitespace + 28.0f);
					const float pillHeight = (std::min)(laneHeight - 18.0f, (std::max)(24.0f, metrics.height + 10.0f));
					const float pillTop = contentViewport.top + (std::max)(8.0f, std::floor((laneHeight - pillHeight) * 0.5f));
					const D2D1_RECT_F pill = D2D1::RectF(x, pillTop, x + pillWidth, pillTop + pillHeight);
					const float textTop = pill.top + (std::max)(0.0f, std::floor(((pill.bottom - pill.top) - (std::max)(metrics.height, detail::kLineHeight)) * 0.5f));
					const D2D1_RECT_F textRect = D2D1::RectF(pill.left + 14.0f, textTop, pill.right - 14.0f, textTop + (std::max)(metrics.height, detail::kLineHeight) + 1.0f);
					context->FillRoundedRectangle(D2D1::RoundedRect(pill, 999.0f, 999.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, index == selectedIndex_ ? 0.18f : 0.08f));
					DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, itemStyleOverride_ ? itemStyle_->color : textColor_), items_[index], textRect, itemStyleOverride_ ? &itemStyle_.Get() : nullptr);
					x += pillWidth + 12.0f;
				}
				context->PopAxisAlignedClip();
				if (renderScroll) {
					const auto state = MakeScrollState();
					const float ext = state.contentExtent > 0.01f ? state.contentExtent : 1.0f;
					const float vp = state.viewport.right - state.viewport.left;
					embeddedBar_.bounds = state.viewport;
					embeddedBar_.SetPageSize((std::clamp)(vp / ext, 0.05f, 1.0f));
					embeddedBar_.SetInset(state.inset);
					embeddedBar_.SetEdgePadding(state.edgePadding);
					embeddedBar_.SetVisibilityOpacity(ScrollBarOpacity());
					embeddedBar_.SetExternalState(state.hovered, state.dragging);
					embeddedBar_.ApplyExternalValue(state.MaxOffset() > 0.01f ? state.offset / state.MaxOffset() : 0.0f);
					embeddedBar_.Render(context);
				}
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
				if (NeedsScrollBar() && MakeScrollState().HitThumb(point)) {
					draggingScroll_ = true;
					AssignAndDirty(scrollBarHovered_, true);
					TouchScrollReveal();
					dragOriginX_ = point.x;
					originScrollOffset_ = scrollOffset_;
					return;
				}
				const auto hit = HitChip(point);
				if (hit) {
					if (selectedIndex_ != *hit) {
						selectedIndex_ = *hit;
						MarkCacheDirty();
					}
				}
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				if (draggingScroll_ && NeedsScrollBar()) {
					TouchScrollReveal();
					const auto state = MakeScrollState();
					const auto track = state.TrackBounds();
					const auto thumb = state.ThumbBounds();
					const float travel = (std::max)(1.0f, (track.right - track.left) - (thumb.right - thumb.left));
					const float nextOffset = (std::clamp)(originScrollOffset_ + (point.x - dragOriginX_) * (MaxScrollOffset() / travel), 0.0f, MaxScrollOffset());
					if (!NearlyEqual(nextOffset, scrollOffset_, 0.05f)) {
						scrollOffset_ = nextOffset;
						MarkCacheDirty();
					}
				}
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				draggingScroll_ = false;
				AssignAndDirty(scrollBarHovered_, NeedsScrollBar() && MakeScrollState().HitTrack(point));
				if (scrollBarHovered_) {
					TouchScrollReveal();
				}
				UIComponent::OnPointerUp(point);
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				if (!hovered && !draggingScroll_) {
					AssignAndDirty(scrollBarHovered_, false);
				}
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!PointInRect(bounds_, point) || !NeedsScrollBar()) {
					return false;
				}
				const float previous = scrollOffset_;
				scrollOffset_ = (std::clamp)(scrollOffset_ + (delta > 0 ? -26.0f : 26.0f), 0.0f, MaxScrollOffset());
				const bool changed = !NearlyEqual(previous, scrollOffset_, 0.05f);
				if (changed) {
					MarkCacheDirty();
					TouchScrollReveal();
				}
				return changed;
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				const float previous = scrollOffset_;
				if (key == VK_LEFT) scrollOffset_ = (std::max)(0.0f, scrollOffset_ - 24.0f);
				if (key == VK_RIGHT) scrollOffset_ = (std::min)(MaxScrollOffset(), scrollOffset_ + 24.0f);
				if (!NearlyEqual(previous, scrollOffset_, 0.05f)) {
					MarkCacheDirty();
				}
			}

		private:
			float ScrollBarOpacity() const {
				return AnimationSlotValue(L"scrollbarVisibility", 0.0f);
			}

			bool ScrollRevealActive() const {
				return scrollRevealUntil_ > std::chrono::steady_clock::now();
			}

			void TouchScrollReveal() const {
				scrollRevealUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(900);
			}

			bool ShouldRevealScrollBar() const {
				return NeedsScrollBar() && (draggingScroll_ || scrollBarHovered_ || ScrollRevealActive());
			}

			void UpdateScrollBarAnimation(bool visible) {
				if (visible == scrollBarVisibleTarget_) {
					return;
				}
				scrollBarVisibleTarget_ = visible;
				AnimateSlotLinear(L"scrollbarVisibility", visible ? 1.0f : 0.0f, 0.16);
			}

			bool NeedsScrollBar() const {
				return MaxScrollOffset() > 1.0f;
			}

			float ContentWidth() const {
				float total = 12.0f;
				for (const auto& item : items_) {
					const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), item, itemStyleOverride_ ? &itemStyle_.Get() : nullptr);
					total += (std::max)(68.0f, metrics.widthIncludingTrailingWhitespace + 28.0f) + 12.0f;
				}
				return total;
			}

			float MaxScrollOffset() const {
				const float viewportWidth = (std::max)(1.0f, bounds_.right - bounds_.left - 16.0f);
				return (std::max)(0.0f, ContentWidth() - viewportWidth);
			}

			ScrollbarState MakeScrollState() const {
				ScrollbarState state{ ScrollOrientation::Horizontal };
				state.viewport = D2D1::RectF(bounds_.left, bounds_.top + 22.0f, bounds_.right, bounds_.bottom);
				state.contentExtent = (std::max)(1.0f, ContentWidth());
				state.offset = scrollOffset_;
				state.inset = 10.0f;
				state.edgePadding = 2.0f;
				state.hovered = draggingScroll_ || scrollBarHovered_;
				state.dragging = draggingScroll_;
				return state;
			}

			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				AssignAndDirty(scrollBarHovered_, NeedsScrollBar() && MakeScrollState().HitTrack(point));
				if (scrollBarHovered_) {
					TouchScrollReveal();
				}
				const_cast<ChipStrip*>(this)->UpdateScrollBarAnimation(ShouldRevealScrollBar());
				if (scrollBarHovered_) {
					return CursorKind::Arrow;
				}
				return CursorKind::Hand;
			}

			std::optional<size_t> HitChip(D2D1_POINT_2F point) const {
				const D2D1_RECT_F viewport = D2D1::RectF(bounds_.left, bounds_.top + 22.0f, bounds_.right, bounds_.bottom - (NeedsScrollBar() ? kScrollGutter : 0.0f));
				const float laneHeight = (std::max)(1.0f, viewport.bottom - viewport.top);
				float x = viewport.left + 12.0f - scrollOffset_;
				for (size_t index = 0; index < items_.size(); ++index) {
					const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), items_[index], itemStyleOverride_ ? &itemStyle_.Get() : nullptr);
					const float pillWidth = (std::max)(68.0f, metrics.widthIncludingTrailingWhitespace + 28.0f);
					const float pillHeight = (std::min)(laneHeight - 18.0f, (std::max)(24.0f, metrics.height + 10.0f));
					const float pillTop = viewport.top + (std::max)(8.0f, std::floor((laneHeight - pillHeight) * 0.5f));
					const D2D1_RECT_F pill = D2D1::RectF(x, pillTop, x + pillWidth, pillTop + pillHeight);
					if (PointInRect(pill, point)) {
						return index;
					}
					x += pillWidth + 12.0f;
				}
				return std::nullopt;
			}

			std::wstring label_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ComPtr<IDWriteTextFormat> captionFormat_;
			D2D1_COLOR_F surfaceColor_{};
			D2D1_COLOR_F accentColor_{};
			D2D1_COLOR_F outlineColor_{};
			D2D1_COLOR_F textColor_{};
			TextStyleProperty labelStyle_;
			TextStyleProperty itemStyle_;
			bool labelStyleOverride_ = false;
			bool itemStyleOverride_ = false;
			std::vector<std::wstring> items_;
			float scrollOffset_ = 0.0f;
			bool draggingScroll_ = false;
			mutable bool scrollBarHovered_ = false;
			bool scrollBarVisibleTarget_ = false;
			float dragOriginX_ = 0.0f;
			float originScrollOffset_ = 0.0f;
			size_t selectedIndex_ = 0;
			mutable std::chrono::steady_clock::time_point scrollRevealUntil_{};
			ScrollBar embeddedBar_{ ScrollOrientation::Horizontal, surfaceColor_, accentColor_, outlineColor_, 0.0f, 0.5f, nullptr };
			static constexpr float kScrollGutter = 18.0f;
		};

		class ComboBox final : public UIComponent {
		public:
			ComboBox(std::vector<std::wstring> items,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				std::function<void(std::wstring_view)> onChanged)
				: items_(std::move(items)), dwriteFactory_(std::move(dwriteFactory)), format_(std::move(format)), surfaceColor_(surfaceColor), accentColor_(accentColor), outlineColor_(outlineColor), textColor_(textColor), onChanged_(std::move(onChanged)), textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor_), [this]() { textStyleOverride_ = true; MarkContentChanged(); })) {
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || openAnimation_.IsAnimating() || popupScrollBar_.IsAnimating(); }
			bool WantsFrameTick() const override {
				return IsAnimating() || HasOpenPopup() || PopupScrollRevealActive() || PopupScrollBarOpacity() > 0.01f || popupScrollBarHovered_ || popupDraggingScroll_;
			}

			bool HasOpenPopup() const override {
				return open_ || openAnimation_.Value() > 0.01f;
			}

			bool CapturePointerOutsidePopup() const override {
				return true;
			}

			bool PopupHitTest(D2D1_POINT_2F point) const override {
				return PointInRect(bounds_, point) || (HasOpenPopup() && PointInRect(PopupBounds(openAnimation_.Value()), point));
			}

			bool HitTest(ID2D1Factory1*, D2D1_POINT_2F point) const override {
				return PointInRect(bounds_, point) || (HasOpenPopup() && PointInRect(PopupBounds(openAnimation_.Value()), point));
			}

			void Render(ID2D1DeviceContext* context) override {
				const float openAmount = openAnimation_.Value();
				UpdatePopupScrollBarAnimation(ShouldRevealPopupScrollBar());
				context->FillRoundedRectangle(D2D1::RoundedRect(bounds_, 12.0f, 12.0f), PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				context->DrawRoundedRectangle(D2D1::RoundedRect(bounds_, 12.0f, 12.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.5f + 0.5f * (std::max)(FocusProgress(), openAmount)), 1.0f + (std::max)(FocusProgress(), openAmount));
				if (!items_.empty()) {
					const std::wstring& selected = items_[selectedIndex_];
					const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), selected, textStyleOverride_ ? &textStyle_.Get() : nullptr);
					const float textTop = bounds_.top + (std::max)(0.0f, std::floor(((bounds_.bottom - bounds_.top) - (std::max)(metrics.height, detail::kLineHeight)) * 0.5f));
					DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, textStyleOverride_ ? textStyle_->color : textColor_), selected, D2D1::RectF(bounds_.left + 14.0f, textTop, bounds_.right - 30.0f, textTop + (std::max)(metrics.height, detail::kLineHeight) + 1.0f), textStyleOverride_ ? &textStyle_.Get() : nullptr);
				}
				DrawIndicatorChevron(context, openAmount);
				if (openAmount <= 0.01f) {
					return;
				}
				D2D1_RECT_F popup = PopupBounds(openAmount);
				context->FillRoundedRectangle(D2D1::RoundedRect(popup, 12.0f, 12.0f), PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				context->DrawRoundedRectangle(D2D1::RoundedRect(popup, 12.0f, 12.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_), 1.5f);
				const bool renderScrollBar = NeedsPopupScrollBar() || PopupScrollBarOpacity() > 0.01f;
				const D2D1_RECT_F popupContent = PopupContentBounds(popup, renderScrollBar);
				if (popupContent.right > popupContent.left && popupContent.bottom > popupContent.top) {
					context->PushAxisAlignedClip(popupContent, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
					for (size_t index = 0; index < items_.size(); ++index) {
						D2D1_RECT_F rowRect = PopupRowRect(popupContent, index);
						if (rowRect.bottom < popupContent.top || rowRect.top > popupContent.bottom) {
							continue;
						}
						const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), items_[index], textStyleOverride_ ? &textStyle_.Get() : nullptr);
						const float textTop = rowRect.top + (std::max)(0.0f, std::floor(((rowRect.bottom - rowRect.top) - (std::max)(metrics.height, detail::kLineHeight)) * 0.5f));
						const D2D1_RECT_F textRect = D2D1::RectF(rowRect.left + 12.0f, textTop, rowRect.right - 12.0f, textTop + (std::max)(metrics.height, detail::kLineHeight) + 1.0f);
						if (index == selectedIndex_) {
							context->FillRoundedRectangle(D2D1::RoundedRect(rowRect, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, 0.14f + 0.1f * openAmount));
						}
						if (hoveredIndex_ && *hoveredIndex_ == index) {
							context->FillRoundedRectangle(D2D1::RoundedRect(rowRect, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, index == selectedIndex_ ? 0.26f : 0.18f));
						}
						DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, textStyleOverride_ ? textStyle_->color : textColor_), items_[index], textRect, textStyleOverride_ ? &textStyle_.Get() : nullptr);
					}
					context->PopAxisAlignedClip();
				}
				if (renderScrollBar) {
					const auto state = MakePopupScrollState(popup);
					const float ext = state.contentExtent > 0.01f ? state.contentExtent : 1.0f;
					const float vp = state.viewport.bottom - state.viewport.top;
					popupScrollBar_.bounds = state.viewport;
					popupScrollBar_.SetPageSize((std::clamp)(vp / ext, 0.05f, 1.0f));
					popupScrollBar_.SetInset(state.inset);
					popupScrollBar_.SetEdgePadding(state.edgePadding);
					popupScrollBar_.SetVisibilityOpacity(PopupScrollBarOpacity());
					popupScrollBar_.SetExternalState(state.hovered, state.dragging);
					popupScrollBar_.ApplyExternalValue(state.MaxOffset() > 0.01f ? state.offset / state.MaxOffset() : 0.0f);
					popupScrollBar_.Render(context);
				}
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				if (!HasOpenPopup()) {
					return;
				}
				const D2D1_RECT_F popup = PopupBounds(openAnimation_.Value());
				if (popupDraggingScroll_ && pressed_ && NeedsPopupScrollBar()) {
					TouchPopupScrollReveal();
					const auto state = MakePopupScrollState(popup);
					const auto track = state.TrackBounds();
					const auto thumb = state.ThumbBounds();
					const float travel = (std::max)(1.0f, (track.bottom - track.top) - (thumb.bottom - thumb.top));
					const float nextScrollOffset = (std::clamp)(popupScrollOrigin_ + ((point.y - popupDragOriginY_) / travel) * PopupMaxScrollOffset(), 0.0f, PopupMaxScrollOffset());
					if (!NearlyEqual(nextScrollOffset, popupScrollOffset_, 0.05f)) {
						popupScrollOffset_ = nextScrollOffset;
						MarkCacheDirty();
					}
					return;
				}
				AssignAndDirty(popupScrollBarHovered_, NeedsPopupScrollBar() && MakePopupScrollState(popup).HitTrack(point));
				if (popupScrollBarHovered_) {
					TouchPopupScrollReveal();
				}
				AssignAndDirty(hoveredIndex_, PopupRowFromPoint(point));
			}

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"popupScrollbarVisibility", 0.0f);
				if (animator_) {
					animator_->Attach(openAnimation_, open_ ? 1.0f : 0.0f);
				}
				popupScrollBar_.AttachAnimationSystem(animator_);
				popupScrollBar_.SetSuppressOutline(true);
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
				if (!HasOpenPopup() || !NeedsPopupScrollBar()) {
					return;
				}
				const D2D1_RECT_F popup = PopupBounds(openAnimation_.Value());
				auto state = MakePopupScrollState(popup);
				if (!state.HitTrack(point)) {
					return;
				}
				popupDraggingScroll_ = true;
				AssignAndDirty(popupScrollBarHovered_, true);
				TouchPopupScrollReveal();
				popupDragOriginY_ = point.y;
				popupScrollOrigin_ = popupScrollOffset_;
				if (!state.HitThumb(point)) {
					const float nextScrollOffset = (std::clamp)(ScrollbarOffsetForPointer(state, point.y), 0.0f, PopupMaxScrollOffset());
					if (!NearlyEqual(nextScrollOffset, popupScrollOffset_, 0.05f)) {
						popupScrollOffset_ = nextScrollOffset;
						MarkCacheDirty();
					}
					popupScrollOrigin_ = popupScrollOffset_;
				}
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				if (!pressed_) {
					return;
				}
				const bool wasDraggingScroll = popupDraggingScroll_;
				UIComponent::OnPointerUp(point);
				if (wasDraggingScroll) {
					popupDraggingScroll_ = false;
					AssignAndDirty(popupScrollBarHovered_, HasOpenPopup() && NeedsPopupScrollBar() && MakePopupScrollState(PopupBounds(openAnimation_.Value())).HitTrack(point));
					if (popupScrollBarHovered_) {
						TouchPopupScrollReveal();
					}
					return;
				}
				if (PointInRect(bounds_, point)) {
					TogglePopup();
					return;
				}
				if (HasOpenPopup()) {
					auto row = PopupRowFromPoint(point);
					if (row && *row < items_.size()) {
						SelectIndex(*row);
					}
					ClosePopup();
				}
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				if (!hovered && !popupDraggingScroll_) {
					AssignAndDirty(popupScrollBarHovered_, false);
					if (!HasOpenPopup()) {
						AssignAndDirty(hoveredIndex_, std::optional<size_t>{});
					}
				}
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!HasOpenPopup() || !PointInRect(PopupBounds(openAnimation_.Value()), point) || !NeedsPopupScrollBar()) {
					return false;
				}
				const float previous = popupScrollOffset_;
				popupScrollOffset_ = (std::clamp)(popupScrollOffset_ + (delta > 0 ? -PopupRowHeight() : PopupRowHeight()), 0.0f, PopupMaxScrollOffset());
				const bool changed = !NearlyEqual(previous, popupScrollOffset_, 0.05f);
				if (changed) {
					MarkCacheDirty();
					TouchPopupScrollReveal();
				}
				AssignAndDirty(hoveredIndex_, PopupRowFromPoint(point));
				return changed;
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (items_.empty()) {
					return;
				}
				if (key == VK_SPACE || key == VK_RETURN) {
					TogglePopup();
					return;
				}
				if (key == VK_ESCAPE) {
					ClosePopup();
					return;
				}
				if (key == VK_UP && selectedIndex_ > 0) {
					SelectIndex(selectedIndex_ - 1);
					return;
				}
				if (key == VK_DOWN && selectedIndex_ + 1 < items_.size()) {
					SelectIndex(selectedIndex_ + 1);
				}
			}

		private:
			D2D1_RECT_F PopupBounds(float openAmount = 1.0f) const {
				if (!cachedPopupBoundsValid_
					|| !detail::NearlyEqual(cachedPopupHostBounds_.left, bounds_.left, 0.01f)
					|| !detail::NearlyEqual(cachedPopupHostBounds_.top, bounds_.top, 0.01f)
					|| !detail::NearlyEqual(cachedPopupHostBounds_.right, bounds_.right, 0.01f)
					|| !detail::NearlyEqual(cachedPopupHostBounds_.bottom, bounds_.bottom, 0.01f)
					|| !detail::NearlyEqual(cachedPopupOpenAmount_, openAmount, 0.001f)) {
					const float fullHeight = PopupExpandedHeight();
					cachedPopupHostBounds_ = bounds_;
					cachedPopupOpenAmount_ = openAmount;
					cachedPopupBounds_ = D2D1::RectF(bounds_.left, bounds_.bottom + 6.0f, bounds_.right, bounds_.bottom + 6.0f + fullHeight * openAmount);
					cachedPopupBoundsValid_ = true;
				}
				return cachedPopupBounds_;
			}

			float PopupRowHeight() const {
				return 28.0f;
			}

			float PopupExpandedHeight() const {
				return static_cast<float>(PopupVisibleRows()) * PopupRowHeight() + 12.0f;
			}

			size_t PopupVisibleRows() const {
				return (std::min)(items_.size(), kPopupMaxVisibleRows);
			}

			float PopupContentHeight() const {
				return static_cast<float>(items_.size()) * PopupRowHeight() + 12.0f;
			}

			float PopupMaxScrollOffset() const {
				return (std::max)(0.0f, PopupContentHeight() - PopupExpandedHeight());
			}

			bool NeedsPopupScrollBar() const {
				return PopupMaxScrollOffset() > 0.5f;
			}

			D2D1_RECT_F PopupContentBounds(const D2D1_RECT_F& popup, bool reserveScrollbar) const {
				D2D1_RECT_F content = D2D1::RectF(popup.left + 6.0f, popup.top + 6.0f, popup.right - 6.0f, popup.bottom - 6.0f);
				if (reserveScrollbar) {
					content.right = (std::max)(content.left + 1.0f, content.right - kPopupScrollGutter);
				}
				content.bottom = (std::max)(content.top + 1.0f, content.bottom);
				return content;
			}

			D2D1_RECT_F PopupRowRect(const D2D1_RECT_F& popupContent, size_t index) const {
				const float rowTop = popupContent.top + static_cast<float>(index) * PopupRowHeight() - popupScrollOffset_;
				return D2D1::RectF(popupContent.left + 1.0f, rowTop + 1.0f, popupContent.right - 1.0f, rowTop + PopupRowHeight() - 3.0f);
			}

			ScrollbarState MakePopupScrollState(const D2D1_RECT_F& popup) const {
				ScrollbarState state{ ScrollOrientation::Vertical };
				state.viewport = popup;
				state.contentExtent = PopupContentHeight();
				state.offset = popupScrollOffset_;
				state.inset = 6.0f;
				state.edgePadding = 2.0f;
				state.hovered = popupScrollBarHovered_ || popupDraggingScroll_;
				state.dragging = popupDraggingScroll_;
				return state;
			}

			float PopupScrollBarOpacity() const {
				return AnimationSlotValue(L"popupScrollbarVisibility", 0.0f);
			}

			bool PopupScrollRevealActive() const {
				return popupScrollRevealUntil_ > std::chrono::steady_clock::now();
			}

			void TouchPopupScrollReveal() const {
				popupScrollRevealUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(900);
			}

			bool ShouldRevealPopupScrollBar() const {
				return NeedsPopupScrollBar() && HasOpenPopup() && (popupScrollBarHovered_ || popupDraggingScroll_ || PopupScrollRevealActive());
			}

			void UpdatePopupScrollBarAnimation(bool visible) {
				if (visible == popupScrollBarVisibleTarget_) {
					return;
				}
				popupScrollBarVisibleTarget_ = visible;
				AnimateSlotLinear(L"popupScrollbarVisibility", visible ? 1.0f : 0.0f, 0.16);
			}

			void EnsureSelectedVisible() {
				if (items_.empty()) {
					if (!NearlyEqual(popupScrollOffset_, 0.0f, 0.05f)) {
						popupScrollOffset_ = 0.0f;
						MarkCacheDirty();
					}
					return;
				}
				const float previous = popupScrollOffset_;
				const float rowTop = static_cast<float>(selectedIndex_) * PopupRowHeight();
				const float rowBottom = rowTop + PopupRowHeight();
				if (rowTop < popupScrollOffset_) {
					popupScrollOffset_ = rowTop;
				}
				else if (rowBottom > popupScrollOffset_ + PopupExpandedHeight() - 12.0f) {
					popupScrollOffset_ = rowBottom - (PopupExpandedHeight() - 12.0f);
				}
				popupScrollOffset_ = (std::clamp)(popupScrollOffset_, 0.0f, PopupMaxScrollOffset());
				if (!NearlyEqual(previous, popupScrollOffset_, 0.05f)) {
					MarkCacheDirty();
				}
			}

			void SelectIndex(size_t index) {
				if (items_.empty()) {
					return;
				}
				selectedIndex_ = (std::min)(index, items_.size() - 1);
				EnsureSelectedVisible();
				AssignAndDirty(hoveredIndex_, std::optional<size_t>(selectedIndex_));
				if (onChanged_) {
					onChanged_(items_[selectedIndex_]);
				}
			}

			void TogglePopup() {
				if (open_) {
					ClosePopup();
				}
				else {
					OpenPopup();
				}
			}

			void OpenPopup() {
				open_ = true;
				popupDraggingScroll_ = false;
				AssignAndDirty(popupScrollBarHovered_, false);
				AssignAndDirty(hoveredIndex_, items_.empty() ? std::optional<size_t>{} : std::optional<size_t>(selectedIndex_));
				EnsureSelectedVisible();
				MarkCacheDirty();
				Animate(openAnimation_, 1.0f, 0.14);
				if (NeedsPopupScrollBar()) {
					TouchPopupScrollReveal();
				}
			}

			void ClosePopup() {
				open_ = false;
				popupDraggingScroll_ = false;
				AssignAndDirty(popupScrollBarHovered_, false);
				AssignAndDirty(hoveredIndex_, std::optional<size_t>{});
				MarkCacheDirty();
				UpdatePopupScrollBarAnimation(false);
				Animate(openAnimation_, 0.0f, 0.14);
			}

			void DrawIndicatorChevron(ID2D1DeviceContext* context, float openAmount) {
				auto* outlineBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.72f + 0.28f * openAmount);
				const float centerX = bounds_.right - 12.0f;
				const float leftX = centerX - 6.0f;
				const float rightX = centerX + 6.0f;
				const float upperY = bounds_.top + 14.0f;
				const float lowerY = bounds_.top + 22.0f;
				const float sideY = upperY + (lowerY - upperY) * openAmount;
				const float tipY = lowerY - (lowerY - upperY) * openAmount;
				context->DrawLine(D2D1::Point2F(leftX, sideY), D2D1::Point2F(centerX, tipY), outlineBrush, 1.8f);
				context->DrawLine(D2D1::Point2F(centerX, tipY), D2D1::Point2F(rightX, sideY), outlineBrush, 1.8f);
			}

			std::optional<size_t> PopupRowFromPoint(D2D1_POINT_2F point) const {
				D2D1_RECT_F popup = PopupBounds(openAnimation_.Value());
				if (!PointInRect(popup, point)) {
					return std::nullopt;
				}
				const bool renderScrollBar = NeedsPopupScrollBar() || PopupScrollBarOpacity() > 0.01f;
				const D2D1_RECT_F popupContent = PopupContentBounds(popup, renderScrollBar);
				if (!PointInRect(popupContent, point)) {
					return std::nullopt;
				}
				const float relativeY = point.y - popupContent.top + popupScrollOffset_;
				if (relativeY < 0.0f) {
					return std::nullopt;
				}
				size_t row = static_cast<size_t>(relativeY / PopupRowHeight());
				return row < items_.size() ? std::optional<size_t>(row) : std::nullopt;
			}

			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				if (HasOpenPopup() && NeedsPopupScrollBar() && MakePopupScrollState(PopupBounds(openAnimation_.Value())).HitTrack(point)) {
					AssignAndDirty(popupScrollBarHovered_, true);
					TouchPopupScrollReveal();
					const_cast<ComboBox*>(this)->UpdatePopupScrollBarAnimation(ShouldRevealPopupScrollBar());
					return CursorKind::Arrow;
				}
				AssignAndDirty(popupScrollBarHovered_, false);
				const_cast<ComboBox*>(this)->UpdatePopupScrollBarAnimation(ShouldRevealPopupScrollBar());
				return CursorKind::Arrow;
			}

			std::vector<std::wstring> items_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			D2D1_COLOR_F surfaceColor_{};
			D2D1_COLOR_F accentColor_{};
			D2D1_COLOR_F outlineColor_{};
			D2D1_COLOR_F textColor_{};
			TextStyleProperty textStyle_;
			bool textStyleOverride_ = false;
			size_t selectedIndex_ = 0;
			bool open_ = false;
			UIAnimation openAnimation_{};
			float popupScrollOffset_ = 0.0f;
			bool popupDraggingScroll_ = false;
			mutable bool popupScrollBarHovered_ = false;
			bool popupScrollBarVisibleTarget_ = false;
			float popupDragOriginY_ = 0.0f;
			float popupScrollOrigin_ = 0.0f;
			mutable std::chrono::steady_clock::time_point popupScrollRevealUntil_{};
			std::optional<size_t> hoveredIndex_;
			std::function<void(std::wstring_view)> onChanged_;
			mutable bool cachedPopupBoundsValid_ = false;
			mutable D2D1_RECT_F cachedPopupHostBounds_{ D2D1::RectF() };
			mutable D2D1_RECT_F cachedPopupBounds_{ D2D1::RectF() };
			mutable float cachedPopupOpenAmount_ = -1.0f;
			ScrollBar popupScrollBar_{ ScrollOrientation::Vertical, surfaceColor_, accentColor_, outlineColor_, 0.0f, 0.5f, nullptr };
			static constexpr size_t kPopupMaxVisibleRows = 5;
			static constexpr float kPopupScrollGutter = 18.0f;
		};

		class Knob final : public UIComponent {
		public:
			Knob(std::wstring label,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				float value,
				std::function<void(float)> onChanged)
				: label_(std::move(label), [this]() { MarkContentChanged(); }),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  surfaceColor_(MakeColorProperty(surfaceColor, [this]() { MarkContentChanged(); })),
				  accentColor_(MakeColorProperty(accentColor, [this]() { MarkContentChanged(); })),
				  outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				  value_(Clamp01(value), [this]() { MarkCacheDirty(); }),
				  onChanged_(std::move(onChanged)),
				  labelStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  valueStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  fullCircle_(false, [this]() { MarkCacheDirty(); }),
				  label(label_),
				  value(value_),
				  labelStyle(labelStyle_),
				  valueStyle(valueStyle_),
				  fullCircle(fullCircle_) {
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || valueAnimation_.IsAnimating(); }

			void OnAttachAnimations() override {
				if (animator_) {
					animator_->Attach(valueAnimation_, value_);
				}
			}

			void Render(ID2D1DeviceContext* context) override {
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, labelStyle_->color), label_.Get(), D2D1::RectF(bounds_.left, bounds_.top, bounds_.right, bounds_.top + 18.0f), &labelStyle_.Get());
				D2D1_POINT_2F center{ (bounds_.left + bounds_.right) * 0.5f, bounds_.top + 70.0f };
				const float radius = 36.0f;
				context->FillEllipse(D2D1::Ellipse(center, radius, radius), PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				context->DrawEllipse(D2D1::Ellipse(center, radius, radius), PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.6f + 0.4f * FocusProgress()), 1.0f + FocusProgress());
				const float value = valueAnimation_.Value();
				constexpr float kPi = 3.1415926f;
				constexpr float kTau = 6.2831853f;
				const float angle = fullCircle_ ? (-kPi * 0.5f + value * kTau) : (kPi * (1.25f + value * 1.5f));
				D2D1_POINT_2F handle{ center.x + std::cos(angle) * 26.0f, center.y + std::sin(angle) * 26.0f };
				context->DrawLine(center, handle, PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, 0.7f + 0.15f * HoverProgress() + 0.15f * PressProgress()), 3.0f);
				std::wstringstream ss;
				ss << static_cast<int>(value * 100.0f);
				auto valueText = ss.str();
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, valueStyle_->color), valueText, D2D1::RectF(bounds_.left, center.y + 42.0f, bounds_.right, bounds_.bottom), &valueStyle_.Get());
			}

			void OnPointerDown(D2D1_POINT_2F point) override { UIComponent::OnPointerDown(point); anchor_ = point; anchorValue_ = value_; }
			void OnPointerMove(D2D1_POINT_2F point) override {
				if (!pressed_) return;
				const float delta = (anchor_.x - point.x + point.y - anchor_.y) * 0.005f;
				ApplyValue(anchorValue_ + delta);
			}
			void OnPointerUp(D2D1_POINT_2F point) override { UIComponent::OnPointerUp(point); }
			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!PointInRect(bounds_, point)) {
					return false;
				}
				ApplyValue(value_ + (delta > 0 ? 0.04f : -0.04f));
				return true;
			}
			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (key == VK_LEFT || key == VK_DOWN) ApplyValue(value_ - 0.03f);
				if (key == VK_RIGHT || key == VK_UP) ApplyValue(value_ + 0.03f);
			}

		public:
			void ApplyValue(float value) {
				value_ = Clamp01(value);
				Animate(valueAnimation_, value_, 0.12);
				if (onChanged_) onChanged_(value_);
			}

		public:
			Property<std::wstring>& label;
			Property<float>& value;
			TextStyleProperty& labelStyle;
			TextStyleProperty& valueStyle;
			Property<bool>& fullCircle;

		private:
			Property<std::wstring> label_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty surfaceColor_;
			ColorProperty accentColor_;
			ColorProperty outlineColor_;
			TextStyleProperty labelStyle_;
			TextStyleProperty valueStyle_;
			Property<bool> fullCircle_;
			Property<float> value_{};
			UIAnimation valueAnimation_{};
			D2D1_POINT_2F anchor_{ 0.0f, 0.0f };
			float anchorValue_ = 0.0f;
			std::function<void(float)> onChanged_;
		};

		inline D2D1_RECT_F UnionRect(const D2D1_RECT_F& a, const D2D1_RECT_F& b) {
			return D2D1::RectF((std::min)(a.left, b.left), (std::min)(a.top, b.top), (std::max)(a.right, b.right), (std::max)(a.bottom, b.bottom));
		}

	} // namespace detail

	class QuadtreeHitIndex {
		public:
			void Clear() {
				for (auto& node : nodes_) {
					node.items.clear();
				}
				nodes_.clear();
				entries_.clear();
				rootBounds_ = D2D1::RectF();
				config_ = Config{};
				mortonDepth_ = 1;
			}

			void Rebuild(const std::vector<UIComponent*>& components, const D2D1_RECT_F& viewport) {
				Clear();
				std::vector<UIComponent*> active;
				active.reserve(components.size());
				for (auto* component : components) {
					if (component && IsHittable(component)) {
						active.push_back(component);
					}
				}
				if (active.empty()) {
					return;
				}

				rootBounds_ = ComputeRootBounds(active, viewport);
				config_ = ComputeConfig(active, rootBounds_);
				mortonDepth_ = (std::clamp)(config_.maxDepth, 1, 15);
				nodes_.reserve((std::max)(static_cast<size_t>(1), active.size() * 2));
				nodes_.push_back(MakeNode(rootBounds_, -1, 0, 0));
				for (auto* component : active) {
					Insert(component, MakeEntry(component));
				}
			}

			void Upsert(UIComponent* component) {
				if (!component) {
					return;
				}
				const Entry latest = MakeEntry(component);
				auto existing = entries_.find(component);
				if (!latest.active) {
					if (existing != entries_.end() && existing->second.active) {
						Remove(component);
					}
					entries_[component] = latest;
					return;
				}
				if (nodes_.empty()) {
					return;
				}
				if (existing == entries_.end() || !existing->second.active) {
					Insert(component, latest);
					return;
				}
				if (SameEntry(existing->second, latest)) {
					return;
				}
				Remove(component);
				Insert(component, latest);
			}

			bool ContainsBounds(const D2D1_RECT_F& bounds) const {
				return !nodes_.empty()
					&& RectValid(bounds)
					&& bounds.left >= rootBounds_.left
					&& bounds.top >= rootBounds_.top
					&& bounds.right <= rootBounds_.right
					&& bounds.bottom <= rootBounds_.bottom;
			}

			UIComponent* QueryTopHit(D2D1_POINT_2F point, ID2D1Factory1* factory) const {
				if (nodes_.empty() || !UIComponent::PointInRect(rootBounds_, point)) {
					return nullptr;
				}
				const uint64_t morton = MortonKey(point);
				int bestZ = kNoZ;
				UIComponent* best = nullptr;
				int nodeIndex = 0;
				while (nodeIndex >= 0) {
					const auto& node = nodes_[nodeIndex];
					if (node.subtreeCount <= 0 || node.subtreeMaxZ <= bestZ || !RectContains(node.subtreeBounds, point)) {
						break;
					}
					for (auto* component : node.items) {
						auto entry = entries_.find(component);
						if (entry == entries_.end() || !entry->second.active) {
							continue;
						}
						if (entry->second.zIndex <= bestZ) {
							break;
						}
						if (!UIComponent::PointInRect(entry->second.bounds, point)) {
							continue;
						}
						if (component->HitTest(factory, point)) {
							best = component;
							bestZ = entry->second.zIndex;
							break;
						}
					}
					if (node.depth >= config_.maxDepth) {
						break;
					}
					const int childSlot = ChildSlotForMorton(morton, node.depth);
					if (childSlot < 0 || node.children[childSlot] < 0) {
						break;
					}
					const auto& child = nodes_[node.children[childSlot]];
					if (child.subtreeCount <= 0 || child.subtreeMaxZ <= bestZ || !UIComponent::PointInRect(child.bounds, point) || !RectContains(child.subtreeBounds, point)) {
						break;
					}
					nodeIndex = node.children[childSlot];
				}
				return best;
			}

			void GatherCandidates(D2D1_POINT_2F point, std::vector<UIComponent*>& out) const {
				out.clear();
				if (nodes_.empty() || !UIComponent::PointInRect(rootBounds_, point)) {
					return;
				}
				const uint64_t morton = MortonKey(point);
				int nodeIndex = 0;
				while (nodeIndex >= 0) {
					const auto& node = nodes_[nodeIndex];
					if (node.subtreeCount <= 0 || !RectContains(node.subtreeBounds, point)) {
						break;
					}
					for (auto* component : node.items) {
						auto entry = entries_.find(component);
						if (entry != entries_.end() && entry->second.active && UIComponent::PointInRect(entry->second.bounds, point)) {
							out.push_back(component);
						}
					}
					if (node.depth >= config_.maxDepth) {
						break;
					}
					const int childSlot = ChildSlotForMorton(morton, node.depth);
					if (childSlot < 0 || node.children[childSlot] < 0) {
						break;
					}
					const auto& child = nodes_[node.children[childSlot]];
					if (child.subtreeCount <= 0 || !UIComponent::PointInRect(child.bounds, point) || !RectContains(child.subtreeBounds, point)) {
						break;
					}
					nodeIndex = node.children[childSlot];
				}
			}

		private:
			static constexpr int kNoZ = (std::numeric_limits<int>::min)();

			struct Config {
				int maxItems = 8;
				int maxDepth = 6;
				float minCellExtent = 24.0f;
			};

			struct Entry {
				D2D1_RECT_F bounds{ D2D1::RectF() };
				int zIndex = 0;
				int nodeIndex = -1;
				bool active = false;
			};

			struct Node {
				D2D1_RECT_F bounds{ D2D1::RectF() };
				D2D1_RECT_F subtreeBounds{ D2D1::RectF() };
				std::array<int, 4> children{ -1, -1, -1, -1 };
				std::vector<UIComponent*> items;
				int parent = -1;
				int depth = 0;
				int subtreeMaxZ = kNoZ;
				int subtreeCount = 0;
				uint64_t mortonPrefix = 0;
			};

			static bool IsHittable(const UIComponent* component) {
				return component && component->Visible() && component->Enabled() && component->ZIndex() > 0 && RectValid(component->Bounds());
			}

			static bool RectValid(const D2D1_RECT_F& rect) {
				return rect.right > rect.left && rect.bottom > rect.top;
			}

			static bool RectContains(const D2D1_RECT_F& rect, D2D1_POINT_2F point) {
				return RectValid(rect) && UIComponent::PointInRect(rect, point);
			}

			static bool SameEntry(const Entry& lhs, const Entry& rhs) {
				return lhs.active == rhs.active
					&& lhs.zIndex == rhs.zIndex
					&& lhs.bounds.left == rhs.bounds.left
					&& lhs.bounds.top == rhs.bounds.top
					&& lhs.bounds.right == rhs.bounds.right
					&& lhs.bounds.bottom == rhs.bounds.bottom;
			}

			static D2D1_RECT_F EmptyRect() {
				return D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
			}

			static D2D1_RECT_F MergeRect(const D2D1_RECT_F& lhs, const D2D1_RECT_F& rhs) {
				if (!RectValid(lhs)) {
					return rhs;
				}
				if (!RectValid(rhs)) {
					return lhs;
				}
				return detail::UnionRect(lhs, rhs);
			}

			static Entry MakeEntry(const UIComponent* component) {
				Entry entry;
				entry.bounds = component->Bounds();
				entry.zIndex = component->ZIndex();
				entry.active = IsHittable(component);
				return entry;
			}

			Node MakeNode(const D2D1_RECT_F& bounds, int parent, int depth, uint64_t mortonPrefix) const {
				Node node;
				node.bounds = bounds;
				node.parent = parent;
				node.depth = depth;
				node.mortonPrefix = mortonPrefix;
				return node;
			}

			D2D1_RECT_F ComputeRootBounds(const std::vector<UIComponent*>& components, const D2D1_RECT_F& viewport) const {
				D2D1_RECT_F merged = RectValid(viewport) ? viewport : EmptyRect();
				for (auto* component : components) {
					merged = MergeRect(merged, component->Bounds());
				}
				const float width = (std::max)(1.0f, merged.right - merged.left);
				const float height = (std::max)(1.0f, merged.bottom - merged.top);
				const float extent = (std::max)(width, height);
				const float padding = (std::max)(96.0f, extent * 0.35f);
				const float paddedExtent = extent + padding * 2.0f;
				const float centerX = (merged.left + merged.right) * 0.5f;
				const float centerY = (merged.top + merged.bottom) * 0.5f;
				return D2D1::RectF(centerX - paddedExtent * 0.5f, centerY - paddedExtent * 0.5f, centerX + paddedExtent * 0.5f, centerY + paddedExtent * 0.5f);
			}

			Config ComputeConfig(const std::vector<UIComponent*>& components, const D2D1_RECT_F& rootBounds) const {
				Config config;
				const float width = (std::max)(1.0f, rootBounds.right - rootBounds.left);
				const float height = (std::max)(1.0f, rootBounds.bottom - rootBounds.top);
				const float area = width * height;
				float minExtent = (std::max)(18.0f, (std::min)(width, height));
				for (auto* component : components) {
					const auto bounds = component->Bounds();
					const float componentExtent = (std::max)(6.0f, (std::min)(bounds.right - bounds.left, bounds.bottom - bounds.top));
					minExtent = (std::min)(minExtent, componentExtent);
				}
				config.minCellExtent = (std::clamp)(minExtent, 18.0f, (std::max)(width, height));
				config.maxItems = (std::clamp)(static_cast<int>(std::sqrt(static_cast<double>((std::max)(size_t{ 1 }, components.size())))) + 4, 6, 16);
				const double leafAreaTarget = area / static_cast<double>((std::max)(size_t{ 1 }, components.size()));
				const float targetExtent = static_cast<float>(std::sqrt((std::max)(1.0, leafAreaTarget)));
				int depthBySize = 0;
				for (float cellExtent = (std::max)(width, height); cellExtent > (std::max)(config.minCellExtent, targetExtent); cellExtent *= 0.5f) {
					++depthBySize;
					if (depthBySize >= 10) {
						break;
					}
				}
				int depthByCount = 0;
				size_t capacity = static_cast<size_t>(config.maxItems);
				while (capacity < components.size() && depthByCount < 10) {
					capacity *= 4;
					++depthByCount;
				}
				config.maxDepth = (std::clamp)((std::max)(2, (std::min)(depthByCount + 1, depthBySize + 1)), 2, 10);
				return config;
			}

			static uint64_t Part1By1(uint32_t value) {
				uint64_t x = value;
				x = (x | (x << 16)) & 0x0000FFFF0000FFFFULL;
				x = (x | (x << 8)) & 0x00FF00FF00FF00FFULL;
				x = (x | (x << 4)) & 0x0F0F0F0F0F0F0F0FULL;
				x = (x | (x << 2)) & 0x3333333333333333ULL;
				x = (x | (x << 1)) & 0x5555555555555555ULL;
				return x;
			}

			uint64_t MortonKey(D2D1_POINT_2F point) const {
				const float width = (std::max)(1.0f, rootBounds_.right - rootBounds_.left);
				const float height = (std::max)(1.0f, rootBounds_.bottom - rootBounds_.top);
				const uint32_t scale = static_cast<uint32_t>((1u << mortonDepth_) - 1u);
				const float normalizedX = (std::clamp)((point.x - rootBounds_.left) / width, 0.0f, 1.0f);
				const float normalizedY = (std::clamp)((point.y - rootBounds_.top) / height, 0.0f, 1.0f);
				const uint32_t x = static_cast<uint32_t>(std::lround(normalizedX * static_cast<float>(scale)));
				const uint32_t y = static_cast<uint32_t>(std::lround(normalizedY * static_cast<float>(scale)));
				return (Part1By1(y) << 1) | Part1By1(x);
			}

			int ChildSlotForMorton(uint64_t morton, int depth) const {
				if (depth >= mortonDepth_) {
					return -1;
				}
				const int shift = (mortonDepth_ - depth - 1) * 2;
				return static_cast<int>((morton >> shift) & 0x3ULL);
			}

			static int ChildSlotForBounds(const D2D1_RECT_F& nodeBounds, const D2D1_RECT_F& itemBounds) {
				const float midX = (nodeBounds.left + nodeBounds.right) * 0.5f;
				const float midY = (nodeBounds.top + nodeBounds.bottom) * 0.5f;
				const bool fitsLeft = itemBounds.right <= midX;
				const bool fitsRight = itemBounds.left >= midX;
				const bool fitsTop = itemBounds.bottom <= midY;
				const bool fitsBottom = itemBounds.top >= midY;
				if (fitsLeft) {
					if (fitsTop) {
						return 0;
					}
					if (fitsBottom) {
						return 2;
					}
				}
				if (fitsRight) {
					if (fitsTop) {
						return 1;
					}
					if (fitsBottom) {
						return 3;
					}
				}
				return -1;
			}

			D2D1_RECT_F ChildBounds(const D2D1_RECT_F& bounds, int slot) const {
				const float midX = (bounds.left + bounds.right) * 0.5f;
				const float midY = (bounds.top + bounds.bottom) * 0.5f;
				switch (slot) {
				case 0:
					return D2D1::RectF(bounds.left, bounds.top, midX, midY);
				case 1:
					return D2D1::RectF(midX, bounds.top, bounds.right, midY);
				case 2:
					return D2D1::RectF(bounds.left, midY, midX, bounds.bottom);
				default:
					return D2D1::RectF(midX, midY, bounds.right, bounds.bottom);
				}
			}

			void EnsureChildren(int nodeIndex) {
				auto& node = nodes_[nodeIndex];
				if (node.children[0] >= 0) {
					return;
				}
				for (int slot = 0; slot < 4; ++slot) {
					node.children[slot] = static_cast<int>(nodes_.size());
					nodes_.push_back(MakeNode(ChildBounds(node.bounds, slot), nodeIndex, node.depth + 1, (node.mortonPrefix << 2) | static_cast<uint64_t>(slot)));
				}
			}

			void InsertItemSorted(std::vector<UIComponent*>& items, UIComponent* component, int zIndex) {
				auto position = items.begin();
				for (; position != items.end(); ++position) {
					auto entry = entries_.find(*position);
					if (entry == entries_.end() || entry->second.zIndex < zIndex) {
						break;
					}
				}
				items.insert(position, component);
			}

			void AccumulateNodeOnly(int nodeIndex, const D2D1_RECT_F& bounds, int zIndex) {
				auto& node = nodes_[nodeIndex];
				node.subtreeCount += 1;
				node.subtreeMaxZ = (std::max)(node.subtreeMaxZ, zIndex);
				node.subtreeBounds = MergeRect(node.subtreeBounds, bounds);
			}

			void Insert(UIComponent* component, const Entry& entry) {
				entries_[component] = entry;
				int nodeIndex = 0;
				while (true) {
					auto& node = nodes_[nodeIndex];
					if (node.depth < config_.maxDepth) {
						const int childSlot = ChildSlotForBounds(node.bounds, entry.bounds);
						if (childSlot >= 0) {
							if (node.children[childSlot] < 0 && static_cast<int>(node.items.size()) >= config_.maxItems) {
								EnsureChildren(nodeIndex);
								Redistribute(nodeIndex);
							}
							if (node.children[childSlot] >= 0) {
								nodeIndex = node.children[childSlot];
								continue;
							}
						}
					}
					InsertItemSorted(node.items, component, entry.zIndex);
					entries_[component].nodeIndex = nodeIndex;
					int updateIndex = nodeIndex;
					while (updateIndex >= 0) {
						AccumulateNodeOnly(updateIndex, entry.bounds, entry.zIndex);
						updateIndex = nodes_[updateIndex].parent;
					}
					return;
				}
			}

			void Redistribute(int nodeIndex) {
				auto& node = nodes_[nodeIndex];
				if (node.children[0] < 0 || node.items.empty()) {
					return;
				}
				std::vector<UIComponent*> retained;
				retained.reserve(node.items.size());
				for (auto* component : node.items) {
					auto entry = entries_.find(component);
					if (entry == entries_.end() || !entry->second.active) {
						continue;
					}
					const int childSlot = ChildSlotForBounds(node.bounds, entry->second.bounds);
					if (childSlot < 0) {
						retained.push_back(component);
						continue;
					}
					const int childIndex = node.children[childSlot];
					InsertItemSorted(nodes_[childIndex].items, component, entry->second.zIndex);
					entries_[component].nodeIndex = childIndex;
					AccumulateNodeOnly(childIndex, entry->second.bounds, entry->second.zIndex);
				}
				node.items.swap(retained);
				RecomputePath(nodeIndex);
			}

			void Remove(UIComponent* component) {
				auto entry = entries_.find(component);
				if (entry == entries_.end() || !entry->second.active || entry->second.nodeIndex < 0) {
					return;
				}
				const int nodeIndex = entry->second.nodeIndex;
				auto& items = nodes_[nodeIndex].items;
				items.erase(std::remove(items.begin(), items.end(), component), items.end());
				int updateIndex = nodeIndex;
				while (updateIndex >= 0) {
					nodes_[updateIndex].subtreeCount = (std::max)(0, nodes_[updateIndex].subtreeCount - 1);
					updateIndex = nodes_[updateIndex].parent;
				}
				entry->second.nodeIndex = -1;
				entry->second.active = false;
				RecomputePath(nodeIndex);
			}

			void RecomputePath(int nodeIndex) {
				int current = nodeIndex;
				while (current >= 0) {
					RecomputeNode(current);
					current = nodes_[current].parent;
				}
			}

			void RecomputeNode(int nodeIndex) {
				auto& node = nodes_[nodeIndex];
				if (node.subtreeCount <= 0) {
					node.subtreeBounds = EmptyRect();
					node.subtreeMaxZ = kNoZ;
					return;
				}
				D2D1_RECT_F merged = EmptyRect();
				int maxZ = kNoZ;
				for (auto* component : node.items) {
					auto entry = entries_.find(component);
					if (entry == entries_.end() || !entry->second.active) {
						continue;
					}
					merged = MergeRect(merged, entry->second.bounds);
					maxZ = (std::max)(maxZ, entry->second.zIndex);
				}
				for (int childIndex : node.children) {
					if (childIndex < 0) {
						continue;
					}
					const auto& child = nodes_[childIndex];
					if (child.subtreeCount <= 0) {
						continue;
					}
					merged = MergeRect(merged, child.subtreeBounds);
					maxZ = (std::max)(maxZ, child.subtreeMaxZ);
				}
				node.subtreeBounds = merged;
				node.subtreeMaxZ = maxZ;
			}

			std::vector<Node> nodes_;
			std::unordered_map<UIComponent*, Entry> entries_;
			D2D1_RECT_F rootBounds_{ D2D1::RectF() };
			Config config_{};
			int mortonDepth_ = 1;
		};

	class SceneGraph {
	public:
		enum class Lane {
			LeftCard,
			RightCard,
			Floating,
		};

		struct Node {
			std::string id;
			UIComponent* component = nullptr;
			UIComponent* parent = nullptr;
			Lane lane = Lane::Floating;
			bool focusable = false;
		};

		void Clear() {
			nodes_.clear();
			idLookup_.clear();
			leftLane_.clear();
			rightLane_.clear();
			floatingLane_.clear();
			focusOrder_.clear();
		}

		void AddNode(std::string id, UIComponent* component, UIComponent* parent, Lane lane, bool focusable) {
			if (!component) {
				return;
			}
			idLookup_[id] = component;
			nodes_[component] = Node{ std::move(id), component, parent, lane, focusable };
			LaneOrderRef(lane).push_back(component);
			if (focusable) {
				focusOrder_.push_back(component);
			}
		}

		bool MoveNode(UIComponent* component, Lane lane) {
			auto it = nodes_.find(component);
			if (it == nodes_.end() || !component) {
				return false;
			}
			if (it->second.lane == lane) {
				return true;
			}
			EraseFromLane(it->second.lane, component);
			it->second.lane = lane;
			LaneOrderRef(lane).push_back(component);
			return true;
		}

		bool RemoveById(const std::string& id) {
			auto found = idLookup_.find(id);
			if (found == idLookup_.end()) {
				return false;
			}
			return RemoveByComponent(found->second);
		}

		bool RemoveByComponent(UIComponent* component) {
			auto it = nodes_.find(component);
			if (it == nodes_.end()) {
				return false;
			}
			EraseFromLane(it->second.lane, component);
			EraseFromVector(focusOrder_, component);
			idLookup_.erase(it->second.id);
			nodes_.erase(it);
			return true;
		}

		UIComponent* FindById(const std::string& id) const {
			auto found = idLookup_.find(id);
			return found == idLookup_.end() ? nullptr : found->second;
		}

		const std::vector<UIComponent*>& LaneOrder(Lane lane) const {
			switch (lane) {
			case Lane::LeftCard:
				return leftLane_;
			case Lane::RightCard:
				return rightLane_;
			case Lane::Floating:
			default:
				return floatingLane_;
			}
		}

		const std::vector<UIComponent*>& FocusOrder() const {
			return focusOrder_;
		}

	private:
		static void EraseFromVector(std::vector<UIComponent*>& items, UIComponent* component) {
			items.erase(std::remove(items.begin(), items.end(), component), items.end());
		}

		void EraseFromLane(Lane lane, UIComponent* component) {
			EraseFromVector(LaneOrderRef(lane), component);
		}

		std::vector<UIComponent*>& LaneOrderRef(Lane lane) {
			switch (lane) {
			case Lane::LeftCard:
				return leftLane_;
			case Lane::RightCard:
				return rightLane_;
			case Lane::Floating:
			default:
				return floatingLane_;
			}
		}

		std::unordered_map<UIComponent*, Node> nodes_;
		std::unordered_map<std::string, UIComponent*> idLookup_;
		std::vector<UIComponent*> leftLane_;
		std::vector<UIComponent*> rightLane_;
		std::vector<UIComponent*> floatingLane_;
		std::vector<UIComponent*> focusOrder_;
	};

	class DemoUiHost;

	class DirtyManager {
	public:
		bool NeedsRedraw(bool layoutDirty, bool hasDirtyComponents, bool needsRenderOrderRefresh) const {
			return layoutDirty || zOrderDirty_ || dynamicDirty_ || hasDirtyComponents || needsRenderOrderRefresh;
		}

		void MarkZOrderDirty() {
			zOrderDirty_ = true;
		}

		void MarkDynamicDirty() {
			dynamicDirty_ = true;
		}

		void ClearDynamicDirty() {
			dynamicDirty_ = false;
		}

		void ClearZOrderDirty() {
			zOrderDirty_ = false;
		}

		bool& ZOrderDirtyRef() { return zOrderDirty_; }
		bool& DynamicDirtyRef() { return dynamicDirty_; }

		std::vector<UIComponent*>& SortedComponentsRef() { return sortedComponents_; }
		std::vector<UIComponent*>& LeftLayoutOrderRef() { return leftLayoutOrder_; }
		std::vector<UIComponent*>& RightLayoutOrderRef() { return rightLayoutOrder_; }
		std::vector<UIComponent*>& PendingHitIndexUpdatesRef() { return pendingHitIndexUpdates_; }

		void SyncLayoutOrders(const std::vector<std::unique_ptr<UIComponent>>& components) {
			auto existsInComponents = [&](UIComponent* candidate) {
				for (const auto& component : components) {
					if (component.get() == candidate) {
						return true;
					}
				}
				return false;
			};

			auto cleanup = [&](std::vector<UIComponent*>& items) {
				std::vector<UIComponent*> filtered;
				filtered.reserve(items.size());
				for (auto* item : items) {
					if (!item || !existsInComponents(item)) {
						continue;
					}
					if (std::find(filtered.begin(), filtered.end(), item) == filtered.end()) {
						filtered.push_back(item);
					}
				}
				items.swap(filtered);
			};

			cleanup(leftLayoutOrder_);
			cleanup(rightLayoutOrder_);
		}

	private:
		bool zOrderDirty_ = true;
		bool dynamicDirty_ = true;
		std::vector<UIComponent*> sortedComponents_;
		std::vector<UIComponent*> leftLayoutOrder_;
		std::vector<UIComponent*> rightLayoutOrder_;
		std::vector<UIComponent*> pendingHitIndexUpdates_;
	};

	template <typename THost>
	class EventDispatcher {
	public:
		UIComponent* ResolveModalComponent(const std::vector<std::unique_ptr<UIComponent>>& components, D2D1_POINT_2F point, bool captureOutside) const {
			UIComponent* best = nullptr;
			int bestZ = (std::numeric_limits<int>::min)();
			for (const auto& component : components) {
				if (!component || !component->Visible() || !component->HasOpenPopup()) {
					continue;
				}
				const bool popupHit = component->PopupHitTest(point);
				if (!captureOutside && !popupHit) {
					continue;
				}
				if (captureOutside && !component->CapturePointerOutsidePopup() && !popupHit) {
					continue;
				}
				if (component->ZIndex() >= bestZ) {
					best = component.get();
					bestZ = component->ZIndex();
				}
			}
			return best;
		}

		void HandleWin32Message(THost& host, HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) const {
			if (!host.graphics_.d2dFactory || host.components_.empty()) {
				return;
			}

			if (msg == WM_LBUTTONDOWN || msg == WM_IME_STARTCOMPOSITION || msg == WM_CHAR) {
				if (auto* focusedTextInput = dynamic_cast<detail::TextInput*>(host.focused_)) {
					focusedTextInput->BindImeWindow(hwnd);
				}
			}

			auto resolvePointerTarget = [&](D2D1_POINT_2F point, bool captureOutsideModal) -> UIComponent* {
				if (auto* modal = ResolveModalComponent(host.components_, point, captureOutsideModal)) {
					return modal;
				}
				return host.Pick(point);
			};

			auto cardScrollTarget = [&](D2D1_POINT_2F point) -> detail::ScrollArea* {
				if (host.rightCard_ && host.rightCard_->Visible() && host.rightCard_->HitScrollBar(point)) {
					return host.rightCard_;
				}
				if (host.leftCard_ && host.leftCard_->Visible() && host.leftCard_->HitScrollBar(point)) {
					return host.leftCard_;
				}
				return nullptr;
			};

			auto cardAtPoint = [&](D2D1_POINT_2F point) -> detail::ScrollArea* {
				if (host.rightCard_ && host.rightCard_->Visible() && UIComponent::PointInRect(host.rightCard_->Bounds(), point)) {
					return host.rightCard_;
				}
				if (host.leftCard_ && host.leftCard_->Visible() && UIComponent::PointInRect(host.leftCard_->Bounds(), point)) {
					return host.leftCard_;
				}
				return nullptr;
			};

			auto updateCardHoverState = [&](D2D1_POINT_2F point, UIComponent* target) {
				auto updateOneCard = [&](detail::ScrollArea* card) {
					if (!card || !card->Visible() || host.captured_ == card) {
						return;
					}
					if (target == card || UIComponent::PointInRect(card->Bounds(), point)) {
						card->CursorAt(point);
						card->MarkDirty();
					}
					else {
						card->OnHover(false);
					}
				};
				updateOneCard(host.leftCard_);
				updateOneCard(host.rightCard_);
			};

			D2D1_POINT_2F point = D2D1::Point2F();
			const bool hasMousePoint = msg == WM_MOUSEMOVE || msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_MOUSEWHEEL;
			if (msg == WM_MOUSEWHEEL) {
				POINT screenPoint{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
				ScreenToClient(hwnd, &screenPoint);
				point = D2D1::Point2F(static_cast<float>(screenPoint.x) / host.dpiScale_, static_cast<float>(screenPoint.y) / host.dpiScale_);
			}
			else if (hasMousePoint) {
				point = D2D1::Point2F(static_cast<float>(GET_X_LPARAM(lParam)) / host.dpiScale_, static_cast<float>(GET_Y_LPARAM(lParam)) / host.dpiScale_);
			}

			switch (msg) {
			case WM_MOUSEMOVE: {
				if (!host.PointInViewport(point)) {
					updateCardHoverState(point, nullptr);
					host.ClearHover();
					host.currentCursor_ = CursorKind::None;
					host.dynamicDirty_ = true;
					return;
				}
				UIComponent* target = host.captured_ ? host.captured_ : resolvePointerTarget(point, true);
				updateCardHoverState(point, target);
				host.UpdateHovered(target == host.leftCard_ || target == host.rightCard_ ? nullptr : target);
				if (cardScrollTarget(point)) {
					host.currentCursor_ = CursorKind::Arrow;
				}
				else {
					host.currentCursor_ = (target && target != host.leftCard_ && target != host.rightCard_) ? target->CursorAt(point) : CursorKind::Arrow;
					if (target) {
						target->MarkDirty();
					}
				}
				if (host.captured_) {
					const float previousScrollOffset = host.ScrollOffsetForCard(host.captured_);
					host.captured_->OnPointerMove(point);
					host.captured_->MarkDirty();
					host.RefreshCardLayoutIfScrollChanged(host.captured_, previousScrollOffset);
				}
				host.dynamicDirty_ = true;
				return;
			}
			case WM_LBUTTONDOWN: {
				if (!host.PointInViewport(point)) {
					host.UpdateFocused(nullptr);
					host.currentCursor_ = CursorKind::None;
					return;
				}
				if (auto* cardTarget = cardScrollTarget(point)) {
					host.UpdateFocused(nullptr);
					host.captured_ = cardTarget;
					updateCardHoverState(point, cardTarget);
					host.currentCursor_ = CursorKind::Arrow;
					const float previousScrollOffset = cardTarget->ScrollOffset();
					cardTarget->OnPointerDown(point);
					cardTarget->MarkDirty();
					host.RefreshCardLayoutIfScrollChanged(cardTarget, previousScrollOffset);
					host.dynamicDirty_ = true;
					return;
				}
				UIComponent* target = resolvePointerTarget(point, true);
				updateCardHoverState(point, target);
				host.currentCursor_ = (target && target != host.leftCard_ && target != host.rightCard_) ? target->CursorAt(point) : CursorKind::Arrow;
				host.UpdateFocused(target && target->IsFocusable() ? target : nullptr);
				if (auto* focusedTextInput = dynamic_cast<detail::TextInput*>(host.focused_)) {
					focusedTextInput->BindImeWindow(hwnd);
				}
				host.captured_ = target;
				if (target) {
					target->OnPointerDown(point);
					target->MarkDirty();
					host.dynamicDirty_ = true;
				}
				return;
			}
			case WM_LBUTTONUP: {
				if (host.captured_) {
					const float previousScrollOffset = host.ScrollOffsetForCard(host.captured_);
					host.captured_->OnPointerUp(point);
					host.captured_->MarkDirty();
					host.RefreshCardLayoutIfScrollChanged(host.captured_, previousScrollOffset);
					host.captured_ = nullptr;
					UIComponent* target = host.PointInViewport(point) ? resolvePointerTarget(point, true) : nullptr;
					updateCardHoverState(point, target);
					host.UpdateHovered(target == host.leftCard_ || target == host.rightCard_ ? nullptr : target);
					if (host.PointInViewport(point) && cardScrollTarget(point)) {
						host.currentCursor_ = CursorKind::Arrow;
					}
					else {
						host.currentCursor_ = (target && target != host.leftCard_ && target != host.rightCard_) ? target->CursorAt(point) : (host.PointInViewport(point) ? CursorKind::Arrow : CursorKind::None);
						if (target) {
							target->MarkDirty();
						}
					}
					host.dynamicDirty_ = true;
				}
				return;
			}
			case WM_MOUSELEAVE: {
				updateCardHoverState(point, nullptr);
				host.ClearHover();
				host.currentCursor_ = CursorKind::None;
				host.dynamicDirty_ = true;
				return;
			}
			case WM_MOUSEWHEEL: {
				const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
				if (auto* modal = ResolveModalComponent(host.components_, point, false)) {
					if (modal->OnMouseWheel(delta, point)) {
						modal->MarkDirty();
						host.dynamicDirty_ = true;
						return;
					}
				}

				std::vector<UIComponent*> candidates;
				host.hitIndex_.GatherCandidates(point, candidates);
				std::ranges::sort(candidates, [](const UIComponent* lhs, const UIComponent* rhs) {
					return lhs && rhs ? lhs->ZIndex() > rhs->ZIndex() : lhs != nullptr;
				});

				for (auto* target : candidates) {
					if (target && target->OnMouseWheel(delta, point)) {
						target->MarkDirty();
						host.dynamicDirty_ = true;
						return;
					}
				}

				if (auto* card = cardAtPoint(point)) {
					const float previousScrollOffset = card->ScrollOffset();
					if (card->OnMouseWheel(delta, point)) {
						card->MarkDirty();
						host.RefreshCardLayoutIfScrollChanged(card, previousScrollOffset);
						host.dynamicDirty_ = true;
					}
				}
				return;
			}
			case WM_CHAR:
				if (host.focused_) {
					host.focused_->OnChar(static_cast<wchar_t>(wParam));
					host.focused_->MarkDirty();
					host.dynamicDirty_ = true;
				}
				return;
			case WM_IME_STARTCOMPOSITION:
				if (host.focused_) {
					host.focused_->OnImeStart(hwnd);
					host.focused_->MarkDirty();
					host.dynamicDirty_ = true;
				}
				return;
			case WM_IME_COMPOSITION:
				if (host.focused_) {
					host.focused_->OnImeComposition(hwnd, lParam);
					host.focused_->MarkDirty();
					host.dynamicDirty_ = true;
				}
				return;
			case WM_IME_ENDCOMPOSITION:
				if (host.focused_) {
					host.focused_->OnImeEnd(hwnd);
					host.focused_->MarkDirty();
					host.dynamicDirty_ = true;
				}
				return;
			case WM_IME_NOTIFY: {
				return;
			}
			case WM_APP_SYNC_TEXTSTORE_STATE: {
				if (auto* textInput = dynamic_cast<detail::TextInput*>(host.focused_)) {
					textInput->SyncFromSharedTextStore();
					textInput->MarkDirty();
					host.dynamicDirty_ = true;
				}
				return;
			}
			default:
				return;
			}
		}

		bool HandleKeyDown(THost& host, WPARAM key, const KeyModifiers& modifiers) const {
			if (host.focusOrder_.empty()) {
				return false;
			}
			if (key == VK_TAB) {
				std::vector<UIComponent*> focusable;
				for (auto* component : host.focusOrder_) {
					if (component && component->CanFocus()) {
						focusable.push_back(component);
					}
				}
				if (focusable.empty()) {
					return false;
				}
				auto it = std::ranges::find(focusable, host.focused_);
				if (it == focusable.end()) {
					host.UpdateFocused(focusable.front());
				}
				else {
					++it;
					if (it == focusable.end()) {
						it = focusable.begin();
					}
					host.UpdateFocused(*it);
				}
				host.dynamicDirty_ = true;
				return true;
			}
			if (host.focused_) {
				host.focused_->OnKeyDown(key, modifiers);
				host.focused_->MarkDirty();
				host.dynamicDirty_ = true;
				return true;
			}
			return false;
		}
	};

	template <typename THost>
	class RenderEngine {
	public:
		void Render(THost& host, ID2D1DeviceContext* context) {
			host.lastFrameCacheRebuildCount_ = 0;
			host.lastFrameRenderedComponentCount_ = 0;
			RefreshComponentClipOwners(host);
			UpdateZOrderIfDirty(host);
			UpdateStaticSegments(host, context);
			auto tasks = GenerateDrawTasks(host.sortedComponents_, staticSegments_, componentClipOwners_);
			for (const auto& task : tasks) {
				if (std::holds_alternative<DrawStaticSegment>(task)) {
					const auto& staticTask = std::get<DrawStaticSegment>(task);
					if (staticTask.commandList) {
						context->DrawImage(staticTask.commandList);
					}
					host.lastFrameRenderedComponentCount_ += static_cast<int>(staticTask.componentCount);
					continue;
				}
				RenderDynamicTask(context, std::get<DrawDynamicControl>(task), host);
			}
		}

		bool NeedsRenderOrderRefresh(const THost& host) const {
			if (host.zOrderDirty_) {
				return true;
			}
			size_t visibleCount = 0;
			for (const auto& component : host.components_) {
				if (component && component->Visible()) {
					++visibleCount;
				}
			}
			if (visibleCount != host.sortedComponents_.size()) {
				return true;
			}
			for (size_t index = 0; index < host.sortedComponents_.size(); ++index) {
				auto* component = host.sortedComponents_[index];
				if (!component || !component->Visible()) {
					return true;
				}
				if (index > 0 && host.sortedComponents_[index - 1] && host.sortedComponents_[index - 1]->ZIndex() > component->ZIndex()) {
					return true;
				}
			}
			return false;
		}

		void InvalidateStaticCaches() {
			staticSegments_.clear();
			componentClipOwners_.clear();
			cacheGeneration_++;
		}

	private:
		using CardSurface = detail::ScrollArea;

		struct RenderEntry {
			UIComponent* component = nullptr;
			CardSurface* clipOwner = nullptr;

			bool operator==(const RenderEntry& other) const {
				return component == other.component && clipOwner == other.clipOwner;
			}
		};

		struct DrawStaticSegment {
			ID2D1CommandList* commandList = nullptr;
			size_t componentCount = 0;
		};

		struct DrawDynamicControl {
			RenderEntry entry{};
		};

		using DrawTask = std::variant<DrawStaticSegment, DrawDynamicControl>;

		struct StaticSegment {
			std::vector<RenderEntry> entries;
			ComPtr<ID2D1CommandList> commandList;
		};

		static Generator<DrawTask> GenerateDrawTasks(
			std::vector<UIComponent*> sortedSnapshot,
			std::vector<StaticSegment> staticSegmentsSnapshot,
			std::unordered_map<UIComponent*, CardSurface*> clipOwnersSnapshot) {
			auto clipOwnerFor = [&](UIComponent* component) -> CardSurface* {
				auto found = clipOwnersSnapshot.find(component);
				return found == clipOwnersSnapshot.end() ? nullptr : found->second;
			};

			size_t segmentIndex = 0;
			for (size_t index = 0; index < sortedSnapshot.size();) {
				auto* component = sortedSnapshot[index];
				if (!component) {
					++index;
					continue;
				}
				if (component->IsDynamic()) {
					co_yield DrawDynamicControl{ RenderEntry{ component, clipOwnerFor(component) } };
					++index;
					continue;
				}

				const size_t segmentStart = index;
				while (index < sortedSnapshot.size() && sortedSnapshot[index] && !sortedSnapshot[index]->IsDynamic()) {
					++index;
				}
				const size_t segmentCount = index - segmentStart;
				if (segmentIndex < staticSegmentsSnapshot.size() && staticSegmentsSnapshot[segmentIndex].commandList) {
					co_yield DrawStaticSegment{ staticSegmentsSnapshot[segmentIndex].commandList.Get(), segmentCount };
				}
				else {
					for (size_t itemIndex = segmentStart; itemIndex < index; ++itemIndex) {
						auto* staticComponent = sortedSnapshot[itemIndex];
						if (staticComponent) {
							co_yield DrawDynamicControl{ RenderEntry{ staticComponent, clipOwnerFor(staticComponent) } };
						}
					}
				}
				++segmentIndex;
			}
		}

		void RefreshComponentClipOwners(THost& host) {
			componentClipOwners_.clear();
			AssignClipOwners(host.leftLayoutOrder_, host.leftCard_);
			AssignClipOwners(host.rightLayoutOrder_, host.rightCard_);
			for (const auto& component : host.components_) {
				if (!component || !component->Visible()) {
					continue;
				}
				auto* parent = component->Parent();
				auto* parentCard = dynamic_cast<CardSurface*>(parent);
				if (parentCard && parentCard->Visible()) {
					componentClipOwners_[component.get()] = parentCard;
				}
			}
		}

		void AssignClipOwners(const std::vector<UIComponent*>& items, CardSurface* card) {
			if (!card || !card->Visible()) {
				return;
			}
			for (auto* item : items) {
				if (!item || !item->Visible() || item->HasOpenPopup()) {
					continue;
				}
				componentClipOwners_[item] = card;
			}
		}

		void UpdateZOrderIfDirty(THost& host) {
			if (!NeedsRenderOrderRefresh(host)) {
				return;
			}
			host.sortedComponents_.clear();
			host.sortedComponents_.reserve(host.components_.size());
			for (const auto& component : host.components_) {
				if (component && component->Visible()) {
					host.sortedComponents_.push_back(component.get());
				}
			}
			std::stable_sort(host.sortedComponents_.begin(), host.sortedComponents_.end(), [](const UIComponent* lhs, const UIComponent* rhs) {
				return lhs->ZIndex() < rhs->ZIndex();
			});
			host.zOrderDirty_ = false;
			host.hitIndexDirty_ = true;
			if (!host.HasLayoutDirty()) {
				host.RebuildHitIndex();
			}
		}

		CardSurface* ClipOwnerForComponent(UIComponent* component) const {
			auto found = componentClipOwners_.find(component);
			return found == componentClipOwners_.end() ? nullptr : found->second;
		}

		bool RenderEntryWithClip(ID2D1DeviceContext* context, const RenderEntry& entry, THost& host) {
			if (!context || !entry.component || !entry.component->Visible()) {
				return false;
			}
			const bool useClip = entry.clipOwner && entry.clipOwner->Visible();
			if (useClip) {
				context->PushAxisAlignedClip(entry.clipOwner->ContentClipBounds(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
			}
			const bool rebuilt = entry.component->RenderCached(context);
			if (useClip) {
				context->PopAxisAlignedClip();
			}
			(void)host;
			return rebuilt;
		}

		void RenderDynamicTask(ID2D1DeviceContext* context, const DrawDynamicControl& task, THost& host) {
			if (RenderEntryWithClip(context, task.entry, host)) {
				++host.lastFrameCacheRebuildCount_;
			}
			++host.lastFrameRenderedComponentCount_;
		}

		bool SameSegmentEntries(const std::vector<RenderEntry>& lhs, const std::vector<RenderEntry>& rhs) const {
			if (lhs.size() != rhs.size()) {
				return false;
			}
			for (size_t index = 0; index < lhs.size(); ++index) {
				if (!(lhs[index] == rhs[index])) {
					return false;
				}
			}
			return true;
		}

		bool SegmentNeedsRebuild(const StaticSegment& segment) const {
			if (!segment.commandList) {
				return true;
			}
			for (const auto& entry : segment.entries) {
				if (!entry.component || !entry.component->Visible() || entry.component->NeedsCacheRefresh() || entry.component->NeedsRedraw()) {
					return true;
				}
			}
			return false;
		}

		void RebuildStaticSegment(ID2D1DeviceContext* context, StaticSegment& segment, THost& host) {
			if (!context) {
				return;
			}
			ComPtr<ID2D1Image> previousTarget;
			context->GetTarget(&previousTarget);
			segment.commandList.Reset();
			context->CreateCommandList(&segment.commandList);
			if (!segment.commandList) {
				return;
			}
			context->SetTarget(segment.commandList.Get());
			for (const auto& entry : segment.entries) {
				if (RenderEntryWithClip(context, entry, host)) {
					++host.lastFrameCacheRebuildCount_;
				}
			}
			context->SetTarget(previousTarget.Get());
			segment.commandList->Close();
		}

		void UpdateStaticSegments(THost& host, ID2D1DeviceContext* context) {
			std::vector<StaticSegment> updatedSegments;
			updatedSegments.reserve(staticSegments_.size());
			size_t previousSegmentIndex = 0;
			for (size_t index = 0; index < host.sortedComponents_.size();) {
				auto* component = host.sortedComponents_[index];
				if (!component) {
					++index;
					continue;
				}
				if (component->IsDynamic()) {
					++index;
					continue;
				}

				StaticSegment segment;
				while (index < host.sortedComponents_.size() && host.sortedComponents_[index] && !host.sortedComponents_[index]->IsDynamic()) {
					auto* staticComponent = host.sortedComponents_[index];
					segment.entries.push_back(RenderEntry{ staticComponent, ClipOwnerForComponent(staticComponent) });
					++index;
				}

				if (previousSegmentIndex < staticSegments_.size() && SameSegmentEntries(staticSegments_[previousSegmentIndex].entries, segment.entries)) {
					segment.commandList = staticSegments_[previousSegmentIndex].commandList;
				}
				if (SegmentNeedsRebuild(segment)) {
					RebuildStaticSegment(context, segment, host);
				}
				updatedSegments.push_back(std::move(segment));
				++previousSegmentIndex;
			}
			staticSegments_ = std::move(updatedSegments);
		}

		std::vector<StaticSegment> staticSegments_;
		std::unordered_map<UIComponent*, CardSurface*> componentClipOwners_;
		size_t cacheGeneration_ = 1;
	};

	class DemoUiHost {
	public:
		DemoUiHost(GraphicsContext graphics, HostCallbacks callbacks)
			: graphics_(std::move(graphics)), callbacks_(std::move(callbacks)) {
			animationSystem_.Initialize();
			InitializeResources();
		}

		virtual ~DemoUiHost() = default;

		void SetTextInputFocusChangedCallback(std::function<void(fusion::ui::detail::TextInput*)> cb) {
			textInputFocusChanged_ = std::move(cb);

		}

		void InitializeScene() {
			BuildScene();
			RebuildSceneGraph();
		}

		bool AddSceneComponent(std::string id, std::unique_ptr<UIComponent> component, SceneGraph::Lane lane, bool focusable) {
			if (!component || sceneGraph_.FindById(id)) {
				return false;
			}
			UIComponent* raw = component.get();
			raw->AttachAnimationSystem(&animationSystem_);
			components_.push_back(std::move(component));
			sceneGraph_.AddNode(std::move(id), raw, raw->Parent(), lane, focusable);
			SyncOrdersFromSceneGraph();
			MarkLayoutDirty(kLayoutDirtyStructure | kLayoutDirtySize);
			hitIndexDirty_ = true;
			zOrderDirty_ = true;
			dynamicDirty_ = true;
			return true;
		}

		bool MoveSceneComponent(UIComponent* component, SceneGraph::Lane lane) {
			if (!sceneGraph_.MoveNode(component, lane)) {
				return false;
			}
			SyncOrdersFromSceneGraph();
			MarkLayoutDirty(kLayoutDirtyStructure | kLayoutDirtySize);
			zOrderDirty_ = true;
			dynamicDirty_ = true;
			return true;
		}

		bool RemoveSceneComponentById(const std::string& id) {
			UIComponent* target = sceneGraph_.FindById(id);
			if (!target) {
				return false;
			}
			auto it = std::remove_if(components_.begin(), components_.end(), [target](const std::unique_ptr<UIComponent>& component) {
				return component.get() == target;
			});
			if (it == components_.end()) {
				return false;
			}
			components_.erase(it, components_.end());
			sceneGraph_.RemoveById(id);
			SyncOrdersFromSceneGraph();
			if (hovered_ == target) hovered_ = nullptr;
			if (focused_ == target) {
				if (textInputFocusChanged_) {
					textInputFocusChanged_(nullptr);
				}
				focused_ = nullptr;
			}
			if (captured_ == target) captured_ = nullptr;
			MarkLayoutDirty(kLayoutDirtyStructure | kLayoutDirtySize);
			hitIndexDirty_ = true;
			zOrderDirty_ = true;
			dynamicDirty_ = true;
			return true;
		}

		CursorKind CurrentCursor() const {
			return currentCursor_;
		}

		bool NeedsRedraw() const {
			return dirtyManager_.NeedsRedraw(HasLayoutDirty(), HasDirtyComponents(), renderEngine_.NeedsRenderOrderRefresh(*this));
		}

		bool NeedsContinuousRedraw() const {
			return NeedsRedraw() || animationSystem_.HasRunningAnimations() || HasPendingFrameTicks();
		}

		D2D1_RECT_F VisibleUiBounds() const {
			return visibleUiBounds_;
		}

		void UpdateViewport(const D2D1_RECT_F& viewport, float dpiScale) {
			if (viewport.left != viewport_.left || viewport.top != viewport_.top || viewport.right != viewport_.right || viewport.bottom != viewport_.bottom || dpiScale != dpiScale_) {
				const D2D1_RECT_F previousViewport = viewport_;
				viewport_ = viewport;
				dpiScale_ = dpiScale;
				MarkLayoutDirty(kLayoutDirtySize);
				if (!hitIndex_.ContainsBounds(previousViewport) || !hitIndex_.ContainsBounds(viewport_)) {
					hitIndexDirty_ = true;
				}
				zOrderDirty_ = true;
				dynamicDirty_ = true;
			}
		}

		void HandleWin32Message(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
			eventDispatcher_.HandleWin32Message(*this, hwnd, msg, wParam, lParam);
		}

		bool HandleKeyDown(WPARAM key, const KeyModifiers& modifiers) {
			return eventDispatcher_.HandleKeyDown(*this, key, modifiers);
		}

		void UpdateAnimationProgress(float normalizedProgress) {
			progressAnimation_.ObserveValue((std::clamp)(normalizedProgress, 0.0f, 1.0f));
			if (progressBar_) {
				progressBar_->MarkDirty();
			}
			dynamicDirty_ = true;
		}

		void Render(ID2D1DeviceContext* context = nullptr) {
			auto* targetContext = context ? context : graphics_.d2dContext.Get();
			if (!targetContext) {
				return;
			}
			animationSystem_.Update();
			if (HasLayoutDirty()) {
				Arrange();
			}
			renderEngine_.Render(*this, targetContext);
#ifndef NDEBUG
			RenderCacheDiagnostics(targetContext);
#endif
			dynamicDirty_ = false;
		}

	private:
		using TextBlock = detail::TextBlock;
		using ExpandableNote = detail::ExpandableNote;
		using ScrollArea = detail::ScrollArea;
		using CardSurface = detail::ScrollArea;
		using Button = detail::Button;
		using ImageFrame = detail::ImageFrame;
		using ImageButton = detail::ImageButton;
		using Checkbox = detail::Checkbox;
		using RadioButton = detail::RadioButton;
		using Slider = detail::Slider;
		using ProgressBar = detail::ProgressBar;
		using TextInput = detail::TextInput;
		using ListBox = detail::ListBox;
		using ChipStrip = detail::ChipStrip;
		using ComboBox = detail::ComboBox;
		using ScrollBar = detail::ScrollBar;
		using Knob = detail::Knob;
		using ScrollOrientation = detail::ScrollOrientation;

		void RebuildSceneGraph() {
			auto contains = [](const std::vector<UIComponent*>& items, UIComponent* target) {
				return std::find(items.begin(), items.end(), target) != items.end();
			};

			sceneGraph_.Clear();
			size_t index = 0;
			for (const auto& component : components_) {
				if (!component) {
					continue;
				}
				UIComponent* raw = component.get();
				SceneGraph::Lane lane = SceneGraph::Lane::Floating;
				if (contains(leftLayoutOrder_, raw)) {
					lane = SceneGraph::Lane::LeftCard;
				}
				else if (contains(rightLayoutOrder_, raw)) {
					lane = SceneGraph::Lane::RightCard;
				}
				const bool focusable = contains(focusOrder_, raw);
				sceneGraph_.AddNode(MakeSceneNodeId(index++), raw, raw->Parent(), lane, focusable);
			}
			SyncOrdersFromSceneGraph();
		}

		void SyncOrdersFromSceneGraph() {
			leftLayoutOrder_ = sceneGraph_.LaneOrder(SceneGraph::Lane::LeftCard);
			rightLayoutOrder_ = sceneGraph_.LaneOrder(SceneGraph::Lane::RightCard);
			focusOrder_ = sceneGraph_.FocusOrder();
			dirtyManager_.SyncLayoutOrders(components_);

			std::vector<UIComponent*> filteredFocus;
			filteredFocus.reserve(focusOrder_.size());
			for (auto* component : focusOrder_) {
				if (component && ExistsInComponents(component)) {
					filteredFocus.push_back(component);
				}
			}
			focusOrder_.swap(filteredFocus);
		}

		bool ExistsInComponents(UIComponent* candidate) const {
			for (const auto& component : components_) {
				if (component.get() == candidate) {
					return true;
				}
			}
			return false;
		}

		static std::string MakeSceneNodeId(size_t index) {
			return std::string("component_") + std::to_string(index);
		}

		void RenderCacheDiagnostics(ID2D1DeviceContext* context) {
#ifndef NDEBUG
			if (!context || !captionFormat_) {
				return;
			}
			const D2D1_RECT_F panel = D2D1::RectF(viewport_.right - 228.0f, viewport_.top + 4.0f, viewport_.right - 8.0f, viewport_.top + 20.0f);
			context->FillRoundedRectangle(D2D1::RoundedRect(panel, 8.0f, 8.0f), detail::PrepareSharedBrush(context, detail::SharedBrushSlot::Primary, detail::MakeColor(1.0f, 1.0f, 1.0f, 0.82f)));
			context->DrawRoundedRectangle(D2D1::RoundedRect(panel, 8.0f, 8.0f), detail::PrepareSharedBrush(context, detail::SharedBrushSlot::Secondary, detail::MakeColor(0.89f, 0.89f, 0.91f, 1.0f)), 1.0f);
			std::wstringstream ss;
			ss << L"Dirty redraws " << lastFrameCacheRebuildCount_ << L" / " << lastFrameRenderedComponentCount_;
			detail::DrawStyledText(context, graphics_.dwriteFactory.Get(), captionFormat_.Get(), detail::PrepareSharedBrush(context, detail::SharedBrushSlot::Tertiary, detail::MakeColor(0.09f, 0.09f, 0.11f, 1.0f)), ss.str(), D2D1::RectF(panel.left + 10.0f, panel.top + 1.0f, panel.right - 10.0f, panel.bottom - 1.0f));
#else
			(void)context;
#endif
		}

		bool RectEquals(const D2D1_RECT_F& lhs, const D2D1_RECT_F& rhs) const {
			return detail::NearlyEqual(lhs.left, rhs.left, 0.01f)
				&& detail::NearlyEqual(lhs.top, rhs.top, 0.01f)
				&& detail::NearlyEqual(lhs.right, rhs.right, 0.01f)
				&& detail::NearlyEqual(lhs.bottom, rhs.bottom, 0.01f);
		}

		bool ApplyArrangedBounds(UIComponent* component, const D2D1_RECT_F& bounds) {
			if (!component) {
				return false;
			}
			auto remembered = lastLayoutBounds_.find(component);
			if (remembered != lastLayoutBounds_.end() && RectEquals(remembered->second, bounds)) {
				return false;
			}
			lastLayoutBounds_[component] = bounds;
			component->bounds = bounds;
			QueueHitIndexUpdate(component);
			return true;
		}

		bool UpdateComponentVisibility(UIComponent* component, bool visible) {
			if (!component || component->Visible() == visible) {
				return false;
			}
			component->visible = visible;
			QueueHitIndexUpdate(component);
			zOrderDirty_ = true;
			return true;
		}

		std::span<UIComponent*> LayoutItemsForCard(CardSurface* card) {
			if (card == leftCard_) {
				return std::span<UIComponent*>(leftLayoutOrder_.data(), leftLayoutOrder_.size());
			}
			if (card == rightCard_) {
				return std::span<UIComponent*>(rightLayoutOrder_.data(), rightLayoutOrder_.size());
			}
			return {};
		}

		float ScrollOffsetForCard(UIComponent* component) const {
			auto* card = dynamic_cast<CardSurface*>(component);
			return card ? card->ScrollOffset() : -1.0f;
		}

		void QueueHitIndexUpdate(UIComponent* component) {
			if (component) {
				pendingHitIndexUpdates_.push_back(component);
			}
		}

		void QueueHitIndexUpdates(std::span<UIComponent*> items) {
			for (auto* item : items) {
				if (item) {
					pendingHitIndexUpdates_.push_back(item);
				}
			}
		}

		void FlushHitIndexUpdates() {
			for (size_t index = 0; index < pendingHitIndexUpdates_.size(); ++index) {
				auto* component = pendingHitIndexUpdates_[index];
				if (!component) {
					continue;
				}
				bool seenEarlier = false;
				for (size_t previous = 0; previous < index; ++previous) {
					if (pendingHitIndexUpdates_[previous] == component) {
						seenEarlier = true;
						break;
					}
				}
				if (!seenEarlier) {
					hitIndex_.Upsert(component);
				}
			}
			pendingHitIndexUpdates_.clear();
			hitIndexDirty_ = false;
		}

		void RefreshCardLayout(CardSurface* card) {
			if (!card) {
				return;
			}
			ArrangeCard(card, LayoutItemsForCard(card));
			QueueHitIndexUpdate(card);
			QueueHitIndexUpdates(LayoutItemsForCard(card));
			FlushHitIndexUpdates();
		}

		void RefreshCardLayoutIfScrollChanged(UIComponent* component, float previousScrollOffset) {
			auto* card = dynamic_cast<CardSurface*>(component);
			if (!card || previousScrollOffset < 0.0f) {
				return;
			}
			if (!detail::NearlyEqual(previousScrollOffset, card->ScrollOffset(), 0.05f)) {
				RefreshCardLayout(card);
			}
		}

		void ArrangeCard(CardSurface* card, std::span<UIComponent*> items) {
			if (!card) {
				return;
			}
			for (auto* item : items) {
				if (!item) {
					continue;
				}
				item->parent = card;
				item->SetLayoutManaged(true);
			}
			float contentHeight = layout_->Arrange(items, card->LayoutBounds(false), dpiScale_, card->ScrollOffset());
			card->RefreshContentMetrics(contentHeight);
			if (card->ShouldReserveVerticalScrollBar()) {
				const float arrangedOffset = card->ScrollOffset();
				contentHeight = layout_->Arrange(items, card->LayoutBounds(true), dpiScale_, arrangedOffset);
				card->RefreshContentMetrics(contentHeight);
				if (card->ScrollOffset() != arrangedOffset) {
					layout_->Arrange(items, card->LayoutBounds(card->ShouldReserveVerticalScrollBar()), dpiScale_, card->ScrollOffset());
				}
			}
			lastCardContentHeight_[card] = contentHeight;
			QueueHitIndexUpdates(items);
		}

		bool CanApplyFastSizeOnlyLayout(CardSurface* card, const D2D1_RECT_F& bounds, bool visible) const {
			if (!card || card->Visible() != visible) {
				return false;
			}
			if (!visible) {
				return true;
			}
			auto it = lastCardContentHeight_.find(card);
			if (it == lastCardContentHeight_.end()) {
				return false;
			}
			const auto& current = card->Bounds();
			return detail::NearlyEqual(current.left, bounds.left, 0.01f)
				&& detail::NearlyEqual(current.top, bounds.top, 0.01f)
				&& detail::NearlyEqual(current.right, bounds.right, 0.01f);
		}

		bool TryApplyFastSizeLayout(bool twoColumn, const D2D1_RECT_F& leftCardBounds, const D2D1_RECT_F& rightCardBounds) {
			if (!HasLayoutDirty(kLayoutDirtySize)) {
				return false;
			}
			const bool leftVisible = twoColumn;
			const bool rightVisible = true;
			if (!CanApplyFastSizeOnlyLayout(leftCard_, leftCardBounds, leftVisible)
				|| !CanApplyFastSizeOnlyLayout(rightCard_, rightCardBounds, rightVisible)) {
				return false;
			}

			if (leftVisible) {
				ApplyArrangedBounds(leftCard_, leftCardBounds);
				leftCard_->RefreshContentMetrics(lastCardContentHeight_[leftCard_]);
			}
			ApplyArrangedBounds(rightCard_, rightCardBounds);
			rightCard_->RefreshContentMetrics(lastCardContentHeight_[rightCard_]);

			visibleUiBounds_ = D2D1::RectF();
			if (leftVisible) {
				visibleUiBounds_ = leftCard_->Bounds();
			}
			if (rightVisible) {
				visibleUiBounds_ = visibleUiBounds_.right > visibleUiBounds_.left ? detail::UnionRect(visibleUiBounds_, rightCard_->Bounds()) : rightCard_->Bounds();
			}

			if (hitIndexDirty_) {
				RebuildHitIndex();
			}
			else {
				FlushHitIndexUpdates();
			}
			layoutDirtyFlags_ = kLayoutDirtyNone;
			zOrderDirty_ = true;
			return true;
		}

		void InitializeResources() {
			if (!graphics_.d2dContext || !graphics_.dwriteFactory) {
				return;
			}
			detail::EnsureSharedBrushPool(graphics_.d2dContext.Get());

			graphics_.dwriteFactory->CreateTextFormat(L"Segoe UI Semibold", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 20.0f, L"en-us", &titleFormat_);
			graphics_.dwriteFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.0f, L"en-us", &buttonFormat_);
			graphics_.dwriteFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.0f, L"en-us", &bodyFormat_);
			graphics_.dwriteFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.0f, L"en-us", &fieldFormat_);
			graphics_.dwriteFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"en-us", &captionFormat_);
			if (titleFormat_) titleFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
			if (buttonFormat_) buttonFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
			if (bodyFormat_) bodyFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
			if (fieldFormat_) fieldFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
			if (captionFormat_) captionFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
		}

	protected:
		virtual void BuildScene() {
		}

		void BuildDefaultScene() {
			layout_ = std::make_unique<VerticalStackLayout>(24.0f, 8.0f);
			components_.clear();
			leftLayoutOrder_.clear();
			rightLayoutOrder_.clear();
			focusOrder_.clear();

			const auto panelColor = detail::MakeColor(0.988f, 0.988f, 0.992f, 0.98f);
			const auto outlineColor = detail::MakeColor(0.89f, 0.89f, 0.91f, 1.0f);
			const auto accentColor = detail::MakeColor(0.106f, 0.165f, 0.325f, 1.0f);
			const auto accentSoftColor = detail::MakeColor(0.106f, 0.165f, 0.325f, 0.14f);
			const auto textColor = detail::MakeColor(0.09f, 0.09f, 0.11f, 1.0f);
			const auto mutedTextColor = detail::MakeColor(0.45f, 0.45f, 0.50f, 1.0f);
			const auto surfaceColor = detail::MakeColor(1.0f, 1.0f, 1.0f, 1.0f);
			const auto surfaceAltColor = detail::MakeColor(0.964f, 0.965f, 0.973f, 1.0f);
			const auto primaryColor = detail::MakeColor(0.09f, 0.09f, 0.11f, 1.0f);

			auto selectedAimStyle = std::make_shared<Property<int>>(0);

			auto leftCard = std::make_unique<CardSurface>(panelColor, outlineColor, accentColor, accentSoftColor);
			leftCard->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth, 540.0f);
			leftCard->zIndex = 0;
			leftCard_ = leftCard.get();
			components_.push_back(std::move(leftCard));

			auto rightCard = std::make_unique<CardSurface>(panelColor, outlineColor, accentColor, accentSoftColor);
			rightCard->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth, 540.0f);
			rightCard->zIndex = 0;
			rightCard_ = rightCard.get();
			components_.push_back(std::move(rightCard));

			auto title = std::make_unique<TextBlock>(L"Command Surface", graphics_.dwriteFactory, titleFormat_, textColor);
			title->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 34.0f);
			title->zIndex = 1;
			leftLayoutOrder_.push_back(title.get());
			components_.push_back(std::move(title));

			auto subtitle = std::make_unique<TextBlock>(L"Radix / shadcn inspired tokens, focus rings, clipped surfaces and composite widgets.", graphics_.dwriteFactory, captionFormat_, mutedTextColor);
			subtitle->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 32.0f);
			subtitle->zIndex = 1;
			subtitle->styledRanges = {
				StyledTextRange{ 0, 16, TextStyle{.fontFamily = L"Segoe UI", .fontSize = 12.0f, .weight = DWRITE_FONT_WEIGHT_SEMI_BOLD, .style = DWRITE_FONT_STYLE_NORMAL, .stretch = DWRITE_FONT_STRETCH_NORMAL, .color = detail::MakeColor(0.45f, 0.45f, 0.50f, 1.0f), .underline = false, .strikethrough = false, .horizontalAlign = HorizontalAlign::Left, .verticalAlign = VerticalAlign::Top, .locale = L"en-us" } },
				StyledTextRange{ 17, 7, TextStyle{.fontFamily = L"Segoe UI", .fontSize = 12.0f, .weight = DWRITE_FONT_WEIGHT_NORMAL, .style = DWRITE_FONT_STYLE_ITALIC, .stretch = DWRITE_FONT_STRETCH_NORMAL, .color = detail::MakeColor(0.45f, 0.45f, 0.50f, 1.0f), .underline = true, .strikethrough = false, .horizontalAlign = HorizontalAlign::Left, .verticalAlign = VerticalAlign::Top, .locale = L"en-us" } }
				};
			leftLayoutOrder_.push_back(subtitle.get());
			components_.push_back(std::move(subtitle));

			auto preview = std::make_unique<ImageFrame>(outlineColor, accentColor, surfaceAltColor);
			preview->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 110.0f);
			preview->zIndex = 1;
			preview_ = preview.get();
			leftLayoutOrder_.push_back(preview.get());
			components_.push_back(std::move(preview));

			auto previewButton = std::make_unique<ImageButton>(L"Open Preview", graphics_.dwriteFactory, buttonFormat_, surfaceColor, accentColor, outlineColor, textColor, [this]() {
				UpdateStatus(L"Image button activated from the header-only UI host.");
				});
			previewButton->horizontalAlign = HorizontalAlign::Left;
			previewButton->verticalAlign = VerticalAlign::Center;
			previewButton->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 46.0f);
			previewButton->zIndex = 3;
			focusOrder_.push_back(previewButton.get());
			leftLayoutOrder_.push_back(previewButton.get());
			components_.push_back(std::move(previewButton));

			auto resetButton = std::make_unique<Button>(L"Reset Canvas", graphics_.dwriteFactory, buttonFormat_, primaryColor, surfaceAltColor, outlineColor, surfaceColor, [this]() {
				if (callbacks_.onResetCanvas) {
					callbacks_.onResetCanvas();
				}
				UpdateStatus(L"Reset requested from the native UI layer.");
				}, true);
			resetButton->horizontalAlign = HorizontalAlign::Center;
			resetButton->verticalAlign = VerticalAlign::Center;
			resetButton->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, detail::kControlHeight);
			resetButton->zIndex = 3;
			focusOrder_.push_back(resetButton.get());
			leftLayoutOrder_.push_back(resetButton.get());
			components_.push_back(std::move(resetButton));

			auto checkbox = std::make_unique<Checkbox>(L"Mirror show-grid state", graphics_.dwriteFactory, bodyFormat_, surfaceColor, accentColor, textColor, outlineColor, true, [this](bool checked) {
				if (callbacks_.onGridChanged) {
					callbacks_.onGridChanged(checked);
				}
				UpdateStatus(checked ? L"Grid enabled from checkbox." : L"Grid disabled from checkbox.");
				});
			checkbox->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, detail::kControlHeight);
			checkbox->zIndex = 3;
			focusOrder_.push_back(checkbox.get());
			leftLayoutOrder_.push_back(checkbox.get());
			components_.push_back(std::move(checkbox));

			auto radio0 = std::make_unique<RadioButton>(L"Aim style 0: ring", graphics_.dwriteFactory, bodyFormat_, surfaceColor, accentColor, textColor, outlineColor, selectedAimStyle, 0, [this](int value) {
				if (callbacks_.onAimStyleChanged) callbacks_.onAimStyleChanged(value);
				UpdateStatus(L"Aim style switched to ring mode.");
				});
			radio0->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, detail::kControlHeight);
			radio0->zIndex = 3;
			focusOrder_.push_back(radio0.get());
			leftLayoutOrder_.push_back(radio0.get());
			components_.push_back(std::move(radio0));

			auto radio1 = std::make_unique<RadioButton>(L"Aim style 1: dot", graphics_.dwriteFactory, bodyFormat_, surfaceColor, accentColor, textColor, outlineColor, selectedAimStyle, 1, [this](int value) {
				if (callbacks_.onAimStyleChanged) callbacks_.onAimStyleChanged(value);
				UpdateStatus(L"Aim style switched to dot mode.");
				});
			radio1->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, detail::kControlHeight);
			radio1->zIndex = 3;
			focusOrder_.push_back(radio1.get());
			leftLayoutOrder_.push_back(radio1.get());
			components_.push_back(std::move(radio1));

			auto radio2 = std::make_unique<RadioButton>(L"Aim style 2: triangle", graphics_.dwriteFactory, bodyFormat_, surfaceColor, accentColor, textColor, outlineColor, selectedAimStyle, 2, [this](int value) {
				if (callbacks_.onAimStyleChanged) callbacks_.onAimStyleChanged(value);
				UpdateStatus(L"Aim style switched to triangle mode.");
				});
			radio2->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, detail::kControlHeight);
			radio2->zIndex = 3;
			focusOrder_.push_back(radio2.get());
			leftLayoutOrder_.push_back(radio2.get());
			components_.push_back(std::move(radio2));

			auto slider = std::make_unique<Slider>(L"Aim radius", graphics_.dwriteFactory, captionFormat_, surfaceAltColor, accentColor, textColor, outlineColor, 0.2f, [this](float value) {
				if (callbacks_.onAimRadiusChanged) callbacks_.onAimRadiusChanged(5.0f + value * 75.0f);
				std::wstringstream ss;
				ss << L"Aim radius updated to " << static_cast<int>(5.0f + value * 75.0f) << L" px.";
				UpdateStatus(ss.str());
				});
			slider->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 40.0f);
			slider->zIndex = 3;
			focusOrder_.push_back(slider.get());
			leftLayoutOrder_.push_back(slider.get());
			components_.push_back(std::move(slider));

			auto progress = std::make_unique<ProgressBar>(L"UIAnimation bridge", graphics_.dwriteFactory, captionFormat_, surfaceAltColor, accentColor, textColor, &progressAnimation_);
			progress->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 40.0f);
			progress->zIndex = 3;
			progressBar_ = progress.get();
			leftLayoutOrder_.push_back(progress.get());
			components_.push_back(std::move(progress));

			auto layoutFamilyTitle = std::make_unique<TextBlock>(L"Layout family: left / center / right + x,y,parent", graphics_.dwriteFactory, captionFormat_, mutedTextColor);
			layoutFamilyTitle->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 24.0f);
			layoutFamilyTitle->zIndex = 3;
			leftLayoutOrder_.push_back(layoutFamilyTitle.get());
			components_.push_back(std::move(layoutFamilyTitle));

			auto leftAlignedButton = std::make_unique<Button>(L"Left aligned", graphics_.dwriteFactory, bodyFormat_, primaryColor, surfaceAltColor, outlineColor, surfaceColor, [this]() {
				UpdateStatus(L"Layout demo: left alignment.");
				}, true);
			leftAlignedButton->bounds = D2D1::RectF(0.0f, 0.0f, 162.0f, 30.0f);
			leftAlignedButton->layoutHorizontalAlign = LayoutHorizontalAlign::Left;
			leftAlignedButton->x = 9999.0f;
			leftAlignedButton->y = 9999.0f;
			leftAlignedButton->zIndex = 3;
			leftLayoutOrder_.push_back(leftAlignedButton.get());
			components_.push_back(std::move(leftAlignedButton));

			auto centerAlignedButton = std::make_unique<Button>(L"Center aligned", graphics_.dwriteFactory, bodyFormat_, primaryColor, surfaceAltColor, outlineColor, surfaceColor, [this]() {
				UpdateStatus(L"Layout demo: center alignment.");
				}, true);
			centerAlignedButton->bounds = D2D1::RectF(0.0f, 0.0f, 162.0f, 30.0f);
			centerAlignedButton->layoutHorizontalAlign = LayoutHorizontalAlign::Center;
			centerAlignedButton->x = -9999.0f;
			centerAlignedButton->y = -9999.0f;
			centerAlignedButton->zIndex = 3;
			leftLayoutOrder_.push_back(centerAlignedButton.get());
			components_.push_back(std::move(centerAlignedButton));

			auto rightAlignedButton = std::make_unique<Button>(L"Right aligned", graphics_.dwriteFactory, bodyFormat_, primaryColor, surfaceAltColor, outlineColor, surfaceColor, [this]() {
				UpdateStatus(L"Layout demo: right alignment.");
				}, true);
			rightAlignedButton->bounds = D2D1::RectF(0.0f, 0.0f, 162.0f, 30.0f);
			rightAlignedButton->layoutHorizontalAlign = LayoutHorizontalAlign::Right;
			rightAlignedButton->zIndex = 3;
			leftLayoutOrder_.push_back(rightAlignedButton.get());
			components_.push_back(std::move(rightAlignedButton));

			auto xyParentBadge = std::make_unique<TextBlock>(L"x/y + parent (clipped by parent)", graphics_.dwriteFactory, captionFormat_, detail::MakeColor(0.30f, 0.30f, 0.36f, 1.0f));
			xyParentBadge->bounds = D2D1::RectF(0.0f, 0.0f, 220.0f, 22.0f);
			xyParentBadge->zIndex = 3;
			xyParentBadge->layoutHorizontalAlign = LayoutHorizontalAlign::Left;
			xyParentBadge_ = xyParentBadge.get();
			rightLayoutOrder_.push_back(xyParentBadge_);
			components_.push_back(std::move(xyParentBadge));

			auto singleInput = std::make_unique<TextInput>(L"Single-line input", L"Type a command...", L"draw hitmarker", graphics_.dwriteFactory, fieldFormat_, surfaceColor, outlineColor, textColor, mutedTextColor, accentColor, false, [this](std::wstring_view value) {
				std::wstring status = L"Single-line input: ";
				status.append(value.substr(0, 64));
				UpdateStatus(status);
				});
			singleInput->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 60.0f);
			singleInput->zIndex = 3;
			singleInput_ = singleInput.get();
			focusOrder_.push_back(singleInput_);
			rightLayoutOrder_.push_back(singleInput_);
			components_.push_back(std::move(singleInput));

			auto multiInput = std::make_unique<TextInput>(L"Multiline editor", L"Notes...", L"Header-only migration complete.\nNext: richer text selection and IME support.", graphics_.dwriteFactory, fieldFormat_, surfaceColor, outlineColor, textColor, mutedTextColor, accentColor, true, [this](std::wstring_view) {
				UpdateStatus(L"Multiline editor changed.");
				});
			multiInput->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 118.0f);
			multiInput->zIndex = 3;
			multiInput_ = multiInput.get();
			focusOrder_.push_back(multiInput_);
			rightLayoutOrder_.push_back(multiInput_);
			components_.push_back(std::move(multiInput));

			auto listBox = std::make_unique<ListBox>(std::vector<std::wstring>{ L"Aster", L"Beryl", L"Cinder", L"Delta", L"Ember", L"Flint", L"Grove", L"Halo", L"Iris", L"Juniper", L"Kite", L"Lumen" }, graphics_.dwriteFactory, bodyFormat_, surfaceColor, accentColor, outlineColor, textColor, [this](std::wstring_view value) {
				std::wstring status = L"List box selected: ";
				status.append(value);
				UpdateStatus(status);
				});
			listBox->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 142.0f);
			listBox->zIndex = 3;
			listBox_ = listBox.get();
			focusOrder_.push_back(listBox_);
			rightLayoutOrder_.push_back(listBox_);
			components_.push_back(std::move(listBox));

			auto comboBox = std::make_unique<ComboBox>(std::vector<std::wstring>{ L"Telemetry", L"Diagnostics", L"Staging", L"Release", L"Canary", L"Recovery", L"Support", L"Archive" }, graphics_.dwriteFactory, bodyFormat_, surfaceColor, accentColor, outlineColor, textColor, [this](std::wstring_view value) {
				std::wstring status = L"Combo box selected: ";
				status.append(value);
				UpdateStatus(status);
				});
			comboBox->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 38.0f);
			comboBox->zIndex = 10;
			comboBox_ = comboBox.get();
			focusOrder_.push_back(comboBox_);
			rightLayoutOrder_.push_back(comboBox_);
			components_.push_back(std::move(comboBox));

			auto chipStrip = std::make_unique<ChipStrip>(L"Horizontal overflow", graphics_.dwriteFactory, bodyFormat_, captionFormat_, surfaceAltColor, accentColor, outlineColor, textColor, std::vector<std::wstring>{ L"Telemetry", L"Render Thread", L"Composition", L"Clipboard", L"IME", L"Selection", L"VirtualSurface", L"Animation" });
			chipStrip->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 76.0f);
			chipStrip->zIndex = 3;
			focusOrder_.push_back(chipStrip.get());
			rightLayoutOrder_.push_back(chipStrip.get());
			components_.push_back(std::move(chipStrip));

			auto knob = std::make_unique<Knob>(L"Encoder", graphics_.dwriteFactory, captionFormat_, surfaceAltColor, accentColor, outlineColor, textColor, 0.42f, [this](float value) {
				std::wstringstream ss;
				ss << L"Knob rotated to " << static_cast<int>(value * 100.0f) << L"%.";
				UpdateStatus(ss.str());
				});
			knob->fullCircle = true;
			knob->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 136.0f);
			knob->zIndex = 3;
			knob_ = knob.get();
			focusOrder_.push_back(knob_);
			rightLayoutOrder_.push_back(knob_);
			components_.push_back(std::move(knob));

			auto statusText = std::make_unique<ExpandableNote>(L"Animation extension demo", L"This block uses the generic animation-slot API on UIComponent. Click to expand or collapse and reuse the same slot pattern in custom components.", graphics_.dwriteFactory, bodyFormat_, captionFormat_, surfaceAltColor, outlineColor, textColor, mutedTextColor);
			statusText->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 84.0f);
			statusText->zIndex = 3;
			statusText_ = statusText.get();
			focusOrder_.push_back(statusText_);
			rightLayoutOrder_.push_back(statusText_);
			components_.push_back(std::move(statusText));

			for (const auto& component : components_) {
				component->AttachAnimationSystem(&animationSystem_);
			}
		}

	private:
		void Arrange() {
			if (!leftCard_ || !rightCard_) {
				return;
			}
			SyncOrdersFromSceneGraph();
			const float gap = 24.0f;
			const float availableWidth = viewport_.right - viewport_.left - 48.0f;
			const bool twoColumn = availableWidth >= 420.0f;
			const float top = viewport_.top + 24.0f;
			const float bottom = viewport_.bottom - 24.0f;
			const float cardWidth = (std::min)(detail::kCardWidth, twoColumn ? (availableWidth - gap) * 0.5f : (std::max)(300.0f, availableWidth));
			const D2D1_RECT_F leftCardBounds = D2D1::RectF(viewport_.left + 24.0f, top, viewport_.left + 24.0f + cardWidth, bottom);
			const D2D1_RECT_F rightCardBounds = twoColumn
				? D2D1::RectF(leftCardBounds.right + gap, top, leftCardBounds.right + gap + cardWidth, bottom)
				: D2D1::RectF(viewport_.right - cardWidth - 24.0f, top, viewport_.right - 24.0f, bottom);
			if (TryApplyFastSizeLayout(twoColumn, leftCardBounds, rightCardBounds)) {
				return;
			}
			if (twoColumn) {
				UpdateComponentVisibility(leftCard_, true);
				UpdateComponentVisibility(rightCard_, true);
				for (auto* item : leftLayoutOrder_) {
					UpdateComponentVisibility(item, true);
				}
				for (auto* item : rightLayoutOrder_) {
					UpdateComponentVisibility(item, true);
				}
				ApplyArrangedBounds(leftCard_, leftCardBounds);
				ApplyArrangedBounds(rightCard_, rightCardBounds);
				ArrangeCard(leftCard_, leftLayoutOrder_);
				ArrangeCard(rightCard_, rightLayoutOrder_);
			}
			else {
				UpdateComponentVisibility(leftCard_, false);
				UpdateComponentVisibility(rightCard_, true);
				for (auto* item : leftLayoutOrder_) {
					UpdateComponentVisibility(item, false);
				}
				for (auto* item : rightLayoutOrder_) {
					UpdateComponentVisibility(item, true);
				}
				ApplyArrangedBounds(rightCard_, rightCardBounds);
				ArrangeCard(rightCard_, rightLayoutOrder_);
			}

			visibleUiBounds_ = D2D1::RectF();
			if (leftCard_->Visible()) {
				visibleUiBounds_ = leftCard_->Bounds();
			}
			if (rightCard_->Visible()) {
				visibleUiBounds_ = visibleUiBounds_.right > visibleUiBounds_.left ? detail::UnionRect(visibleUiBounds_, rightCard_->Bounds()) : rightCard_->Bounds();
			}

			if (hitIndexDirty_) {
				RebuildHitIndex();
			}
			else {
				FlushHitIndexUpdates();
			}
			layoutDirtyFlags_ = kLayoutDirtyNone;
			zOrderDirty_ = true;
		}

		void RebuildHitIndex() {
			std::vector<UIComponent*> hittable;
			for (const auto& component : components_) {
				if (component) {
					hittable.push_back(component.get());
				}
			}
			hitIndex_.Rebuild(hittable, viewport_);
			pendingHitIndexUpdates_.clear();
			hitIndexDirty_ = false;
		}

		void ClearHover() {
			if (hovered_) {
				hovered_->OnHover(false);
				hovered_ = nullptr;
			}
		}

		void UpdateHovered(UIComponent* component) {
			if (hovered_ == component) {
				return;
			}
			if (hovered_) {
				hovered_->OnHover(false);
			}
			hovered_ = component;
			if (hovered_) {
				hovered_->OnHover(true);
			}
		}

		void UpdateFocused(UIComponent* component) {
			if (focused_ == component) {
				return;
			}
			auto isTextInput = [](UIComponent* target) {
				return dynamic_cast<TextInput*>(target) != nullptr;
			};
			const bool hadTextInputFocus = isTextInput(focused_);
			const bool nextTextInputFocus = isTextInput(component);
			if (focused_) {
				focused_->OnFocus(false);
			}
			focused_ = component;
			if (focused_) {
				focused_->OnFocus(true);
			}
			if (textInputFocusChanged_) {
				textInputFocusChanged_(dynamic_cast<TextInput*>(focused_));
			}
			if (hadTextInputFocus != nextTextInputFocus && callbacks_.onTextInputFocusChanged) {
				callbacks_.onTextInputFocusChanged(nextTextInputFocus);
			}
		}

		UIComponent* Pick(D2D1_POINT_2F point) {
			if (auto* modal = eventDispatcher_.ResolveModalComponent(components_, point, false)) {
				return modal;
			}
			return hitIndex_.QueryTopHit(point, graphics_.d2dFactory.Get());
		}

		bool PointInViewport(D2D1_POINT_2F point) const {
			return UIComponent::PointInRect(viewport_, point);
		}

		bool HasPendingFrameTicks() const {
			for (const auto& component : components_) {
				if (component && component->Visible() && component->WantsFrameTick()) {
					return true;
				}
			}
			return false;
		}

		bool HasDirtyComponents() const {
			for (const auto& component : components_) {
				if (component && component->Visible() && component->NeedsRedraw()) {
					return true;
				}
			}
			return false;
		}

		void MarkLayoutDirty(unsigned flags) {
			layoutDirtyFlags_ |= flags;
		}

		bool HasLayoutDirty(unsigned flags = kLayoutDirtyAll) const {
			return (layoutDirtyFlags_ & flags) != 0;
		}

		void UpdateStatus(std::wstring text) {
			if (statusText_) {
				statusText_->body = std::move(text);
			}
		}

		template <typename> friend class EventDispatcher;
		template <typename> friend class RenderEngine;

		GraphicsContext graphics_;
		HostCallbacks callbacks_;
		std::function<void(fusion::ui::detail::TextInput*)> textInputFocusChanged_;
		D2D1_RECT_F viewport_{ D2D1::RectF() };
		float dpiScale_ = 1.0f;
		static constexpr unsigned kLayoutDirtyNone = 0u;
		static constexpr unsigned kLayoutDirtyStructure = 1u << 0;
		static constexpr unsigned kLayoutDirtySize = 1u << 1;
		static constexpr unsigned kLayoutDirtyAll = kLayoutDirtyStructure | kLayoutDirtySize;
		unsigned layoutDirtyFlags_ = kLayoutDirtyAll;
		DirtyManager dirtyManager_{};
		bool& zOrderDirty_ = dirtyManager_.ZOrderDirtyRef();
		bool& dynamicDirty_ = dirtyManager_.DynamicDirtyRef();

		ComPtr<IDWriteTextFormat> titleFormat_;
		ComPtr<IDWriteTextFormat> buttonFormat_;
		ComPtr<IDWriteTextFormat> bodyFormat_;
		ComPtr<IDWriteTextFormat> fieldFormat_;
		ComPtr<IDWriteTextFormat> captionFormat_;

		std::vector<std::unique_ptr<UIComponent>> components_;
		std::vector<UIComponent*>& sortedComponents_ = dirtyManager_.SortedComponentsRef();
		SceneGraph sceneGraph_{};
		std::vector<UIComponent*>& leftLayoutOrder_ = dirtyManager_.LeftLayoutOrderRef();
		std::vector<UIComponent*>& rightLayoutOrder_ = dirtyManager_.RightLayoutOrderRef();
		std::vector<UIComponent*> focusOrder_;
		std::unique_ptr<LayoutBase> layout_;
		std::unordered_map<UIComponent*, D2D1_RECT_F> lastLayoutBounds_;
		std::unordered_map<CardSurface*, float> lastCardContentHeight_;
		std::vector<UIComponent*>& pendingHitIndexUpdates_ = dirtyManager_.PendingHitIndexUpdatesRef();
		QuadtreeHitIndex hitIndex_{};
		EventDispatcher<DemoUiHost> eventDispatcher_{};
		RenderEngine<DemoUiHost> renderEngine_{};
		bool hitIndexDirty_ = true;
		UIComponent* hovered_ = nullptr;
		UIComponent* focused_ = nullptr;
		UIComponent* captured_ = nullptr;
		UIAnimation progressAnimation_;
		UIAnimationSystem animationSystem_;
		CursorKind currentCursor_ = CursorKind::None;
		D2D1_RECT_F visibleUiBounds_{ D2D1::RectF() };

		CardSurface* leftCard_ = nullptr;
		CardSurface* rightCard_ = nullptr;
		ImageFrame* preview_ = nullptr;
		ExpandableNote* statusText_ = nullptr;
		ProgressBar* progressBar_ = nullptr;
		TextInput* singleInput_ = nullptr;
		TextInput* multiInput_ = nullptr;
		ListBox* listBox_ = nullptr;
		ComboBox* comboBox_ = nullptr;
		Knob* knob_ = nullptr;
		TextBlock* xyParentBadge_ = nullptr;
		int lastFrameCacheRebuildCount_ = 0;
		int lastFrameRenderedComponentCount_ = 0;
	};


	class DefaultDemoUiHost final : public DemoUiHost {
	public:
		DefaultDemoUiHost(GraphicsContext graphics, HostCallbacks callbacks)
			: DemoUiHost(std::move(graphics), std::move(callbacks)) {
			InitializeScene();
		}

	protected:
		void BuildScene() override {
			BuildDefaultScene();
		}
	};

}
