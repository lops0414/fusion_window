#ifndef FUSION_UI_CORE_UI_COMPONENT_HPP
#define FUSION_UI_CORE_UI_COMPONENT_HPP

// 组件基类：Property / 动画槽 / UIComponent 虚接口约定。
// 任何新控件都应继承 UIComponent 并只依赖这个文件 + components/common.hpp。

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
// <coroutine> 由 :base 分区导出（import :base 提供），此处不再文本包含：
// 重复包含会与 :base 的 BMI 撞成 std::coroutine_handle 重定义（C2953）。
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <semaphore>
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

// 8a：拖拽事件与 DragTarget 契约（facade 实现，组件只转发）。
#include "fusion/ui/core/events.hpp"
// api/1a：Property::OnChanged 返回 ui::Connection / 绑定 ui::LifetimeToken。
#include "fusion/ui/core/events.hpp"
// R16：字体值类型。TextStyle 只描述字体 spec，format 由 FontRegistry 缓存。
#include "fusion/ui/gfx/font.hpp"
// R19：主题值类型（子树作用域 / 绘制期颜色角色）。
#include "fusion/ui/theme/theme.hpp"

namespace ui::detail {
	class LayerHost;
}

namespace fusion::ui {

	// 场景内容根契约（宿主只认识“一棵内容根”，不认识具体布局）：
	//   · ArrangeViewport(viewport) —— 排整棵树，返回内容高度；
	//   · SyncScrollState()        —— 滚动条/滚轮改了自己的偏移、需要下一帧重排。
	// 由 ui::Container 实现、UiHost 调用（R58：原在 ui/core/layout.hpp；下沉到这里
	// 是为了断开 layout -> host 的包含环）。
	class ContentRoot {
	public:
		virtual ~ContentRoot() = default;
		virtual float ArrangeViewport(const D2D1_RECT_F& viewport) = 0;
		virtual bool SyncScrollState() = 0;
		// 可选：把 ScrollBar Lane 的合成分层下发给内容根（默认不支持 = 空实现）。
		virtual void SetScrollBarLaneHost(::ui::detail::LayerHost*) {}
	};


namespace detail {
		// 9d（R15）：几何版本号。任一"提交值"改变几何（bounds/x/y/preferred*/transform）就自增，
// 宿主在帧首 commit 后比较它 → hitIndex 失效 → Arrange 之后重建，保证命中与渲染同帧。
		inline std::atomic<uint64_t> g_geometryEpoch{ 0 };

		inline void BumpGeometryEpoch() {
			g_geometryEpoch.fetch_add(1, std::memory_order_release);
		}

		// ---- 临时诊断（R48 定位用，默认零开销）----
		// 设 FUSION_DIRTY_ORIGIN=<文件路径> 后，每次 MarkDirty/MarkContentChanged/MarkCacheDirty
		// 都把"谁在哪条路径上标的脏"写一行：时间戳 + 控件 this + scene debug id + 原因标签。
		// 关闭时只多一次 static bool 判断；正式路径不受影响。
		inline bool DirtyOriginTraceEnabled() {
			static const bool enabled = [] {
				const char* path = std::getenv("FUSION_DIRTY_ORIGIN");
				return path != nullptr && *path != '\0';
			}();
			return enabled;
		}

		inline void WriteDirtyOriginLog(const void* self, const std::string& debugId, const char* source) {
			// 每线程一个 append 句柄：诊断路径无锁；正式路径仍只多一次 bool 判断。
			thread_local std::ofstream stream = [] {
				std::ofstream file;
				const char* path = std::getenv("FUSION_DIRTY_ORIGIN");
				if (path != nullptr && *path != '\0') {
					file.open(path, std::ios::binary | std::ios::app);
				}
				return file;
			}();
			if (!stream.is_open()) {
				return;
			}
			stream << "dirty-origin ms=" << GetTickCount64()
				<< " self=" << self
				<< " id=" << (debugId.empty() ? "?" : debugId.c_str())
				<< " source=" << (source != nullptr ? source : "?") << '\n';
			stream.flush();
		}

		// 动画后端注入的"owner 销毁"钩子（避免 core 反向依赖 ui/core/animation.hpp）：
		// UIComponent 析构时调它 → 该组件名下的动画冻结/Detached，不再写回属性。
		inline std::function<void(void*)> g_animationDetachHook{};
	} // namespace detail
}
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

	class FontRegistry;

	struct GraphicsContext {
		ComPtr<ID2D1Factory1> d2dFactory;
		ComPtr<ID2D1Device> d2dDevice;
		ComPtr<ID2D1DeviceContext> d2dContext;
		ComPtr<IDWriteFactory> dwriteFactory;
		// R16：App 拥有的字体注册表；UiHost 的 5 个固定格式也从它派生。
		// 为空时 UiHost 会自建一个（只用于迁移期测试/无 App 场景）。
		FontRegistry* fonts = nullptr;
	};

	struct HostCallbacks {
		std::function<void(bool)> onGridChanged;
		std::function<void(int)> onAimStyleChanged;
		std::function<void(float)> onAimRadiusChanged;
		std::function<void()> onResetCanvas;
		std::function<void(bool)> onTextInputFocusChanged;
	};

	
	// 插入符矩形。
// 下面这组进程级全局是历史遗留：多窗口 / 多宿主同时存在时会互相覆盖，
// 结果就是"候选窗跑到别处去"。新代码应当由宿主通过 ImeCaretSink 接收，
// 全局仅作为没有注入 sink 时的兼容路径保留。
struct ImeCaretRect {
	int32_t screenX = 0;
	int32_t screenY = 0;
	int32_t clientX = 0;
	int32_t clientY = 0;
	int32_t lineHeight = 20;
	bool valid = false;
};

