#ifndef FUSION_UI_CORE_LAYER_HPP
#define FUSION_UI_CORE_LAYER_HPP

// ui::Layer —— R31 的 Layer 句柄：一个 swapchain + 一个 DComp visual（实现见
// ui/core/canvas_layer.hpp）。用户拿到的是稳定句柄：
//
//   auto& layer = app.CreateLayer({ .width = 320, .height = 200, .z = 2 });
//   layer.z = 3;          // 属性（R29），帧边界生效
//   layer.visible = false;
//   layer.Add<ui::Button>({ .text = L"HUD" });   // 控件坐标是层内坐标
//
// 线程契约（R27）：
//   | 操作                     | 允许线程        | 同步机制                  | 最坏阻塞 |
//   | z / visible 属性写       | 任意            | 原子 store + 置脏          | 一次赋值 |
//   | Add<T>（结构变更）       | 构造线程(Run 前) | 单线程场景容器             | 一次 push |
//   | 控件属性写               | 任意            | 控件自己的 Property       | 一次赋值 |
//
// 命中测试仍走宿主场景树：层内控件的 bounds 由 LayerHost 在帧首换算成窗口坐标，
// 跨层按 z 从高到低派发。

#include "fusion/ui/api/widgets.hpp"

#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace ui {

	namespace detail {
		class LayerHost;
		class CanvasComponent;
	}

	struct LayerOptions {
		float width = 320.0f;
		float height = 200.0f;
		int z = 1;
	};

	// App 实现：把 Layer::Add<T> 造出来的 facade 收进场景（带 layer id）。
	class LayerSceneSink {
	public:
		virtual ~LayerSceneSink() = default;
		virtual void AdoptLayerWidget(std::unique_ptr<WidgetFacade> facade, int layerId) = 0;
	};

	class Layer {
	public:
		// 由 App 创建（sink/context 必须有效，否则 Add 断言）。
		Layer(LayerSceneSink* sink, const detail::WidgetContext* context, int id, bool hasCanvas)
			: sink_(sink), context_(context), id_(id), hasCanvas_(hasCanvas) {
		}

		Layer(const Layer&) = delete;
		Layer& operator=(const Layer&) = delete;
		Layer(Layer&&) = delete;
		Layer& operator=(Layer&&) = delete;

		// 动作/工厂（R29 边界）：把控件加进这一层。只允许 Run() 之前调用。
		template <typename T>
		T& Add(typename T::Options options = {}) {
			static_assert(std::is_base_of_v<WidgetFacade, T>,
				"Layer::Add<T> 的 T 必须是 ui::WidgetFacade 的派生类（ui::Button/TextBlock/...）");
			aver::verify(sink_ != nullptr && context_ != nullptr,
				"Layer::Add 失败：Layer 没有绑定 App 场景（只能由 App::CreateLayer 创建）");
			auto facade = std::make_unique<T>(*context_, std::move(options));
			T& handle = *facade;
			sink_->AdoptLayerWidget(std::move(facade), id_);
			return handle;
		}

		[[nodiscard]] int Id() const {
			return id_;
		}

		[[nodiscard]] bool HasCanvas() const {
			return hasCanvas_;
		}

		// 动作：内容/状态变化，请求下一帧重画该层。
		void MarkDirty() {
			if (onDirty_) {
				onDirty_();
			}
		}

		Property<int> z = Property<int>(
			[this] { return zValue_; },
			[this](int value) {
				zValue_ = value;
				if (onZChanged_) {
					onZChanged_(value);
				}
			});

		Property<bool> visible = Property<bool>(
			[this] { return visibleValue_; },
			[this](bool value) {
				visibleValue_ = value;
				if (onVisibleChanged_) {
					onVisibleChanged_(value);
				}
			});

	private:
		friend class App;

		// 宿主在创建 Layer 时接上：z/visible 写要落到 LayerHost 的帧首提交表。
		void BindHostCallbacks(std::function<void(int)> onZ, std::function<void(bool)> onVisible, std::function<void()> onDirty) {
			onZChanged_ = std::move(onZ);
			onVisibleChanged_ = std::move(onVisible);
			onDirty_ = std::move(onDirty);
		}

		// 动作：内容/状态变化，请求下一帧重画该层。
		LayerSceneSink* sink_ = nullptr;
		const detail::WidgetContext* context_ = nullptr;
		int id_ = 0;
		bool hasCanvas_ = false;
		int zValue_ = 1;
		bool visibleValue_ = true;
		std::function<void(int)> onZChanged_;
		std::function<void(bool)> onVisibleChanged_;
		std::function<void()> onDirty_;
	};

	// app.layers：只读视图（不暴露 vector，防止调用方 push/pop 改变层表）。
	class LayerCollection {
	public:
		using const_iterator = std::vector<Layer*>::const_iterator;

		[[nodiscard]] size_t size() const {
			return items_.size();
		}

		[[nodiscard]] bool empty() const {
			return items_.empty();
		}

		[[nodiscard]] Layer& operator[](size_t index) const {
			aver::verify(index < items_.size(), "LayerCollection::operator[] 越界：请先检查 layers.size()");
			return *items_[index];
		}

		[[nodiscard]] const_iterator begin() const {
			return items_.begin();
		}

		[[nodiscard]] const_iterator end() const {
			return items_.end();
		}

	private:
		friend class App;
		std::vector<Layer*> items_;
	};

} // namespace ui

#endif  // FUSION_UI_CORE_LAYER_HPP