using ImeCaretSink = std::function<void(const ImeCaretRect&)>;

	struct SharedTextStoreChange {
		LONG start = 0;
		LONG oldEnd = 0;
		LONG newEnd = 0;
	};

	struct KeyModifiers {
		bool ctrl = false;
		bool shift = false;
		bool alt = false;
	};

	// 宿主级菜单路由的抽象接口：detail::MenuBar 实现它，UiHost 在焦点控件之前
	// 先问菜单（Alt 加速键 / 展开后的方向键/Enter/Esc）。宿主不认识 facade 层。
	class MenuBarHost {
	public:
		virtual ~MenuBarHost() = default;
		// 普通键盘（展开状态下消费）。
		virtual bool HandleMenuKey(WPARAM key, const KeyModifiers& modifiers) = 0;
		// Alt+字母（WM_SYSKEYDOWN）。
		virtual bool HandleMenuAccelerator(WPARAM key, const KeyModifiers& modifiers) = 0;
		// R37.1：整条 band 是 HTCAPTION；窗口 proc 在“按下未移动”时按这个点打开菜单。
		virtual void OpenMenuAt(D2D1_POINT_2F point) = 0;
		// R44：拖拽开始必须立即折叠所有菜单。
		virtual void CloseMenu() = 0;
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
		// R16：唯一字体描述（families 回退链 + weight/style/stretch/size/features）。
		FontSpec font{ FontSpec{ .families = { L"Segoe UI" }, .size = 13.0f } };
		// 兼容镜像：旧代码读写 fontFamily/fontSize 等价于读写 font.families[0]/font.size。
		// 新代码只用 font；CaptureTextStyle 会调用 SyncLegacyFontMirror() 保持一致。
		std::wstring fontFamily = L"Segoe UI";
		float fontSize = 13.0f;
		// 兼容镜像：旧代码直接改 weight/style/stretch（demo 的 StyledTextRange）。
		// 新代码通过 font 设置；apply 时以这些镜像为准（CaptureTextStyle 从 format 回填）。
		DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL;
		DWRITE_FONT_STYLE style = DWRITE_FONT_STYLE_NORMAL;
		DWRITE_FONT_STRETCH stretch = DWRITE_FONT_STRETCH_NORMAL;
		D2D1_COLOR_F color = D2D1::ColorF(0.09f, 0.09f, 0.11f, 1.0f);
		bool underline = false;
		bool strikethrough = false;
		HorizontalAlign horizontalAlign = HorizontalAlign::Left;
		VerticalAlign verticalAlign = VerticalAlign::Top;
		std::wstring locale = L"en-us";

		// font -> 兼容镜像。旧代码写 fontFamily/fontSize 后，调本函数把值收进 font。
		void SyncLegacyFontMirror() {
			if (!fontFamily.empty()) {
				if (font.families.empty()) {
					font.families.push_back(fontFamily);
				}
				else {
					font.families.front() = fontFamily;
				}
			}
			if (fontSize > 0.0f) {
				font.size = fontSize;
			}
			font.weight = weight;
			font.style = style;
			font.stretch = stretch;
		}

		void SyncFontToLegacyMirror() {
			fontFamily = font.PrimaryFamily();
			if (fontFamily.empty()) {
				fontFamily = L"Segoe UI";
			}
			if (font.size > 0.0f) {
				fontSize = font.size;
			}
			weight = font.weight;
			style = font.style;
			stretch = font.stretch;
		}
	};

	struct StyledTextRun {
		std::wstring text;
		TextStyle style{};
	};

	struct StyledTextRange {
		size_t start = 0;
		size_t length = 0;
		TextStyle style{};
		// 8c：非空表示这一段是链接（例如 L"https://..."），点击时触发
		// TextBlock::OnLinkClicked。link 只保存目标标识，不复制正文（R23）。
		std::wstring link;
	};

	enum class CursorKind {
		None,
		Arrow,
		Hand,
		IBeam,
		// R33：可拖拽的尺寸调整区域必须给出对应的系统光标。
		SizeWE,   // 水平调整（左右分栏）
		SizeNS,   // 垂直调整（上下分栏）
		SizeNWSE, // 对角调整（右下角等）
		SizeNESW, // 对角调整（左下角等）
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
			// COM 对象必须先于 CoUninitialize 释放：反过来（先 CoUninitialize 再析构
			// ComPtr）在 MTA 下会访问已拆除的 COM 运行时（实测 exit 0xC0000005）。
			manager_.Reset();
			library_.Reset();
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
			if (SUCCEEDED(storyboard->Schedule(NowSeconds()))) {
				TrackStoryboard(storyboard.Get());
			}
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
			if (SUCCEEDED(storyboard->Schedule(NowSeconds()))) {
				TrackStoryboard(storyboard.Get());
			}
		}

		void Update() {
			if (manager_) {
				manager_->Update(NowSeconds());
			}
		}

		// 动画后端（ui/detail/animation_backend.hpp）用：同一个绝对时钟、同一份 manager。
		// 约束：全 host 每帧只调一次 UpdateAt(now)，与 storyboard->Schedule(now) 同源。
		static double NowSeconds() {
			using clock = std::chrono::steady_clock;
			return std::chrono::duration<double>(clock::now().time_since_epoch()).count();
		}

		[[nodiscard]] IUIAnimationManager* Manager() const {
			return manager_.Get();
		}

		[[nodiscard]] IUIAnimationTransitionLibrary* Library() const {
			return library_.Get();
		}

		void UpdateAt(double now) {
			if (manager_) {
				manager_->Update(now);
			}
			PruneStoryboards();
		}

		bool HasRunningAnimations() const {
			// R48：**不要**用 UIAnimationManager::GetStatus 或 storyboard 表来决定是否出帧。
			// 本机实测静止时 manager 恒 BUSY、12 条 storyboard 的 GetStatus 一直失败/不终态，
			// 而没有任何组件 IsAnimating —— 宿主于是 60fps 空转。
			// 真正的"还要不要帧"由组件自己的 WantsFrameTick()/IsAnimating()（UIAnimationSystem
			// 的变量都在组件里）和 AnimationRuntime 的 owner 可见性判定回答；这里只保留
			// 诊断计数，不再作为出帧依据。
			return false;
		}

		[[nodiscard]] int ActiveStoryboardsForTest() const {
			return static_cast<int>(storyboards_.size());
		}

		// 诊断：按状态统计（b/s/c/f = building/scheduled/cancelled/finished）。
		[[nodiscard]] std::string StoryboardStatusForTest() const {
			int building = 0;
			int scheduled = 0;
			int cancelled = 0;
			int finished = 0;
			for (const auto& storyboard : storyboards_) {
				if (!storyboard) {
					continue;
				}
				UI_ANIMATION_STORYBOARD_STATUS status = UI_ANIMATION_STORYBOARD_BUILDING;
				if (FAILED(storyboard->GetStatus(&status))) {
					continue;
				}
				switch (status) {
				case UI_ANIMATION_STORYBOARD_BUILDING: ++building; break;
				case UI_ANIMATION_STORYBOARD_SCHEDULED: ++scheduled; break;
				case UI_ANIMATION_STORYBOARD_CANCELLED: ++cancelled; break;
				case UI_ANIMATION_STORYBOARD_FINISHED: ++finished; break;
				default: break;
				}
			}
			return "b" + std::to_string(building) + "/s" + std::to_string(scheduled)
				+ "/c" + std::to_string(cancelled) + "/f" + std::to_string(finished);
		}

		// 诊断：0=IDLE 1=BUSY 2=ABANDONED（-1=拿不到）。
		int ManagerStatusForTest() const {
			if (!manager_) {
				return -1;
			}
			UI_ANIMATION_MANAGER_STATUS status = UI_ANIMATION_MANAGER_IDLE;
			return SUCCEEDED(manager_->GetStatus(&status)) ? static_cast<int>(status) : -1;
		}

	private:
		void TrackStoryboard(IUIAnimationStoryboard* storyboard) {
			if (storyboard) {
				storyboards_.push_back(storyboard);
			}
		}
		// R48：只把"还没到终态"的 storyboard 留在表里。UIAnimationManager::GetStatus
		// 在本机会长期停在 BUSY（静止时没有任何 IsAnimating 组件），不能拿它决定
		// 要不要出帧；storyboard 自己的 GetStatus 才是真的。
		void PruneStoryboards() {
			std::erase_if(storyboards_, [](const ComPtr<IUIAnimationStoryboard>& storyboard) {
				if (!storyboard) {
					return true;
				}
				UI_ANIMATION_STORYBOARD_STATUS status = UI_ANIMATION_STORYBOARD_BUILDING;
				if (FAILED(storyboard->GetStatus(&status))) {
					// 已完成/未调度的 storyboard 上 GetStatus 会返回失败（UI_E_STORYBOARD_NOT_SCHEDULED）。
					// 真正还在跑的动画由组件的 IsAnimating()/WantsFrameTick() 自报，不靠这里；
					// 继续把失败项留在表里会让宿主永远以为有动画。
					return true;
				}
				return status == UI_ANIMATION_STORYBOARD_FINISHED
					|| status == UI_ANIMATION_STORYBOARD_CANCELLED;
			});
		}

		bool initialized_ = false;
		bool coInitialized_ = false;
		std::vector<ComPtr<IUIAnimationStoryboard>> storyboards_;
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
		return FontSpecEqual(lhs.font, rhs.font)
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

	struct FontEqualComparator {
		bool operator()(const FontSpec& lhs, const FontSpec& rhs) const {
			return FontSpecEqual(lhs, rhs);
		}
	};

	struct FontEqualValue {
		bool operator()(const FontSpec& lhs, const FontSpec& rhs) const {
			return FontSpecEqual(lhs, rhs);
		}
	};

	// ------------------------------------------------------------------
	// api/1b：Property<T>::OnChanged 的派发视图
	// ------------------------------------------------------------------
	// PropertyBase = ui::detail::PropertyDispatchItem 的别名：{context, dispatch, alive}。
	// 它是 Property<T> 在派发链路上的**类型擦除视图**（栈上临时对象，不是基类：
	// 不给成百上千个 Property 成员加 vtable）。真正的排期/合并/路由在
	// ui::detail::PropertyChangeQueue（每宿主一个，见 ui/core/events.hpp）。
	using PropertyBase = ::ui::detail::PropertyDispatchItem;

	// 对外兼容入口：安装"全局默认 sink"（进程级默认队列 + 该 sink），
	// 宿主自己的队列优先（多窗口互不串，见 App 的接线）。
	// 传 nullptr 恢复默认：只有全局默认队列时才帧尾派发，否则立即派发。
	inline void SetPropertyChangeSink(::ui::detail::PropertyChangeQueue::Sink sink, void* context) {
		::ui::detail::PropertyChangeQueue& queue = ::ui::detail::GlobalDefaultPropertyQueue();
		queue.SetSink(sink, context);
		::ui::detail::SetDefaultPropertyDispatchQueue(&queue);
	}

	// 测试/无宿主工具：驱动全局默认队列的帧尾。
	inline std::size_t DrainDefaultPropertyDispatchQueue() {
		return ::ui::detail::DrainDefaultPropertyDispatchQueue();
	}

	template <typename T, typename Equal = std::equal_to<>>
	class Property {
	public:
		// 值变化订阅（api/1a）：**内联 8 槽 + 溢出链，订阅数只受内存限制**。
		// 8 只是"内联容量"（零堆分配的快路径），不是上限：第 9 个起挂溢出链，永不拒绝。
		static constexpr std::size_t kInlineChangedSlots = 8;
		// 历史名（api/1a 时期是硬上限）：保留给旧调用点，语义已改为内联容量。
		static constexpr std::size_t kMaxChangedSubscribers = kInlineChangedSlots;
		using ChangedCallback = std::function<void(const T&)>;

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

		// 析构：先关闸（等正在执行的回调退出），再从宿主待派发队列摘除，最后断开订阅
		// 令牌并回收订阅表/槽 —— 队列里残留的视图靠 alive 令牌二次校验，不会悬垂。
		~Property() {
			ChangedRegistry* registry = changed_.exchange(nullptr, std::memory_order_acq_rel);
			if (registry == nullptr) {
				return;
			}
			if (registry->alive) {
				registry->alive->Invalidate();
			}
			if (registry->queue != nullptr) {
				registry->queue->Cancel(registry->dispatchId);
			}
			ReleaseChangedRegistry(registry);
			changedOwner_.reset();
		}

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
					if (changed_.load(std::memory_order_relaxed) != nullptr) {
						PublishChangedSlow();
					}
				}
				return;
			}
			else {
				auto result = mutator(value_);
				if (!equal_(previous, value_)) {
					NotifyDirty();
					if (changed_.load(std::memory_order_relaxed) != nullptr) {
						PublishChangedSlow();
					}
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

		// ---- 值变化订阅（api/1b）----
		// 语义：只有"提交后值真的变了"才通知（Assign/Mutate 里 equal_ 判等通过后才进）；
		//       同值重复写不通知；Touch() 只标脏、不算值变化，因此也不通知。
		// 派发：**宿主帧尾**（EndDraw 之后）统一派发；同一帧多次写只回调一次、读末值。
		//       订阅时捕获当前宿主队列（PropertyDispatchScope）；无宿主上下文时退化为
		//       写线程立即派发（无窗口工具），FUSION_PROPERTY_IMMEDIATE=1 可强制后者。
		//       回调执行时不持任何锁；回调里再写同一属性会落到下一帧（不递归）。
		// 句柄：返回**持有型** ui::Connection（析构自动断开、Disconnect 幂等、Connected() 可查）。
		// 槽位：内联 8 个（零堆分配）+ 溢出链（按需分配、无上限）；**任何数量都不会被拒绝**，
		//       `RejectedCount()` 对订阅路径恒为 0（保留接口给"队列满"等其它兜底统计）。
		// 线程：任意线程可订阅/退订/写；回调在宿主帧尾线程执行。
		template <typename Callback>
			requires (std::is_invocable_v<std::decay_t<Callback>&, const T&>
				|| std::is_invocable_v<std::decay_t<Callback>&>)
		::ui::Connection OnChanged(Callback&& callback) {
			return AddChangedSubscriber(nullptr, MakeChangedCallback(std::forward<Callback>(callback)));
		}

		// 带 owner 生命周期令牌：owner 析构（LifetimeToken 失效）后回调不再触发，
		// 即使派发已经开始也会在"调用每个回调前"复查令牌。
		template <typename Callback>
			requires (std::is_invocable_v<std::decay_t<Callback>&, const T&>
				|| std::is_invocable_v<std::decay_t<Callback>&>)
		::ui::Connection OnChanged(::ui::LifetimeToken& lifetime, Callback&& callback) {
			return AddChangedSubscriber(lifetime.State(), MakeChangedCallback(std::forward<Callback>(callback)));
		}

		// 槽满被拒的累计次数（api/1a 遗留）：订阅路径现在不再拒绝（内联 + 溢出链无上限），
		// 因此恒为 0；保留接口是给"派发队列满"等其它兜底统计复用。
		[[nodiscard]] std::uint64_t RejectedCount() const {
			const ChangedRegistry* registry = changed_.load(std::memory_order_acquire);
			return registry != nullptr ? registry->rejected.load(std::memory_order_relaxed) : 0;
		}

		// 当前有效订阅数（诊断/测试用，任意线程）：内联 + 溢出链合计。
		[[nodiscard]] std::size_t ChangedSubscriberCount() const {
			return InlineChangedCount() + OverflowChangedCount();
		}

		// 内联 / 溢出两档的**有效**订阅数（证据用：`inline=8 overflow=992`）。
		[[nodiscard]] std::size_t InlineChangedCount() const {
			const ChangedRegistry* registry = changed_.load(std::memory_order_acquire);
			if (registry == nullptr) {
				return 0;
			}
			std::size_t count = 0;
			for (const auto& slot : registry->slots) {
				const ChangedSlot* existing = slot.load(std::memory_order_acquire);
				if (existing != nullptr && existing->token && existing->token->Active()) {
					++count;
				}
			}
			return count;
		}

		[[nodiscard]] std::size_t OverflowChangedCount() const {
			const ChangedRegistry* registry = changed_.load(std::memory_order_acquire);
			if (registry == nullptr) {
				return 0;
			}
			std::size_t count = 0;
			for (const ChangedSlot* node = registry->overflowHead.load(std::memory_order_acquire);
				node != nullptr; node = node->nextOverflow) {
				if (node->token && node->token->Active()) {
					++count;
				}
			}
			return count;
		}

		// 溢出链节点累计堆分配次数（进程级）：内联 8 槽走完全内嵌路径，此处不增加。
		[[nodiscard]] static std::uint64_t ChangedSlotHeapAllocations() {
			return ::ui::detail::ChangedSlotHeapAllocationCount();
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
			// fast path：无订阅时只多一次 relaxed 原子 load，不增加函数调用。
			if (changed_.load(std::memory_order_relaxed) != nullptr) {
				PublishChangedSlow();
			}
		}

		// ---- OnChanged 订阅表（api/1b：惰性分配 + 宿主队列路由）----
		// 惰性分配：没有订阅时 changed_ 为 nullptr，属性写路径只多一次 relaxed load。
		//
		// 槽位结构（R4：订阅数只受内存限制）：
		//   · 内联 8 槽 = **内嵌在 registry 里的节点**，claim-once：某个格被认领后
		//     填充一次、release 发布指针，之后内容永不改写 → 派发端无锁读永远安全，
		//     且 ≤8 个订阅**零堆分配**（只有 registry 本身 + ConnectionToken）。
		//   · 第 9 个起挂 `overflowHead` 原子链（CAS 头插，无上限、永不拒绝）。
		//   · 两类节点都进 `owned` 链：Property 析构时统一 Disconnect，堆节点顺带 delete。
		//     订阅路径上**不回收**节点（派发可能正读到它），代价是"订阅次数 = 节点数"，
		//     与改动前的 owned 链行为一致（同样只在析构时回收）。
		struct ChangedSlot {
			std::shared_ptr<::ui::detail::ConnectionToken> token;
			ChangedCallback callback;
			ChangedSlot* nextOwned = nullptr;      // 生命周期链（析构统一断开/回收）
			ChangedSlot* nextOverflow = nullptr;   // 溢出链（只有堆节点会挂）
			bool heapOwned = false;                // true = new 出来的，析构时要 delete
		};

		struct ChangedRegistry {
			// 内联槽指针（nullptr = 未认领）；发布后指向 inlineNodes[index]。
			std::array<std::atomic<ChangedSlot*>, kInlineChangedSlots> slots{};
			// 内联节点本体：随 registry 一起分配，不再单独 new。
			std::array<ChangedSlot, kInlineChangedSlots> inlineNodes{};
			// 认领位（CAS false→true）：保证一个格只被一个线程填充。
			std::array<std::atomic<bool>, kInlineChangedSlots> claimed{};
			// 溢出链头（CAS 头插，节点不可变，可安全并发遍历）。
			std::atomic<ChangedSlot*> overflowHead{ nullptr };
			std::atomic<std::uint64_t> rejected{ 0 };
			// 分配过的槽（含被替换下来的）：派发可能并发读到旧槽，所以不能在订阅
			// 路径上 free，统一在 Property 析构时回收（对象生命周期契约同 Signal）。
			std::atomic<ChangedSlot*> owned{ nullptr };

			// ---- api/1b：路由与帧尾派发状态 ----
			// queue = 订阅时捕获的宿主队列（nullptr = 无宿主，立即派发）。
			::ui::detail::PropertyChangeQueue* queue = nullptr;
			std::uint64_t dispatchId = 0;
			// 生命周期令牌：Property 析构先 Invalidate（等 in-flight 回调退出），
			// 队列里的视图靠它二次校验，绝不调用已销毁的 context。
			std::shared_ptr<::ui::detail::LifetimeState> alive;
			// 同一帧只入队一次；Drain 派发前清零，所以回调里再写会落到下一帧。
			std::shared_ptr<std::atomic<bool>> queued;
		};

		template <typename Callback>
		static ChangedCallback MakeChangedCallback(Callback&& callback) {
			if constexpr (std::is_invocable_v<std::decay_t<Callback>&, const T&>) {
				return ChangedCallback(std::forward<Callback>(callback));
			}
			else {
				// 无参回调：忽略传入值，回调自己读属性。
				return ChangedCallback([fn = std::decay_t<Callback>(std::forward<Callback>(callback))](const T&) mutable {
					fn();
				});
			}
		}

		ChangedRegistry* EnsureChangedRegistry() {
			ChangedRegistry* registry = changed_.load(std::memory_order_acquire);
			if (registry != nullptr) {
				return registry;
			}
			std::shared_ptr<ChangedRegistry> fresh = std::make_shared<ChangedRegistry>();
			fresh->dispatchId = ::ui::detail::NextPropertyDispatchId().fetch_add(1, std::memory_order_relaxed);
			fresh->alive = std::make_shared<::ui::detail::LifetimeState>();
			fresh->queued = std::make_shared<std::atomic<bool>>(false);
			// 路由：宿主帧内（PropertyDispatchScope）创建的订阅进该宿主队列；
			// 否则退到全局默认队列；两者都没有 → nullptr（写线程立即派发）。
			::ui::detail::PropertyChangeQueue* queue = ::ui::detail::CurrentPropertyDispatchQueue();
			if (queue == nullptr) {
				queue = ::ui::detail::DefaultPropertyDispatchQueue();
			}
			fresh->queue = queue;
			ChangedRegistry* candidate = fresh.get();
			if (changed_.compare_exchange_strong(registry, candidate,
				std::memory_order_acq_rel, std::memory_order_acquire)) {
				changedOwner_ = std::move(fresh);
				return candidate;
			}
			return registry;   // 别人先发布了：fresh 自动释放
		}

		::ui::Connection AddChangedSubscriber(std::shared_ptr<::ui::detail::LifetimeState> lifetime,
			ChangedCallback callback) {
			if (!callback) {
				return {};
			}
			auto token = std::make_shared<::ui::detail::ConnectionToken>();
			token->lifetime = std::move(lifetime);

			ChangedRegistry* registry = EnsureChangedRegistry();

			// 快路径：内联 8 槽。认领（CAS）之后本线程独占该节点，填完再 release 发布，
			// 派发端 acquire 读到指针就一定能看到完整内容。节点内容发布后永不改写，
			// 因此"边派发边订阅"不会撕裂 std::function / shared_ptr。
			for (std::size_t index = 0; index < kInlineChangedSlots; ++index) {
				bool expected = false;
				if (!registry->claimed[index].compare_exchange_strong(expected, true,
					std::memory_order_acq_rel, std::memory_order_relaxed)) {
					continue;   // 已被认领（含已断开的历史订阅：内联节点不回收，见上）
				}
				ChangedSlot& node = registry->inlineNodes[index];
				node.token = token;
				node.callback = std::move(callback);
				node.heapOwned = false;
				LinkOwned(*registry, node);
				registry->slots[index].store(&node, std::memory_order_release);
				return ::ui::Connection(::ui::Subscription(std::move(token)));
			}

			// 溢出链：按需分配、CAS 头插、无上限。节点同样"填完再发布"。
			auto nodeOwner = std::make_unique<ChangedSlot>();
			ChangedSlot* raw = nodeOwner.get();
			raw->token = token;
			raw->callback = std::move(callback);
			raw->heapOwned = true;
			LinkOwned(*registry, *raw);
			nodeOwner.release();   // 所有权交给 owned 链（析构时回收）
			::ui::detail::NoteChangedSlotHeapAllocation();
			ChangedSlot* head = registry->overflowHead.load(std::memory_order_relaxed);
			do {
				raw->nextOverflow = head;
			} while (!registry->overflowHead.compare_exchange_weak(head, raw,
				std::memory_order_release, std::memory_order_relaxed));
			return ::ui::Connection(::ui::Subscription(std::move(token)));
		}

		// 生命周期链：所有节点（内联 + 溢出）都挂进来，析构时统一 Disconnect。
		static void LinkOwned(ChangedRegistry& registry, ChangedSlot& node) {
			ChangedSlot* head = registry.owned.load(std::memory_order_relaxed);
			do {
				node.nextOwned = head;
			} while (!registry.owned.compare_exchange_weak(head, &node,
				std::memory_order_release, std::memory_order_relaxed));
		}

		// 值变化后：无订阅时只有 Assign/Mutate 里的一次 relaxed 原子 load（没有额外函数调用）。
		// 有订阅时按订阅时捕获的路由派发：
		//   · 宿主队列存在 → 每帧每属性只入队一次（同帧多次写合并成末值）；
		//   · 无宿主队列 / FUSION_PROPERTY_IMMEDIATE=1 → 写线程立即派发（api/1a 行为）。
		void PublishChangedSlow() {
			ChangedRegistry* registry = changed_.load(std::memory_order_acquire);
			if (registry == nullptr) {
				return;
			}
			PropertyBase view;
			view.context = this;
			view.dispatch = &DispatchChangedThunk;
			view.alive = registry->alive;

			if (registry->queue == nullptr || ::ui::detail::PropertyImmediateDispatchEnabled()) {
				view.DispatchNow();
				return;
			}
			if (registry->queued->exchange(true, std::memory_order_acq_rel)) {
				return;   // 本帧已经入队：值已经更新，帧尾读末值
			}
			if (!registry->queue->Post(view, registry->dispatchId, registry->queued)) {
				// 队列满：不丢通知，退化为立即派发（RejectedCount 已在队列里记数）。
				registry->queued->store(false, std::memory_order_release);
				view.DispatchNow();
			}
		}

		static void DispatchChangedThunk(void* context) {
			static_cast<Property*>(context)->DispatchChanged();
		}

		// 立即派发：逐个复查令牌（owner 可能刚失效），回调与 token 各拷一份，
		// 这样回调里 Disconnect 自己/别人不会破坏本次遍历。
		// 内联 8 槽 + 溢出链两段：节点内容不可变，读不需要任何锁。
		void DispatchChanged() {
			ChangedRegistry* registry = changed_.load(std::memory_order_acquire);
			if (registry == nullptr) {
				return;
			}
			// 二次校验：Property 析构已经把 alive 置 false（InInvoke 期间也不会进用户代码）。
			if (registry->alive && !registry->alive->Active()) {
				return;
			}
			const T& value = value_;
			for (std::size_t index = 0; index < kInlineChangedSlots; ++index) {
				ChangedSlot* slot = registry->slots[index].load(std::memory_order_acquire);
				if (slot == nullptr) {
					continue;
				}
				DispatchSlot(*slot, value);
			}
			for (ChangedSlot* node = registry->overflowHead.load(std::memory_order_acquire);
				node != nullptr; node = node->nextOverflow) {
				DispatchSlot(*node, value);
			}
		}

		static void DispatchSlot(ChangedSlot& slot, const T& value) {
			if (!slot.token || !slot.token->Active()) {
				return;
			}
			std::shared_ptr<::ui::detail::ConnectionToken> token = slot.token;
			ChangedCallback callback = slot.callback;
			::ui::detail::InvokeIfActive(*token, [&] { callback(value); });
		}

		void ReleaseChangedRegistry(ChangedRegistry* registry) {
			if (registry == nullptr) {
				return;
			}
			// registry 的所有权在 changedOwner_（shared_ptr）：这里只清槽，不 delete 表本身。
			// 先断开全部令牌（含已经被替换下来的孤儿槽），再释放堆节点。
			for (ChangedSlot* slot = registry->owned.load(std::memory_order_acquire);
				slot != nullptr; slot = slot->nextOwned) {
				if (slot->token) {
					slot->token->Disconnect();
				}
			}
			// 内联节点是 registry 的成员（heapOwned == false），只摘链不 delete。
			ChangedSlot* slot = registry->owned.exchange(nullptr, std::memory_order_acq_rel);
			while (slot != nullptr) {
				ChangedSlot* next = slot->nextOwned;
				if (slot->heapOwned) {
					std::unique_ptr<ChangedSlot> nodeOwner(slot);
				}
				slot = next;
			}
		}

		T value_{};
		PropertyCallback primaryCallback_{};
		uint32_t primaryCallbackId_ = 0;
		uint32_t nextCallbackId_ = 1;
		std::unique_ptr<CallbackNode> extraCallbacks_{};
		Equal equal_{};
		// 只有 OnChanged 订阅过才非空；属性写路径 fast path 只读它。
		std::atomic<ChangedRegistry*> changed_{ nullptr };
		// 持有订阅表（用 shared_ptr 是为了让 alive/queued 令牌能在队列里多活一会儿）。
		std::shared_ptr<ChangedRegistry> changedOwner_;
	};

	using RectProperty = Property<D2D1_RECT_F, RectEqualComparator>;
	using ColorProperty = Property<D2D1_COLOR_F, ColorEqualComparator>;
	using TextStyleProperty = Property<TextStyle, TextStyleEqualComparator>;
	using StyledRangesProperty = Property<std::vector<StyledTextRange>, StyledRangesEqualComparator>;
	using FontProperty = Property<FontSpec, FontSpecEqualComparator>;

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

	template <typename Callback>
	inline FontProperty MakeFontProperty(FontSpec initialValue, Callback&& onDirty) {
		return FontProperty(std::move(initialValue), std::forward<Callback>(onDirty), FontSpecEqualComparator{});
	}

	namespace detail {
		class TextInput;
	}

	class UIComponent;

	// 帧调度接口：组件把"下一次需要帧的绝对时刻"登记到这里，宿主用一张有序表
	// （std::multimap）取最早时刻，O(log n) 插入、O(1) 取最小——不必每帧遍历
	// 全部组件（组件数几十上百，而"到点事件"通常只有 0~2 个）。
	// 线程：登记/撤销可能来自渲染线程（渲染、事件分发）或 UI 线程（自检钩子），
	// 实现方必须自己加锁，并且**不要在持锁时回调组件**（避免与组件内部锁形成环）。
	class FrameScheduler {
	public:
		virtual ~FrameScheduler() = default;
		virtual void ScheduleFrameAt(const UIComponent* component, std::chrono::steady_clock::time_point deadline) = 0;
		virtual void CancelFrameAt(const UIComponent* component) = 0;
	};

	// 视觉通道（9c）：opacity/translate/scale/rotate 统一由渲染路径施加，
	// 24 个控件零改动即可被动画。值在帧首提交（场景线程写、渲染线程读裸值），
	// 只要不是恒等状态，该控件就不进静态段（否则段重放会丢掉变换/透明度）。
	struct VisualState {
		float opacity = 1.0f;
		float translateX = 0.0f;
		float translateY = 0.0f;
		float scale = 1.0f;
		float rotate = 0.0f;
	};

	// 裁剪视口（终稿 §四 4.1）：布局期写入组件的**内联裁剪链**，绘制期 O(1) 读取。
	// 不再有"裁剪归属映射表"、不做 dynamic_cast、不沿 Parent() 推导。
	struct ClipViewport {
		D2D1_RECT_F clip{};              // 当前帧真值裁剪框
		float scrollX = 0.0f;            // 该裁剪容器本帧横向滚动偏移（段重放用）
		float scrollY = 0.0f;            // 纵向滚动偏移
		std::uint32_t generation = 0;    // 裁剪/主题代数（段 key 用）
	};

	inline bool ClipViewportEqual(const ClipViewport& lhs, const ClipViewport& rhs) {
		return std::fabs(lhs.clip.left - rhs.clip.left) <= 0.01f
			&& std::fabs(lhs.clip.top - rhs.clip.top) <= 0.01f
			&& std::fabs(lhs.clip.right - rhs.clip.right) <= 0.01f
			&& std::fabs(lhs.clip.bottom - rhs.clip.bottom) <= 0.01f
			&& std::fabs(lhs.scrollX - rhs.scrollX) <= 0.01f
			&& std::fabs(lhs.scrollY - rhs.scrollY) <= 0.01f
			&& lhs.generation == rhs.generation;
	}

	class UIComponent {
	public:
		// 宿主帧调度：任意线程 store 下一次到点绝对时刻（ns，0=未登记）。
		// 渲染线程只做 acquire load + 扫描，最坏阻塞 0。
		mutable std::atomic<int64_t> scheduledDeadlineNs{ 0 };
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

		virtual ~UIComponent() {
			// 控件销毁：owner 名下的动画全部冻结/Detached，不再写回本对象（防悬垂）。
			if (detail::g_animationDetachHook) {
				detail::g_animationDetachHook(this);
			}
		}

		void AttachFrameScheduler(FrameScheduler* scheduler) {
			frameScheduler_ = scheduler;
		}

		FrameScheduler* Scheduler() const {
			return frameScheduler_;
		}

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

		// ---- 裁剪链（终稿 §四 4.1）----
		// 布局期由 Container::Arrange 写入，绘制期 RenderEngine 直接读；定长、无分配。
		// 只在链真的变了时写（并 ++clipEpoch_），不动几何/命中。
		void SetClipChain(std::span<const ClipViewport> chain) {
			const std::uint8_t depth = static_cast<std::uint8_t>(
				(chain.size() < clipChain_.size()) ? chain.size() : clipChain_.size());
			bool changed = depth != clipDepth_;
			for (std::size_t index = 0; index < depth && !changed; ++index) {
				if (!ClipViewportEqual(chain[index], clipChain_[index])) {
					changed = true;
				}
			}
			if (!changed) {
				return;
			}
			for (std::size_t index = 0; index < depth; ++index) {
				clipChain_[index] = chain[index];
			}
			clipDepth_ = depth;
			++clipEpoch_;
		}

		[[nodiscard]] std::uint8_t ClipDepth() const {
			return clipDepth_;
		}

		[[nodiscard]] const ClipViewport& ClipAt(std::size_t index) const {
			return clipChain_[index < clipChain_.size() ? index : clipChain_.size() - 1];
		}

		[[nodiscard]] std::span<const ClipViewport> ClipChainView() const {
			return std::span<const ClipViewport>(clipChain_.data(), clipDepth_);
		}

		[[nodiscard]] std::uint64_t ClipEpoch() const {
			return clipEpoch_;
		}

		// R55：Popup lane 的 z 基值（诊断浮层 1000 之上）；实际 z = 基值 + 打开序号。
		static constexpr int kPopupLaneBaseZ = 2000;

		int ZIndex() const {
			// R55：弹层（Popup lane）的实际 z 由**打开序号**派生，后开的永远在最上；
			// 不再固定 2000（固定值会让同一 lane 的弹层按场景插入顺序绘制，后开的反被压住）。
			if (popupOrder_ != 0) {
				return kPopupLaneBaseZ + static_cast<int>(popupOrder_);
			}
			return zIndex_;
		}

		// ---- R55：Popup lane 打开序号 ----
		// 全局单调递增序号（进程级原子；多窗口共用同一序列，互相之间也保持"后开在上"）。
		static std::uint64_t NextPopupOrder() {
			static std::atomic<std::uint64_t> sequence{ 0 };
			return sequence.fetch_add(1, std::memory_order_relaxed) + 1;
		}

		// 弹层打开时调用：取新序号 → 该弹层排在所有先开弹层之上。
		// 只改排序状态，不触发重新布局（命中/绘制都读同一份 ZIndex）。
		void BringPopupToFront() {
			popupOrder_ = NextPopupOrder();
		}

		// 弹层完全关闭后调用（或由宿主在"不再打开"时清）：下次打开重新取序号。
		void ResetPopupOrder() {
			popupOrder_ = 0;
		}

		[[nodiscard]] std::uint64_t PopupOrder() const {
			return popupOrder_;
		}

		// R55：是否处于"参与打开序号排序"的打开态。默认等于 HasOpenPopup；
		// Tooltip 这类没有模态生命周期的气泡单独覆写（否则一出现就被清序号）。
		virtual bool PopupOpenForOrder() const {
			return HasOpenPopup();
		}

		// R37.2：Popup lane 的控件不参与普通绘制列表，宿主在诊断 pass 之后单独画，
		// 保证弹层真正压过诊断浮层（z 排序不够，诊断是独立 pass）。
		void SetPopupLayer(bool value) { popupLayer_ = value; }
		[[nodiscard]] bool IsPopupLayer() const { return popupLayer_; }

		// R31：控件所属 Layer（0 = 窗口主层）。主层渲染必须跳过非 0 层控件，
		// 否则 HUD 之类会被画两遍（主层一遍、层 context 一遍）。
		void SetHostLayer(int layer) { hostLayer_ = layer; }
		[[nodiscard]] int HostLayer() const { return hostLayer_; }

		bool Visible() const {
			// 两个来源取与：布局驱动的 visible_（比如单列模式下隐藏左卡）
			// 和宿主驱动的 ownerHidden_（比如画廊把非当前页整页藏起来）。
			// 分成两个维度是因为 Arrange() 每次都会把卡片里的控件强行设为可见，
			// 只用 visible_ 的话，页面级显隐会被下一帧布局覆盖掉。
			return visible_ && !ownerHidden_;
		}

		// R48：整棵父链都可见才算真的可见。画廊隐藏整页时只给页根 SetOwnerHidden，
		// 页内子控件（如 Skeleton）自身 visible_ 仍为 true；无限动画的 owner 判定
		// 必须看父链，否则隐藏页的 shimmer 会把窗口钉在 60fps。
		bool VisibleInHierarchy() const {
			if (!Visible()) {
				return false;
			}
			const UIComponent* ancestor = Parent();
			for (int depth = 0; ancestor != nullptr && depth < 64; ++depth) {
				if (!ancestor->Visible()) {
					return false;
				}
				ancestor = ancestor->Parent();
			}
			return true;
		}

		// 宿主级隐藏：切页、切标签页用。不受布局影响。
		void SetOwnerHidden(bool hidden) {
			if (ownerHidden_ == hidden) {
				return;
			}
			ownerHidden_ = hidden;
			if (hidden) {
				hovered_ = false;
				pressed_ = false;
			}
			// 故意不 MarkGeometryChanged()：显隐不让内容失效。
			// 重新显示时只要 bounds 没变，缓存的命令列表还能直接重放——
			// 这正是"切回已看过的页面几乎零成本"的前提。
			// 若重新布局后 bounds 真的变了，SetLayoutManagedBounds 会自己标脏。
		}

		bool OwnerHidden() const {
			return ownerHidden_;
		}

		// 诊断用：上一帧重新生成绘制内容的原因。
		// 1=不可缓存控件内容变了 2=缓存脏 3=没有缓存 4=尺寸变了
		// 5=动画 frame-tick 直绘（每帧都要重画，属正常但必须计入分子）。
		unsigned LastRebuildReason() const {
			return lastRebuildReason_;
		}


		bool Enabled() const {
			return enabled_;
		}

		bool Focused() const {
			return focused_;
		}

		// 诊断用：按下态（Layer 命中链路排查）。
		[[nodiscard]] bool PressedForTest() const {
			return pressed_;
		}

		virtual bool IsDynamic() const {
			return false;
		}

		// ---- 9c 视觉通道 ----
		[[nodiscard]] const VisualState& Visual() const {
			return visual_;
		}

		[[nodiscard]] bool HasVisualOverride() const {
			return visual_.opacity < 0.999f
				|| visual_.translateX != 0.0f || visual_.translateY != 0.0f
				|| visual_.scale != 1.0f || visual_.rotate != 0.0f;
		}

		void SetVisualOpacity(float value) {
			visual_.opacity = (std::clamp)(value, 0.0f, 1.0f);
		}

		void SetVisualTranslate(float x, float y) {
			visual_.translateX = x;
			visual_.translateY = y;
			detail::BumpGeometryEpoch();
		}

		void SetVisualScale(float value) {
			visual_.scale = value > 0.001f ? value : 0.001f;
			detail::BumpGeometryEpoch();
		}

		void SetVisualRotate(float degrees) {
			visual_.rotate = degrees;
			detail::BumpGeometryEpoch();
		}

		// 逆变换（平移 → 绕中心缩放 → 旋转 的解析逆），与 RenderWithVisual 的矩阵严格对应。
		[[nodiscard]] D2D1_POINT_2F InverseVisualPoint(D2D1_POINT_2F point) const {
			const float centerX = (bounds_.left + bounds_.right) * 0.5f;
			const float centerY = (bounds_.top + bounds_.bottom) * 0.5f;
			float x = point.x - visual_.translateX;
			float y = point.y - visual_.translateY;
			const float radians = -visual_.rotate * 3.14159265358979f / 180.0f;
			const float cosValue = std::cos(radians);
			const float sinValue = std::sin(radians);
			const float dx = x - centerX;
			const float dy = y - centerY;
			x = centerX + dx * cosValue - dy * sinValue;
			y = centerY + dx * sinValue + dy * cosValue;
			const float inverseScale = 1.0f / visual_.scale;
			return D2D1::Point2F(centerX + (x - centerX) * inverseScale, centerY + (y - centerY) * inverseScale);
		}

		// R15：把客户端坐标映射回本控件未变换的本地坐标。pressed/click 这类"在控件内部
// 再判一次 bounds"的逻辑必须走它，否则命中用变换后几何、触发却用静态 bounds（看着能点、点了没反应）。
		[[nodiscard]] D2D1_POINT_2F LocalPoint(D2D1_POINT_2F point) const {
			return HasVisualOverride() ? InverseVisualPoint(point) : point;
		}

		// R15：客户端坐标 → 本地坐标后的 bounds 判定（平移/缩放/旋转的逆变换）。
		// 组件内部所有"点在控件里"的判断统一用它，禁止裸 PointInRect(bounds_, point)。
		[[nodiscard]] bool ContainsPoint(D2D1_POINT_2F point) const {
			if (visual_.scale < 1e-4f) {
				return false;   // 近似不可逆：视为不可命中
			}
			return PointInRect(bounds_, LocalPoint(point));
		}

		// R15：视觉变换后的轴对齐包围盒。命中索引用它做空间索引/粗筛（精确判定仍走
		// HitTest 的逆变换 + 几何），否则 translate/scale 把可视图元移出静态 bounds 后，
		// 点落进"变换后可见、原 bounds 之外"的区域会被四叉树直接漏掉。
		[[nodiscard]] D2D1_RECT_F VisualBounds() const {
			if (visual_.translateX == 0.0f && visual_.translateY == 0.0f
				&& visual_.scale == 1.0f && visual_.rotate == 0.0f) {
				return bounds_;
			}
			const float centerX = (bounds_.left + bounds_.right) * 0.5f;
			const float centerY = (bounds_.top + bounds_.bottom) * 0.5f;
			const D2D1_MATRIX_3X2_F visual =
				D2D1::Matrix3x2F::Scale(visual_.scale, visual_.scale, D2D1::Point2F(centerX, centerY))
				* D2D1::Matrix3x2F::Rotation(visual_.rotate, D2D1::Point2F(centerX, centerY))
				* D2D1::Matrix3x2F::Translation(visual_.translateX, visual_.translateY);
			auto transform = [&visual](D2D1_POINT_2F point) {
				return D2D1::Point2F(
					point.x * visual._11 + point.y * visual._21 + visual._31,
					point.x * visual._12 + point.y * visual._22 + visual._32);
			};
			const D2D1_POINT_2F corners[4] = {
				transform(D2D1::Point2F(bounds_.left, bounds_.top)),
				transform(D2D1::Point2F(bounds_.right, bounds_.top)),
				transform(D2D1::Point2F(bounds_.right, bounds_.bottom)),
				transform(D2D1::Point2F(bounds_.left, bounds_.bottom)),
			};
			D2D1_RECT_F result = D2D1::RectF(corners[0].x, corners[0].y, corners[0].x, corners[0].y);
			for (const auto& corner : corners) {
				result.left = (std::min)(result.left, corner.x);
				result.top = (std::min)(result.top, corner.y);
				result.right = (std::max)(result.right, corner.x);
				result.bottom = (std::max)(result.bottom, corner.y);
			}
			return result;
		}

		// 施加视觉通道后直接画（不走缓存/静态段）：PushLayer/PopLayer 严格成对，
		// 不碰调用方已推入的裁剪层（卡片 AxisAlignedClip 与弹层层数保持平衡）。
		void RenderWithVisual(ID2D1DeviceContext* context) {
			if (!context) {
				return;
			}
			const bool layered = visual_.opacity < 0.999f;
			D2D1_MATRIX_3X2_F previous{};
			context->GetTransform(&previous);
			const D2D1_POINT_2F center = D2D1::Point2F(
				(bounds_.left + bounds_.right) * 0.5f, (bounds_.top + bounds_.bottom) * 0.5f);
			const D2D1_MATRIX_3X2_F visual =
				D2D1::Matrix3x2F::Scale(visual_.scale, visual_.scale, center)
				* D2D1::Matrix3x2F::Rotation(visual_.rotate, center)
				* D2D1::Matrix3x2F::Translation(visual_.translateX, visual_.translateY);
			context->SetTransform(visual * previous);
			if (layered) {
				const D2D1_LAYER_PARAMETERS1 parameters = D2D1::LayerParameters1(
					D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
					D2D1::IdentityMatrix(), visual_.opacity, nullptr, D2D1_LAYER_OPTIONS1_NONE);
				context->PushLayer(&parameters, nullptr);
			}
			Render(context);
			if (layered) {
				context->PopLayer();   // 与上面的 PushLayer 严格配对
			}
			context->SetTransform(previous);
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

		// 调试用标识：AddSceneComponent 时写入场景 id。
		// 只服务于 FUSION_DIRTY_TRACE 的诊断输出——"这个帧重建了哪些控件"，
		// 没有它就只能看到 "5 / 37" 这种数字，无法判断是谁在白白重建。
		void SetDebugId(std::string id) {
			debugId_ = std::move(id);
		}

		const std::string& DebugId() const {
			return debugId_;
		}

		virtual bool SupportsCachedRendering() const {
			return true;
		}

		bool NeedsRedraw() const {
			return dirty_ || cacheDirty_;
		}

		void MarkDirty() {
			TraceDirtyOrigin("MarkDirty");
			dirty_ = true;
		}

		// 带原因标签的版本（诊断用）：调用方明确知道自己是哪条路径。
		void MarkDirtyFrom(const char* source) {
			TraceDirtyOrigin(source);
			dirty_ = true;
		}

		// 宿主已经把这一帧画出来了（比如整段按滚动量平移重放），清掉 dirty_。
		// 只清"要不要重画"，不动缓存内容。
		void AcknowledgeDraw() {
			dirty_ = false;
		}

		// 组件这一帧完全落在裁剪框外，宿主没有画它。
		// 对不可缓存控件（TextInput / ProgressBar）没有"旧缓存"可言，
		// 把 cacheDirty_ 一并清掉：不清的话它会永远挂着"待重画"，
		// 宿主误以为还有脏控件、每帧空转，诊断面板也会永远把它算成重录。
		// 可缓存控件的 cacheDirty_ 必须保留——重新进入视区时还要按它重录。
		void AcknowledgeCulledDraw() {
			dirty_ = false;
			if (!SupportsCachedRendering()) {
				cacheDirty_ = false;
				ResetContentChanged();
			}
		}

		// 静态命令列表已经按当前内容重录完成。直接画（RenderCached 的非缓存分支）
		// 只代表这一帧画了，不代表静态段已经重录；只有录完这一段才能清内容脏标记，
		// 否则下一次悬停结束复用旧段时，TextInput 的 cacheDirty_ 已被直接画清掉，
		// SegmentNeedsRebuild 会误判"没变"并重放注入前的旧文字。
		void AcknowledgeStaticRecording() {
			dirty_ = false;
			cacheDirty_ = false;
			ResetContentChanged();
		}

		void MarkContentChanged() {
			TraceDirtyOrigin("MarkContentChanged");
			contentChanged_ = true;
			cacheDirty_ = true;
			dirty_ = true;
		}

		void MarkContentChangedFrom(const char* source) {
			TraceDirtyOrigin(source);
			contentChanged_ = true;
			cacheDirty_ = true;
			dirty_ = true;
		}

		void ClearRenderCache() {
			renderCache_.Reset();
			++renderCacheGeneration_;
			cacheDirty_ = true;
			dirty_ = true;
		}

		// 静态段缓存键：每次本控件的 renderCache_ 命令列表被重建/清空就 +1。
		// 静态段命令列表里保存的是对旧 renderCache_ 的引用（DrawImage），
		// 归档段被换页/结构变化重放时，仅看 cacheDirty_ 会漏掉"控件缓存已换代"，
		// 于是重放 20 秒前的旧字形。宿主把它写进段 key，见 host.hpp。
		[[nodiscard]] std::uint64_t RenderCacheGeneration() const {
			return renderCacheGeneration_;
		}

		bool NeedsCacheRefresh() const {
			// 不支持缓存渲染的控件永远不会生成 renderCache_。
			// 如果这里仍按 "!renderCache_ 就需要刷新" 判断，它们会让所在的静态段
			// 每帧都被判定为脏、整段重录——那比每帧画一次还贵。
			// 对这类控件，"需要刷新"只等于"内容变了"。
			if (!SupportsCachedRendering()) {
				return cacheDirty_;
			}
			if (cacheDirty_ || !renderCache_) {
				return true;
			}
			// 缓存按控件局部坐标录制，只有**尺寸**变了才需要重录；
			// 纯平移在绘制时用平移量重放（见 DrawRenderCache）。
			const float width = bounds_.right - bounds_.left;
			const float height = bounds_.bottom - bounds_.top;
			return std::fabs(cacheWidth_ - width) > 0.01f || std::fabs(cacheHeight_ - height) > 0.01f;
		}

		bool RenderCached(ID2D1DeviceContext* context) {
			if (!context || !visible_) {
				return false;
			}
			// 9c：有视觉通道覆盖（opacity/translate/scale/rotate）的控件不进静态段，
			// 逐帧直接画并施加变换/透明度；缓存内容与视觉通道无关，恢复恒等后再重录。
			if (HasVisualOverride()) {
				lastRebuildReason_ = 5;
				RenderWithVisual(context);
				dirty_ = false;
				cacheDirty_ = true;
				ResetContentChanged();
				return true;
			}
			bool rebuilt = false;
			lastRebuildReason_ = 0;
			if (!SupportsCachedRendering()) {
				// 同理：这里返回的是"这一帧是否真的重绘了内容"，
				// 而不是 !renderCache_ 恒真——后者会让诊断面板永远显示至少 1。
				// 除了 MarkContentChanged 引起的 cacheDirty_，动画直绘
				// （frame tick：ProgressBar 的三角波、TextInput 的焦点态）也
				// 每帧重新生成命令，必须计入，否则"有动画却 0 次重绘"。
				const bool frameTick = WantsFrameTick();
				const bool redrew = frameTick || cacheDirty_;
				lastRebuildReason_ = frameTick ? 5 : 1;
				Render(context);
				dirty_ = false;
				// 这类控件根本没有 renderCache_，不存在"等静态段录完再清"的问题：
				// 画到屏幕上就是最终状态，必须在这里清。以前不清，cacheDirty_ 一旦
				// 被 MarkContentChanged() 置真就永远为真——诊断面板每帧都把它们算成
				// "重录"（Home 页静止时那 5 个就是它们），宿主也会因为
				// NeedsRedraw() 恒真而不停出帧。真正的动态重绘由
				// IsDynamic()/WantsFrameTick() 决定，不靠这个脏标记。
				cacheDirty_ = false;
				ResetContentChanged();
				return redrew;
			}
			const bool animationOnly = IsOnlyAnimating();
			if (WantsFrameTick()) {
				// 每帧直绘（动画在跑）：内容是真的重新生成了，必须计入分子。
				// 以前这里返回 false，读数就变成"动画明明每帧在重画，却 0 次重绘"。
				lastRebuildReason_ = 5;
				Render(context);
				dirty_ = false;
				return true;
			}
			if (NeedsCacheRefresh()) {
				if (!animationOnly) {
					// 2=缓存脏（悬停/按下/动画） 3=压根没有缓存 4=尺寸变了
					// 5=frame-tick 直绘（动画每帧重画，见上面）
					lastRebuildReason_ = cacheDirty_ ? 2 : (renderCache_ ? 4 : 3);
					RebuildRenderCache(context);
					rebuilt = true;
				}
			}
			if (animationOnly || !renderCache_) {
				// 动画期间刻意不重建缓存（直接画当前帧），或者缓存建立失败：
				// 这一帧的内容反正都是刚生成的，按直绘记账。
				lastRebuildReason_ = animationOnly ? 5 : 3;
				Render(context);
				dirty_ = false;
				return true;
			}
			if (renderCache_) {
				DrawRenderCache(context);
			}
			dirty_ = false;
			return rebuilt;
		}

		// 缓存按控件局部坐标录制，所以重放时补一个平移到当前 bounds 原点。
		// 这样"控件只是被挪了个位置"不需要重录——滚动、切页的绝大部分开销就消了。
		void DrawRenderCache(ID2D1DeviceContext* context) {
			D2D1_MATRIX_3X2_F previous{};
			context->GetTransform(&previous);
			context->SetTransform(D2D1::Matrix3x2F::Translation(bounds_.left, bounds_.top) * previous);
			context->DrawImage(renderCache_.Get());
			context->SetTransform(previous);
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
			// 新一次按下：清掉上一轮拖拽留下的"抑制点击"标记。
			clickSuppressed_ = false;
			Animate(pressAnimation_, 1.0f);
		}

		virtual void OnPointerUp(D2D1_POINT_2F) {
			pressed_ = false;
			Animate(pressAnimation_, 0.0f);
		}

		virtual void OnPointerMove(D2D1_POINT_2F) {}
		// 每次 WM_MOUSEMOVE 都会对当前悬停目标调用（不需要指针捕获）：
		// MenuBar 靠它做"已展开时移到别的顶级项就切换"。
		virtual void OnPointerHover(D2D1_POINT_2F) {}

		// ---- 8a：拖拽（facade 通过 DragTarget 注入；宿主按指针 id 派发）----
		void SetDragTarget(::ui::DragTarget* target) { dragTarget_ = target; }
		[[nodiscard]] ::ui::DragTarget* DragTargetPtr() const { return dragTarget_; }
		[[nodiscard]] virtual bool WantsDrag() const {
			return dragTarget_ != nullptr && dragTarget_->WantsDrag();
		}
		[[nodiscard]] virtual float DragThreshold() const {
			return dragTarget_ != nullptr ? dragTarget_->DragThreshold() : 4.0f;
		}
		// 拖拽真正越过阈值（OnDragStart 已派发）时由宿主置位：本指针松开时
		// 不得再派发 OnClick（docs/EVENTS.md §2.5 "与点击互斥"）。
		// 派生控件在点击判定里调用 ConsumeClickSuppression()（读并清零）。
		void SuppressClickForDrag() { clickSuppressed_ = true; }
		[[nodiscard]] bool ClickSuppressed() const { return clickSuppressed_; }
		[[nodiscard]] bool ConsumeClickSuppression() {
			const bool suppressed = clickSuppressed_;
			clickSuppressed_ = false;
			return suppressed;
		}

		// ---- 8b：内容驱动 SizeHint ----
		// 返回内容在该宽度下排版后的实际尺寸（不是 preferred 默认值）。
		// {0,0} = 控件没有内容尺寸，调用方回退到 preferred/default。
		[[nodiscard]] virtual D2D1_SIZE_F ContentSize(float availableWidth) const {
			(void)availableWidth;
			return D2D1::SizeF(0.0f, 0.0f);
		}
		[[nodiscard]] virtual float MeasureHint(float availableWidth) const {
			return ContentSize(availableWidth).height;
		}

		// ---- 8a：指针捕获（按指针 id）----
		// 输入线程在派发前 SetActivePointerId；facade 的 CapturePointer(pointerId) 只
		// 登记请求，宿主在该指针本次派发结束时消费（单线程、无锁）。捕获关系按指针
		// 独立：左键拖拽中右键按下不会改写这里的 pointerId。
		void CapturePointer(int pointerId) {
			if (pointerId >= 1 && pointerId <= 3) {
				pendingCapturePointerId_ = pointerId;
				pointerCaptureRequest_ = 1;
			}
		}
		void ReleasePointer(int pointerId) {
			if (pointerId >= 1 && pointerId <= 3) {
				pendingCapturePointerId_ = pointerId;
				pointerCaptureRequest_ = -1;
			}
		}
		[[nodiscard]] int PendingCapturePointerId() const { return pendingCapturePointerId_; }
		[[nodiscard]] bool IsPointerCaptured() const { return pointerCaptured_; }
		[[nodiscard]] int CapturedPointerId() const { return capturedPointerId_; }
		void SetPointerCaptured(bool captured) {
			pointerCaptured_ = captured;
			if (!captured) {
				capturedPointerId_ = 0;
			}
		}
		void SetPointerCapturedForPointer(bool captured, int pointerId) {
			pointerCaptured_ = captured;
			capturedPointerId_ = captured ? pointerId : 0;
		}
		virtual bool OnDragStart(const ::ui::DragEvent& event) {
			return dragTarget_ != nullptr && dragTarget_->DragStart(event);
		}
		virtual bool OnDrag(const ::ui::DragEvent& event) {
			return dragTarget_ != nullptr && dragTarget_->DragMove(event);
		}
		virtual void OnDragEnd(const ::ui::DragEvent& event) {
			if (dragTarget_ != nullptr) {
				dragTarget_->DragEnd(event);
			}
		}

		// 宿主在派发一次输入前写入当前指针 id；facade 的 CapturePointer()/
		// ReleasePointer() 只登记请求，宿主在同一次派发结束时消费（单线程、无锁）。
		void SetActivePointerId(int id) { activePointerId_ = id; }
		[[nodiscard]] int ActivePointerId() const { return activePointerId_; }
		void RequestPointerCapture(bool capture) {
			if (capture) {
				CapturePointer(activePointerId_);
			}
			else {
				ReleasePointer(activePointerId_);
			}
		}
		[[nodiscard]] int ConsumePointerCaptureRequest() {
			const int request = pointerCaptureRequest_;
			pointerCaptureRequest_ = 0;
			return request;
		}
		virtual bool OnMouseWheel(int, D2D1_POINT_2F) { return false; }
		virtual void OnKeyDown(WPARAM, const KeyModifiers&) {}
		virtual void OnChar(wchar_t) {}
		virtual void OnImeStart(HWND) {}
		virtual void OnImeComposition(HWND, LPARAM) {}
		virtual void OnImeEnd(HWND) {}
		virtual void RefreshImeWindowPosition(HWND) {}

		// 内嵌文本引擎：Input / Textarea / Combobox 的控件是 TextInputSurface 外壳，
		// 真正排版光标的 detail::TextInput 在它内部（不在顶层）。宿主必须能拿到它，
		// 才能注入 IME 插入符接收方（SetImeCaretSink）与 IME 窗口（BindImeWindow）；
		// 拿不到时 host 的 imeCaret_ 永远 invalid → ITextStoreACP::GetTextExt 返回
		// TS_E_NOLAYOUT → 输入法只能把候选窗放到屏幕默认位置（右下角）。
		// 默认没有；TextInput 返回 this，TextInputSurface 返回 &input_。
		virtual detail::TextInput* ImeTextInput() { return nullptr; }

		virtual bool HasOpenPopup() const {
			return false;
		}

		virtual bool CapturePointerOutsidePopup() const {
			return false;
		}

		virtual bool PopupHitTest(D2D1_POINT_2F point) const {
			return HasOpenPopup() && ContainsPoint(point);
		}

		virtual bool HitTest(ID2D1Factory1* factory, D2D1_POINT_2F point) const {
			if (!visible_ || !enabled_) {
				return false;
			}
			// R15：scale 近似 0 时逆变换不可用（除零），直接视为不可命中。
			if (visual_.scale < 1e-4f) {
				return false;
			}
			// R15：带 transform 的命中用解析逆变换把指针映射回本地坐标，再判 bounds/几何。
			// 可视区即命中区（缩放/旋转后同样成立）。
			if (visual_.translateX != 0.0f || visual_.translateY != 0.0f
				|| visual_.scale != 1.0f || visual_.rotate != 0.0f) {
				point = InverseVisualPoint(point);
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
			TraceDirtyOrigin("MarkCacheDirty");
			cacheDirty_ = true;
			dirty_ = true;
		}

		void MarkCacheDirtyFrom(const char* source) {
			TraceDirtyOrigin(source);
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

		// R19.5 子树作用域：容器（Container::theme）设置后，本控件绘制时用这组
		// tokens 解析颜色角色；空 = 继承宿主全局主题。只由场景线程/渲染线程写。
		std::optional<::ui::ThemeTokens> themeScope;

		// 作用域 tokens（供宿主绘制前设置线程当前主题）。空 = 用全局主题。
		[[nodiscard]] const ::ui::ThemeTokens* ThemeScopeTokens() const {
			return themeScope.has_value() ? &*themeScope : nullptr;
		}

	protected:
		D2D1_RECT_F& bounds_;
		RectProperty boundsProperty_;
		Property<float> x_;
		Property<float> y_;
		Property<UIComponent*> parent_;
		// 裁剪链：由 Container::Arrange 布局期写入（定长 4，设计上限：卡片→滚动→控件→嵌套）。
		std::array<ClipViewport, 4> clipChain_{};
		std::uint8_t clipDepth_ = 0;
		std::uint64_t clipEpoch_ = 0;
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
			// 只是位置/尺寸变了：不置 cacheDirty_。
			// 缓存是局部坐标录的，平移能直接重放；尺寸变化由 NeedsCacheRefresh 比较。
			detail::BumpGeometryEpoch();
			MarkDirty();
		}

		void OnPositionPropertyChanged() {
			if (positionSyncGuard_ || layoutManaged_) {
				MarkDirty();
				return;
			}
			const float width = bounds_.right - bounds_.left;
			const float height = bounds_.bottom - bounds_.top;
			positionSyncGuard_ = true;
			boundsProperty_ = D2D1::RectF(x_, y_, x_ + width, y_ + height);
			positionSyncGuard_ = false;
			detail::BumpGeometryEpoch();
		}

		void OnParentPropertyChanged() {
			MarkDirty();
		}

		void OnVisiblePropertyChanged() {
			if (!visible_) {
				// 只有"真的处在悬停/按下/聚焦状态"才需要重置并重录。
				// 无条件重录的话，逐页预热等于白做：每页被隐藏一次就把整页的
				// 缓存作废，下次切回来还得全部重录（Release 实测 3.1–3.2ms）。
				const bool needsReset = hovered_ || pressed_ || focused_
					|| hoverAnimation_.Value() > 1e-3f
					|| pressAnimation_.Value() > 1e-3f
					|| focusAnimation_.Value() > 1e-3f;
				if (!needsReset) {
					return;
				}
				hovered_ = false;
				pressed_ = false;
				focused_ = false;
				Animate(hoverAnimation_, 0.0f, 0.10);
				Animate(pressAnimation_, 0.0f, 0.10);
				Animate(focusAnimation_, 0.0f, 0.10);
				// 隐藏时交互状态被重置了，缓存里的样子不再对，必须重录。
				MarkContentChanged();
				return;
			}
			// 重新显示时内容一个字没变，缓存直接拿来用。
			MarkDirty();
		}

		Property<int> zIndex_;
		// R55：Popup lane 打开序号（0 = 未打开/未排序）。ZIndex() 由它派生实际 z。
		std::uint64_t popupOrder_ = 0;
		Property<bool> visible_;
		Property<bool> enabled_;
		Property<bool> hovered_;
		bool popupLayer_ = false;
		int hostLayer_ = 0;
		// 8a：拖拽目标（facade）与每指针捕获状态；只在输入线程与组件销毁路径读写。
		::ui::DragTarget* dragTarget_ = nullptr;
		int activePointerId_ = 1;
		int pointerCaptureRequest_ = 0;
		int pendingCapturePointerId_ = 0;
		int capturedPointerId_ = 0;
		bool pointerCaptured_ = false;
		bool clickSuppressed_ = false;
		Property<bool> pressed_;
		Property<bool> focused_;
		UIAnimationSystem* animator_ = nullptr;
		// 帧调度挂钩（宿主注入）。只有"有到点事件"的组件才需要它。
		FrameScheduler* frameScheduler_ = nullptr;
		UIAnimation hoverAnimation_{};
		UIAnimation pressAnimation_{};
		UIAnimation focusAnimation_{};
		std::unordered_map<std::wstring, UIAnimation> customAnimations_;
		VisualState visual_{};
		bool dirty_ = true;
		bool cacheDirty_ = true;
		bool contentChanged_ = true;
		bool ownerHidden_ = false;
		mutable unsigned char lastRebuildReason_ = 0;
		// 录制缓存时的控件尺寸；纯平移不影响缓存，尺寸变化才要重录。
		float cacheWidth_ = -1.0f;
		float cacheHeight_ = -1.0f;
		std::string debugId_;
		std::uint64_t renderCacheGeneration_ = 0;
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
		void TraceDirtyOrigin(const char* source) const {
			if (!detail::DirtyOriginTraceEnabled()) {
				return;
			}
			detail::WriteDirtyOriginLog(this, debugId_, source);
		}

		void RebuildRenderCache(ID2D1DeviceContext* context) {
			ComPtr<ID2D1Image> previousTarget;
			context->GetTarget(&previousTarget);
			renderCache_.Reset();
			context->CreateCommandList(&renderCache_);
			if (!renderCache_) {
				return;
			}
			// 按局部坐标录制（原点挪到 bounds 左上角），重放时再平移回去。
			// 这样控件只是被挪位置时缓存依然有效。
			D2D1_MATRIX_3X2_F previousTransform{};
			context->GetTransform(&previousTransform);
			context->SetTarget(renderCache_.Get());
			context->SetTransform(D2D1::Matrix3x2F::Translation(-bounds_.left, -bounds_.top) * previousTransform);
			Render(context);
			context->SetTransform(previousTransform);
			context->SetTarget(previousTarget.Get());
			renderCache_->Close();
			++renderCacheGeneration_;
			cacheWidth_ = bounds_.right - bounds_.left;
			cacheHeight_ = bounds_.bottom - bounds_.top;
			cacheDirty_ = false;
			ResetContentChanged();
			dirty_ = false;
		}
	};


} // namespace fusion::ui

#endif  // FUSION_UI_CORE_UI_COMPONENT_HPP
