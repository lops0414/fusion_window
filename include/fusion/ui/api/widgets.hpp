#ifndef FUSION_UI_API_WIDGETS_HPP
#define FUSION_UI_API_WIDGETS_HPP

// 六个控件门面：TextBlock / Button / TextInput / ListBox / Checkbox / Switch。
//
// 这一层只做**组合**：每个 facade 内部持有一个现有 detail::Xxx，转交构造参数、
// 暴露最少属性与订阅入口。不改 ui/components/* 的内部实现。
//
// 对外状态一律是 ui::Property 成员（AGENTS.md R29）：
//   widget.text = L"x" / std::wstring s = widget.text / widget.text == L"x" /
//   std::format(L"{}", widget.text)；**没有** Text/SetText/Checked/SetChecked 这类存取器。
//
// 线程契约（R27，第 1 步）：
//   · 属性写（text / checked）
//       text  -> 任意线程直接写底层 Property（TextInput 走 TsfSetState 的 textMutex_），
//                写后只标脏，下一帧渲染线程生效；
//       checked -> 任意线程写底层 Property<bool>，下一帧生效。
//     本步底层 Property 还是裸值，跨线程并发写的数据竞争是**已知技术债**，
//     第 4 步用 WidgetCell + 帧首 commit 修掉；接口不变。
//   · 事件订阅/回调：触发线程执行（Click 在输入线程、TextChanged 在 TSF 线程），
//     回调前**不持任何 GUI 锁**（5d 起 TextInput 的变更回调在 textMutex_ 之外派发）。
//   · Add<T> 是结构变更：只能在 App::Run() 之前调用。
	//   · text/accentColor 走 WidgetCell（第 4 步）：写只进 inbox，场景线程帧首
	//     CommitFrame() 一次提交进底层 Property；渲染线程仍读普通引用（零原子读）。
	//     TextInput 的 text 例外：R23 规定文档文本只有一份，直写 TsfSetState。
//
// 高度表（Column 布局用）：
//   Button 44 / TextBlock 26 / TextInput 60（多行 132）/ ListBox 132 /
//   Checkbox 32 / Switch 32。

#include "fusion/ui/core/animation.hpp"
#include "fusion/ui/core/align.hpp"
#include "fusion/ui/core/anchors.hpp"
#include "fusion/ui/core/grid_track.hpp"
#include "fusion/ui/detail/font_registry.hpp"
#include "fusion/ui/components/primitives/button.hpp"
#include "fusion/ui/components/primitives/checkbox.hpp"
#include "fusion/ui/components/data/list_box.hpp"
#include "fusion/ui/components/primitives/switch_toggle.hpp"
#include "fusion/ui/components/text/text_block.hpp"
#include "fusion/ui/components/inputs/text_input.hpp"
#include "fusion/ui/core/events.hpp"
#include "fusion/ui/core/events.hpp"
#include "fusion/ui/theme/theme.hpp"
#include "fusion/ui/core/transition.hpp"
#include "fusion/ui/core/widget_cell.hpp"

#include <dwrite.h>
#include <wrl.h>


namespace fusion::ui { class ComponentStore; }

namespace ui {

	class App;

	// R16：公开 API 用 ui::FontSpec / ui::FontRegistry（实现类型在 fusion::ui）。
	using fusion::ui::FontFormatOptions;
	using fusion::ui::FontHandle;
	using fusion::ui::FontRegistry;
	using fusion::ui::FontSpec;
	using fusion::ui::TextRun;
	// R62：一等尺寸（docs/FACADE_SIZE.md）。
	using fusion::ui::Size;

	// 一次文本变更的有界描述（component 层定义；回调里不携带全文，R23）。
	using fusion::ui::TextChange;

	enum class CanvasMode;
	class Layer;

	namespace detail {

		class CanvasComponent;
		class LayerHost;

		// App 在构造时创建 DirectWrite 工厂，之后每个 facade 用它建文本格式。
		// WidgetContext 只在 App::Run() 之前的构建阶段被读；Host 建好后不再修改。
		struct WidgetContext {
			// 拥有本控件的 App（ComponentFacade::Add / 内嵌容器分配用）。
			// 只在 App 构造期写入一次；facade 只读。
			ui::App* app = nullptr;
			Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory;
			// R16：App 拥有的字体注册表。所有 facade 的 format 都从这里 Resolve，
			// 禁止再自己 CreateTextFormat；为空时退化为旧行为（仅迁移期测试）。
			fusion::ui::FontRegistry* fonts = nullptr;
			// Spinner 等需要 D2D 几何的控件用；MULTI_THREADED 是因为几何可能在
			// 渲染线程创建（Spinner::EnsureArc），不能是 SINGLE_THREADED 工厂。
			Microsoft::WRL::ComPtr<ID2D1Factory1> d2dFactory;
			Theme theme{};
			// R19：控件取色的唯一来源（light/dark token）。theme 保留旧字段做迁移期镜像，
			// 组件颜色必须从 tokens 取，不再读 theme.surfaceColor 之类。
			ThemeTokens tokens{};
			// App 注入：属性写后叫醒渲染线程，保证"任意线程写、下一帧生效"真的有一帧。
			std::function<void()> requestRedraw;
			// 8a/8d：布局输入变了（bounds / align / preferred*）时请求**重排**，
			// 不只是重绘——Overlay 的显式 bounds 在 Arrange 里消费，只重绘会画在旧位置。
			std::function<void()> requestLayout;
			// R31：App 拥有的 LayerHost 与 Layer 0 句柄。Canvas 构造时用它们
			// 申请自己的 swapchain 层；普通控件用 layer 属性迁移。
			LayerHost* layerHost = nullptr;
			Layer* hostLayer = nullptr;
			// R62 / 阶段 2：属性宿主（Property 的 dirty 0→1 时叫醒渲染线程）与组件表。
			// 老 facade 继续用上面的 requestRedraw，新组件从 host 走——两条路并存到阶段 4。
			common::PropertyHost* propertyHost = nullptr;
			fusion::ui::ComponentStore* components = nullptr;
			std::function<Layer*(CanvasComponent*, float, float, CanvasMode)> createCanvasLayer;
		};

		// R16：facade 统一入口——format 全部由 FontRegistry 按 FontSpec 缓存解析。
		// 迁移期 WidgetContext.fonts 为空时也走临时 Registry（不在渲染路径现建 format）。
		inline Microsoft::WRL::ComPtr<IDWriteTextFormat> CreateWidgetTextFormat(
			const WidgetContext& context,
			const FontSpec& spec,
			DWRITE_PARAGRAPH_ALIGNMENT paragraphAlignment,
			DWRITE_TEXT_ALIGNMENT textAlignment = DWRITE_TEXT_ALIGNMENT_LEADING,
			DWRITE_WORD_WRAPPING wrapping = DWRITE_WORD_WRAPPING_NO_WRAP,
			float lineSpacing = 0.0f) {
			FontFormatOptions options;
			options.textAlignment = textAlignment;
			options.paragraphAlignment = paragraphAlignment;
			options.wrapping = wrapping;
			options.lineSpacing = lineSpacing;
			FontHandle handle;
			if (context.fonts) {
				handle = context.fonts->ResolveFormat(spec, options);
			}
			else if (context.dwriteFactory) {
				FontSpec defaultSpec;
				defaultSpec.families = { context.theme.fontFamily };
				defaultSpec.size = spec.size;
				FontRegistry fallbackRegistry(context.dwriteFactory, std::move(defaultSpec));
				handle = fallbackRegistry.ResolveFormat(spec, options);
			}
			if (!handle) {
				return {};
			}
			IDWriteTextFormat* raw = handle.Get();
			raw->AddRef();
			Microsoft::WRL::ComPtr<IDWriteTextFormat> format;
			format.Attach(raw);
			return format;
		}

		// 6a'-0：facade 统一走这一个重载——字体族来自 DefaultFont / 兼容参数。
		inline Microsoft::WRL::ComPtr<IDWriteTextFormat> CreateWidgetTextFormat(
			const WidgetContext& context,
			float fontSize,
			DWRITE_FONT_WEIGHT weight,
			DWRITE_PARAGRAPH_ALIGNMENT paragraphAlignment,
			DWRITE_TEXT_ALIGNMENT textAlignment = DWRITE_TEXT_ALIGNMENT_LEADING,
			DWRITE_WORD_WRAPPING wrapping = DWRITE_WORD_WRAPPING_NO_WRAP,
			const wchar_t* fontFamily = nullptr,
			bool italic = false,
			float lineSpacing = 0.0f) {
			FontSpec spec = context.fonts ? context.fonts->DefaultFont.Get() : FontSpec{};
			if (fontFamily != nullptr && fontFamily[0] != L'\0') {
				spec.families = { fontFamily };
			}
			if (spec.families.empty()) {
				spec.families = { context.theme.fontFamily };
			}
			spec.size = fontSize;
			spec.weight = weight;
			spec.style = italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
			return CreateWidgetTextFormat(context, spec, paragraphAlignment, textAlignment, wrapping, lineSpacing);
		}

		inline float ResolveFontSize(const WidgetContext& context, float requested) {
			return requested > 0.0f ? requested : context.theme.bodyFontSize;
		}

		// R16：facade 的字体优先级：
		//   DefaultFont < Options.font（整体替换）< Options.fontFamily（只换 families[0]）
		//   < Options.fontSize < bold/italic。
		inline FontSpec MakeWidgetFontSpec(const WidgetContext& context, const FontSpec& requested,
			float fontSize, bool bold, bool italic, const std::wstring& family) {
			FontSpec spec = context.fonts ? context.fonts->DefaultFont.Get() : FontSpec{};
			if (!requested.families.empty()) {
				spec = requested;
			}
			if (!family.empty()) {
				spec.families = { family };
			}
			if (spec.families.empty()) {
				spec.families = { context.theme.fontFamily };
			}
			if (fontSize > 0.0f) {
				spec.size = fontSize;
			}
			if (!(spec.size > 0.0f)) {
				spec.size = context.theme.bodyFontSize > 0.0f ? context.theme.bodyFontSize : 13.0f;
			}
			if (bold) {
				spec.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
			}
			if (italic) {
				spec.style = DWRITE_FONT_STYLE_ITALIC;
			}
			return spec;
		}

	} // namespace detail

	// 控件在父容器（Column / ScrollView）里的水平落点（R29 属性 `align`）。
	//   Stretch：默认——有 preferredWidth 就按它、左对齐；没有就撑满可用宽度。
	//   Left / Center / Right：按控件自身宽度（preferredWidth，缺省=可用宽度）摆放。
	// 迁移自 v1 VerticalStackLayout 的 LayoutHorizontalAlign；只在父布局里生效。
	// （定义在 core/align.hpp：布局策略与 Flow/Grid 也要用，见那里的 NormalizeAlign。）

	// 一等尺寸（R62 / docs/FACADE_SIZE.md）：见 fusion/ui/core/align.hpp 的取值域说明。
	// 浮点隐式构造让 `Add<Button>({ .width = 200 })` 直接可写；枚举值写 `ui::Size::Inherit`。

	// 所有 facade 的基类：Container::Add<T> 用它统一取底层组件与默认高度。
	//
	// 能力分层（docs/LAYOUT_V7.md §2，契约 §2.1）：
	//   WidgetFacade    = Node 层：rect / anchors / parent / 尺寸；**没有** Add
	//   ComponentFacade = Component 层：+ Add<T> + 内嵌布局容器（Panel/Button/TextInput/...）
	//   LeafFacade      = Leaf 层：编译期没有 Add（TextBlock/Label/Icon/Tag/...）
	// `WidgetFacade` 故意不提供 Add：Leaf 的"不能容纳子节点"因此是**类型层面**的，
	// 不是运行期检查，也不是文档约定。
	class WidgetFacade : public DragTarget {
	public:
		WidgetFacade() {
			anchors.Attach(this);
		}

		virtual ~WidgetFacade() {
			// api/3：facade 销毁前停掉隐式过渡（避免动画继续写已释放的 facade setter）。
			if (transitions_) {
				transitions_->CancelAll();
			}
		}

		// ---- Node 层：锚点（契约 §2.6 / §3.4）----
		// 用户直接写 `node.anchors.left = other.anchors.left + 8.0f`。
		// 绑定只在赋值（注册阶段）与解绑时改；求解器按绑定建边、拓扑排序。
		ui::anchors::Set anchors;

		// 父节点（`ui::anchors::parent` 的解析目标）。由 Add 建立父子关系时写入。
		void SetParentNodes(WidgetFacade* facade, Container* container) {
			parentFacade_ = facade;
			parentContainer_ = container;
		}

		[[nodiscard]] WidgetFacade* ParentFacade() const {
			return parentFacade_;
		}

		[[nodiscard]] Container* ParentContainer() const {
			return parentContainer_;
		}

		[[nodiscard]] bool HasAnyAnchor() const {
			return anchors.Any();
		}

		// ---- Grid 占位（契约 §2.4）----
		// 1-based、左闭右开：`gridColumn = 1` 占一格，`= {1,3}` 跨两格；不写 = 自动排布。
		// 只在 Grid 父容器里生效；其它容器忽略。
		ui::GridSpan gridColumn{};
		ui::GridSpan gridRow{};

		// 目标销毁时清掉指向它的绑定（契约 §3.6：无悬空、无残留边）。
		void ClearAnchorTargets(const void* node) {
			anchors.ClearTarget(node);
		}

		// 父布局把 bounds 写进本节点后调用：有内嵌容器的 facade 在这里递归排子节点
		// （"先定框、再排内"）。默认 no-op。
		virtual void ArrangeInner(const D2D1_RECT_F& bounds) {
			(void)bounds;
		}

		// Leaf 能力声明：只有 ComponentFacade 覆盖成 true。
		[[nodiscard]] virtual bool AcceptsChildren() const {
			return false;
		}

		// 文本度量（baseline 锚线用）：< 0 = 没有文本度量（对端退化为 bottom）。
		[[nodiscard]] virtual float BaselineOffset() const {
			return -1.0f;
		}

		// 把底层 UIComponent 交给 UiHost。调用后 facade 仍保留 raw 指针用于属性转发，
		// 但不再拥有对象——组件随宿主销毁。
		virtual std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() = 0;

		// 布局 pass（帧首 commit 之后、Arrange 之前）实时读取，所以 Add 之后再改
		// preferredHeight，下一帧布局就会跟着变；setter 会 RequestRedraw。
		//
		// 8b SizeHint：没有显式设过高度时由**内容**算（TextBlock 按排版行数、
		// TextInput 多行按内容、ImageFrame 按图片比例）；显式值永远优先（旧 API 不变）。
		// 容器调用带 width 的重载，让"按宽度换行"的内容拿到真实可用宽度。
		[[nodiscard]] float PreferredHeight() const {
			return PreferredHeight(0.0f);
		}

		[[nodiscard]] float PreferredHeight(float availableWidth) const {
			if (preferredHeightValue_ > 0.0f) {
				return preferredHeightValue_;
			}
			const float hint = ContentHeight(availableWidth);
			if (hint > 0.0f) {
				return hint;
			}
			return defaultHeightValue_;
		}

		// 内容驱动高度（SizeHint 的扩展点）：返回 0 = 该控件没有内容高度，
		// 回退到构造时登记的默认高度。availableWidth <= 0 表示"未知宽度"。
		[[nodiscard]] virtual float ContentHeight(float availableWidth) const {
			(void)availableWidth;
			return 0.0f;
		}

		// 8b：内容实际宽度（文本排版后的宽度）。0 = 不提供。
		// 只在父容器**没有**显式 preferredWidth 且不参与 stretch 时作为落点宽度；
		// 显式 preferredWidth 永远优先（旧布局不变）。
		[[nodiscard]] virtual float ContentWidth(float availableWidth) const {
			(void)availableWidth;
			return 0.0f;
		}

		// 内容实际尺寸（8b 的对外测量口径）：{宽,高}，单位 DIP。
		[[nodiscard]] D2D1_SIZE_F ContentSize(float availableWidth) const {
			if (const auto* component = Component()) {
				const D2D1_SIZE_F hint = component->ContentSize(availableWidth);
				if (hint.width > 0.0f || hint.height > 0.0f) {
					return hint;
				}
			}
			return D2D1::SizeF(ContentWidth(availableWidth), ContentHeight(availableWidth));
		}

		// 是否显式设过 preferredHeight（0 = 没设过，走内容/默认值）。
		[[nodiscard]] bool HasExplicitHeight() const {
			return preferredHeightValue_ > 0.0f;
		}

		// SizeHint 落点：用户直接写属性（R29），不是 SetXxx()。
		Property<float&> preferredHeight = Property<float&>(
			[this] { return preferredHeightValue_; },
			[this](float value) {
				preferredHeightValue_ = value > 0.0f ? value : 0.0f;
				RequestLayoutAfterPropertyChange();
			});

		// ---- 容器布局度量（5c）：父布局只读这些值，不关心控件类型 ----
		// preferredWidth：0 = 不指定（Row 里通常配合 stretch 用）。
		[[nodiscard]] float PreferredWidth() const {
			return preferredWidthValue_;
		}

		// stretch > 0：参与父容器"剩余空间"的按权重分配；Column 里分高度，Row 里分宽度。
		[[nodiscard]] float Stretch() const {
			return stretchValue_;
		}

		[[nodiscard]] float MinWidth() const {
			return minWidthValue_;
		}

		[[nodiscard]] float MaxWidth() const {
			return maxWidthValue_;
		}

		[[nodiscard]] float MinHeight() const {
			return minHeightValue_;
		}

		[[nodiscard]] float MaxHeight() const {
			return maxHeightValue_;
		}

		// 理想尺寸（契约 §2.5）：Unset = 按 Measure；写数字 = grow==0 项的首选尺寸。
		[[nodiscard]] Size IdealWidth() const {
			return idealWidthValue_;
		}

		[[nodiscard]] Size IdealHeight() const {
			return idealHeightValue_;
		}

		Property<float&> preferredWidth = Property<float&>(
			[this] { return preferredWidthValue_; },
			[this](float value) {
				preferredWidthValue_ = value > 0.0f ? value : 0.0f;
				RequestLayoutAfterPropertyChange();
			});

		Property<float&> stretch = Property<float&>(
			[this] { return stretchValue_; },
			[this](float value) {
				stretchValue_ = value > 0.0f ? value : 0.0f;
				RequestLayoutAfterPropertyChange();
			});

		Property<float&> minWidth = Property<float&>(
			[this] { return minWidthValue_; },
			[this](float value) {
				minWidthValue_ = value > 0.0f ? value : 0.0f;
				RequestLayoutAfterPropertyChange();
			});

		Property<float&> maxWidth = Property<float&>(
			[this] { return maxWidthValue_; },
			[this](float value) {
				maxWidthValue_ = value > 0.0f ? value : 0.0f;
				RequestLayoutAfterPropertyChange();
			});

		Property<float&> minHeight = Property<float&>(
			[this] { return minHeightValue_; },
			[this](float value) {
				minHeightValue_ = value > 0.0f ? value : 0.0f;
				RequestLayoutAfterPropertyChange();
			});

		Property<float&> maxHeight = Property<float&>(
			[this] { return maxHeightValue_; },
			[this](float value) {
				maxHeightValue_ = value > 0.0f ? value : 0.0f;
				RequestLayoutAfterPropertyChange();
			});

		Property<Size&> idealWidth = Property<Size&>(
			[this] { return idealWidthValue_; },
			[this](const Size& value) {
				idealWidthValue_ = value;
				RequestLayoutAfterPropertyChange();
			});

		Property<Size&> idealHeight = Property<Size&>(
			[this] { return idealHeightValue_; },
			[this](const Size& value) {
				idealHeightValue_ = value;
				RequestLayoutAfterPropertyChange();
			});

		// ---- R62：一等尺寸 width / height（docs/FACADE_SIZE.md 尺寸语义表）----
		// 解析优先级：数字（固定）> min/max 夹紧 > Inherit/Auto > preferred*/内容 SizeHint > 默认。
		// 写属性走 R4 无锁路径（这里只存值 + 请求重排，与 preferred* 同一条链路）。
		Property<Size&> width = Property<Size&>(
			[this] { return widthSpec_; },
			[this](const Size& value) {
				widthSpec_ = value;
				RequestLayoutAfterPropertyChange();
			});

		Property<Size&> height = Property<Size&>(
			[this] { return heightSpec_; },
			[this](const Size& value) {
				heightSpec_ = value;
				RequestLayoutAfterPropertyChange();
			});

		[[nodiscard]] Size WidthSpec() const {
			return widthSpec_;
		}

		[[nodiscard]] Size HeightSpec() const {
			return heightSpec_;
		}

		// 布局读取口：显式固定宽/高（已按 min/max 夹紧）；0 = 没有固定值。
		[[nodiscard]] float FixedWidthOrZero() const {
			return widthSpec_.IsFixed() ? ClampWidth(widthSpec_.value) : 0.0f;
		}

		[[nodiscard]] float FixedHeightOrZero() const {
			return heightSpec_.IsFixed() ? ClampHeight(heightSpec_.value) : 0.0f;
		}

		// min/max 夹紧（CSS 口径：先 max 后 min，min 赢）。
		[[nodiscard]] float ClampWidth(float value) const {
			float result = value;
			if (maxWidthValue_ > 0.0f) {
				result = (std::min)(result, maxWidthValue_);
			}
			if (minWidthValue_ > 0.0f) {
				result = (std::max)(result, minWidthValue_);
			}
			return result;
		}

		[[nodiscard]] float ClampHeight(float value) const {
			float result = value;
			if (maxHeightValue_ > 0.0f) {
				result = (std::min)(result, maxHeightValue_);
			}
			if (minHeightValue_ > 0.0f) {
				result = (std::max)(result, minHeightValue_);
			}
			return result;
		}

		// 5f-2c：是否放到 Floating lane（不参与卡片裁剪）。标题/菜单这类 caption 带
		// 控件必须置 true，否则会被卡片的 y>=caption 裁剪掉。
		bool floatingLane = false;
		// R36：弹层控件（菜单）进 Popup lane，z 高于诊断浮层（1000）。
		bool popupLane = false;

		// R31：控件所属 Layer（0 = 窗口主层）。运行期可写，帧边界由宿主生效。
		[[nodiscard]] int LayerIndex() const {
			return layerValue_;
		}

		// 宿主内部：建立场景时写入（不触发一次多余的 requestRedraw）。
		void SetLayerIndex(int layer) {
			layerValue_ = layer;
		}

		Property<int&> layer = Property<int&>(
			[this] { return layerValue_; },
			[this](int value) {
				layerValue_ = value;
				if (requestRedraw_) {
					requestRedraw_();
				}
			});

		// 9c3：facade 级动画入口——owner 就是底层组件，组件析构时 DetachOwner 自动清掉，
// 避免 setter 捕获 facade 之后悬垂（P0-2 闭环）。
		// 显式动画优先：先把该属性的隐式过渡停掉（值冻结），并暂停隐式接管；
		// OnFinish（Completed/Cancelled/Replaced）后恢复隐式过渡。
		template <typename T>
			requires (std::same_as<T, float> || std::same_as<T, int>)
		Animation animate(Property<T&>& target, std::initializer_list<KeyframeOf<T>> keyframes, Timing timing = {}) {
			if (transitions_) {
				transitions_->SuppressFor(&target);
			}
			Animation animation = ui::animate_for(static_cast<void*>(component_), target, keyframes, timing);
			if (transitions_) {
				animation.OnFinish([this, address = static_cast<const void*>(&target)](const AnimationFinish&) {
					if (transitions_) {
						transitions_->ResumeFor(address);
					}
				});
			}
			return animation;
		}

		// ---- api/3：隐式过渡（transition）----
		// widget.transition(TransitionSpec{ .opacity = TransitionTiming{...} })：给指定属性装隐式过渡；
		// 之后外部写 `widget.opacity = 0.5f` 就从当前值动画到 0.5（首次写按初值直落）。
		// 返回句柄：Active() 可查这次绑定到的通道是否还有隐式过渡在跑。
		Transition transition(const TransitionSpec& spec) {
			auto group = std::make_shared<detail::TransitionGroup>();
			detail::TransitionManager& manager = EnsureTransitions();
			void* owner = static_cast<void*>(component_);
			if (spec.opacity) {
				manager.Bind(opacity, *spec.opacity, owner, *group);
			}
			if (spec.x) {
				manager.Bind(x, *spec.x, owner, *group);
			}
			if (spec.y) {
				manager.Bind(y, *spec.y, owner, *group);
			}
			if (spec.width) {
				manager.Bind(preferredWidth, *spec.width, owner, *group);
			}
			if (spec.height) {
				manager.Bind(preferredHeight, *spec.height, owner, *group);
			}
			if (spec.translateX) {
				manager.Bind(translateX, *spec.translateX, owner, *group);
			}
			if (spec.translateY) {
				manager.Bind(translateY, *spec.translateY, owner, *group);
			}
			if (spec.scale) {
				manager.Bind(scale, *spec.scale, owner, *group);
			}
			if (spec.rotate) {
				manager.Bind(rotate, *spec.rotate, owner, *group);
			}
			// background/foreground：facade 没有统一颜色通道；用下面的泛型重载绑定具体颜色属性。
			return Transition(std::move(group));
		}

		// 通用：任意 facade Property（float 布局/视觉通道，D2D1_COLOR_F 颜色，D2D1_RECT_F 等）。
		template <typename T>
		Transition transition(Property<T&>& target, TransitionTiming timing) {
			auto group = std::make_shared<detail::TransitionGroup>();
			EnsureTransitions().Bind(target, timing, static_cast<void*>(component_), *group);
			return Transition(std::move(group));
		}

		// 只清 spec（不动正在跑的动画：让已开始的过渡自然跑完）。
		void clearTransition() {
			if (transitions_) {
				transitions_->ClearSpecs();
			}
		}

		// 停掉全部隐式过渡，值冻结在当前提交值（连续帧同值）。
		void transitionCancel() {
			if (transitions_) {
				transitions_->CancelAll();
			}
		}

		// ---- 9c：视觉通道（动画直接写这些 Property；帧首提交后由渲染路径施加）----
		// 只要不是恒等状态，该控件就不进静态段（逐帧直绘 + PushLayer/变换）。
		Property<float&> opacity = Property<float&>(
			[this] { return component_ ? component_->Visual().opacity : 1.0f; },
			[this](float value) {
				if (component_) {
					component_->SetVisualOpacity(value);
					component_->MarkDirty();
				}
			});

		Property<float&> translateX = Property<float&>(
			[this] { return component_ ? component_->Visual().translateX : 0.0f; },
			[this](float value) {
				if (component_) {
					component_->SetVisualTranslate(value, component_->Visual().translateY);
					component_->MarkDirty();
				}
			});

		Property<float&> translateY = Property<float&>(
			[this] { return component_ ? component_->Visual().translateY : 0.0f; },
			[this](float value) {
				if (component_) {
					component_->SetVisualTranslate(component_->Visual().translateX, value);
					component_->MarkDirty();
				}
			});

		Property<float&> scale = Property<float&>(
			[this] { return component_ ? component_->Visual().scale : 1.0f; },
			[this](float value) {
				if (component_) {
					component_->SetVisualScale(value);
					component_->MarkDirty();
				}
			});

		Property<float&> rotate = Property<float&>(
			[this] { return component_ ? component_->Visual().rotate : 0.0f; },
			[this](float value) {
				if (component_) {
					component_->SetVisualRotate(value);
					component_->MarkDirty();
				}
			});

		// Overlay 的绝对定位：显式写 bounds 后，Overlay 布局不再把它拉伸填满。
		// 其余布局忽略这个值（仍按流式排版）。
		[[nodiscard]] bool HasExplicitBounds() const {
			return explicitBounds_;
		}

		[[nodiscard]] D2D1_RECT_F ExplicitBounds() const {
			return explicitBoundsValue_;
		}

		Property<D2D1_RECT_F&> bounds = Property<D2D1_RECT_F&>(
			[this] { return explicitBoundsValue_; },
			[this](const D2D1_RECT_F& value) {
				explicitBoundsValue_ = value;
				explicitBounds_ = true;
				RequestLayoutAfterPropertyChange();
			});

		// 9f/10：绝对定位通道（docs/ANIMATION_API.md §4.3 的 x/y 属性）。
		// 对**非 layout-managed** 控件（floating lane / Layer 里手工定位的控件）写 x/y
		// 会同步 bounds；被父布局 Arrange 的控件仍由布局覆盖（不静默：控件会标脏）。
		// 只请求重绘、不请求重排——纯位移不该触发整树布局。
		Property<float&> x = Property<float&>(
			[this] { return component_ ? static_cast<float>(component_->x) : 0.0f; },
			[this](float value) {
				if (component_) {
					component_->x = value;
					if (requestRedraw_) {
						requestRedraw_();
					}
				}
			});

		Property<float&> y = Property<float&>(
			[this] { return component_ ? static_cast<float>(component_->y) : 0.0f; },
			[this](float value) {
				if (component_) {
					component_->y = value;
					if (requestRedraw_) {
						requestRedraw_();
					}
				}
			});

		// 水平对齐（见文件头的 ui::Align）；父布局在 Arrange 时读它。
		Property<Align&> align = Property<Align&>(
			[this] { return alignValue_; },
			[this](Align value) {
				// Start/End 是 Left/Right 的同义写法（core/align.hpp），这里归一化，
				// 下游布局 switch 只处理 Stretch/Left/Center/Right。
				alignValue_ = NormalizeAlign(value);
				RequestLayoutAfterPropertyChange();
			});

		// 宿主销毁后由 ShadowHost 回调：切断 raw 指针，避免外部线程仍在写属性时 UAF。
		// 8a：控件销毁时若拖拽还活着，补一次 OnDragEnd{cancelled=true, captureLost=true}
		// （docs/EVENTS.md §2.5）。
		virtual void OnHostDestroyed() {
			if (transitions_) {
				transitions_->CancelAll();
			}
			if (dragActive_) {
				dragActive_ = false;
				DragEvent event;
				event.cancelled = true;
				event.captureLost = true;
				dragEnd_.Emit(event);
			}
			if (component_ != nullptr) {
				component_->SetDragTarget(nullptr);
				component_->SetPointerCaptured(false);
			}
			component_ = nullptr;
		}

		// 场景线程帧首：把 WidgetCell inbox 提交进控件 Property（第 4 步）。
		// 默认 no-op；有 cell 的 facade 覆盖它。
		virtual void CommitFrame() {
		}

		// 焦点事件（5b）：ShadowHost 在帧首比较 FocusedComponent 的变化后派发。
		// OnFocus/OnBlur 不冒泡（与 docs/EVENTS.md 一致）。
		Connection OnFocus(std::function<void()> callback) {
			return focusChanged_.Connect([callback = std::move(callback)](bool focused) {
				if (focused && callback) {
					callback();
				}
			});
		}

		Connection OnBlur(std::function<void()> callback) {
			return focusChanged_.Connect([callback = std::move(callback)](bool focused) {
				if (!focused && callback) {
					callback();
				}
			});
		}

		void NotifyFocus(bool focused) {
			focusChanged_.Emit(focused);
		}

		// ---- 8a：拖拽事件（docs/EVENTS.md §2.5）----
		// 订阅任意一个 drag 回调后，本控件就成为可拖拽目标（WantsDrag()=true）。
		// 按下后位移超过 dragThreshold（DIP）才触发 OnDragStart；返回 false 取消本次拖拽。
		// 回调在输入线程同步执行，不持任何锁（R27）。
		Connection OnDragStart(std::function<bool(const DragEvent&)> callback) {
			return dragStart_.Connect([callback = std::move(callback)](const DragEvent& event, bool& accepted) {
				if (callback && !callback(event)) {
					accepted = false;
				}
			});
		}

		Connection OnDrag(std::function<bool(const DragEvent&)> callback) {
			return drag_.Connect([callback = std::move(callback)](const DragEvent& event, bool&) {
				if (callback) {
					callback(event);
				}
			});
		}

		Connection OnDragEnd(std::function<void(const DragEvent&)> callback) {
			return dragEnd_.Connect(std::move(callback));
		}

		// 动作（R29 的边界：触发行为，保留括号）。捕获/释放当前指针；
		// 宿主在同一次输入派发结束时消费请求，之后的 move/up 优先发给捕获者。
		void CapturePointer() {
			if (component_ != nullptr) {
				component_->CapturePointer(component_->ActivePointerId());
			}
		}

		// 显式指针 id 版本（8a 多指针）：触摸/笔/右键各自独立捕获。
		void CapturePointer(int pointerId) {
			if (component_ != nullptr) {
				component_->CapturePointer(pointerId);
			}
		}

		void ReleasePointer() {
			if (component_ != nullptr) {
				component_->ReleasePointer(component_->ActivePointerId());
			}
		}

		void ReleasePointer(int pointerId) {
			if (component_ != nullptr) {
				component_->ReleasePointer(pointerId);
			}
		}

		// 只读状态（与 ListBox.selected 同型）：当前是否持有指针捕获。
		Property<bool&> pointerCaptured = Property<bool&>([this] {
			return component_ != nullptr && component_->IsPointerCaptured();
		});

		// 拖拽阈值（DIP，默认 4）。原子读/写：任意线程可写，输入线程无锁读（R27）。
		Property<float&> dragThreshold = Property<float&>(
			[this] { return dragThresholdValue_.load(std::memory_order_acquire); },
			[this](float value) {
				dragThresholdValue_.store(value > 0.0f ? value : 0.0f, std::memory_order_release);
			});

		// ---- DragTarget（组件层转发到这里）----
		[[nodiscard]] bool WantsDrag() const override {
			return dragStart_.SlotCount() > 0 || drag_.SlotCount() > 0 || dragEnd_.SlotCount() > 0;
		}

		[[nodiscard]] float DragThreshold() const override {
			return dragThresholdValue_.load(std::memory_order_acquire);
		}

		bool DragStart(const DragEvent& event) override {
			bool accepted = true;
			dragStart_.Emit(event, accepted);
			dragActive_ = accepted;
			return accepted;
		}

		bool DragMove(const DragEvent& event) override {
			bool handled = true;
			drag_.Emit(event, handled);
			return handled;
		}

		void DragEnd(const DragEvent& event) override {
			dragActive_ = false;
			dragEnd_.Emit(event);
		}

		[[nodiscard]] fusion::ui::UIComponent* Component() const {
			return component_;
		}

	protected:
		// 子类构造时调用：写入默认高度并接上 requestRedraw（属性 setter 用）。
		// 8b：默认高度只是"内容高度算不出来时"的兜底；preferredHeight 属性只存
		// 用户显式写下的值（0 = 未指定），这样"不设高度由内容算"才成立。
		void InitPreferredHeight(const detail::WidgetContext& context, float value) {
			defaultHeightValue_ = value > 0.0f ? value : 0.0f;
			requestRedraw_ = context.requestRedraw;
			requestLayout_ = context.requestLayout;
			app_ = context.app;
		}

		// 布局输入变了：优先请求重排（App::RequestLayout 内部也会叫醒渲染线程）。
		void RequestLayoutAfterPropertyChange() const {
			if (requestLayout_) {
				requestLayout_();
			}
			else if (requestRedraw_) {
				requestRedraw_();
			}
		}

		// 只重绘、不重排：固定尺寸控件的纯视觉内容变化（如时钟数字）。
		void RequestRedrawOnly() const {
			if (requestRedraw_) {
				requestRedraw_();
			}
		}

		template <typename T>
		[[nodiscard]] T* Raw() const {
			return static_cast<T*>(component_);
		}

		// api/3：隐式过渡管理器（惰性分配：没配 transition 的 facade 不付出任何成本）。
		detail::TransitionManager& EnsureTransitions() {
			if (!transitions_) {
				transitions_ = std::make_unique<detail::TransitionManager>();
			}
			return *transitions_;
		}

		fusion::ui::UIComponent* component_ = nullptr;

		// 拥有本控件的 App。ComponentFacade::Add 用它分配内嵌容器
		// （Add 的模板体在使用方 TU 实例化，派生类不能读基类私有成员）。
		[[nodiscard]] App* OwnerApp() const {
			return app_;
		}

	private:
		// 8b：用户显式值（0 = 未指定）与构造时登记的兜底高度分开存。
		float preferredHeightValue_ = 0.0f;
		float defaultHeightValue_ = 0.0f;
		float preferredWidthValue_ = 0.0f;
		float stretchValue_ = 0.0f;
		float minWidthValue_ = 0.0f;
		float maxWidthValue_ = 0.0f;
		float minHeightValue_ = 0.0f;
		float maxHeightValue_ = 0.0f;
		Size idealWidthValue_{};
		Size idealHeightValue_{};
		// R62：宽度/高度的一等取值（Unset = 走 preferred*/内容/默认）。
		Size widthSpec_{};
		Size heightSpec_{};
		// 拥有本控件的 App（ComponentFacade::Add 分配内嵌容器用）。
		App* app_ = nullptr;
		// 父节点（Add 建立父子关系时写入；`anchors::parent` 与 Layout Protocol 都要）。
		WidgetFacade* parentFacade_ = nullptr;
		Container* parentContainer_ = nullptr;
		int layerValue_ = 0;
		D2D1_RECT_F explicitBoundsValue_{};
		bool explicitBounds_ = false;
		Align alignValue_ = Align::Stretch;
		std::function<void()> requestRedraw_;
		std::function<void()> requestLayout_;
		Signal<bool> focusChanged_;
		// 8a：拖拽订阅与每指针状态。
		Signal<const DragEvent&, bool&> dragStart_;
		Signal<const DragEvent&, bool&> drag_;
		Signal<const DragEvent&> dragEnd_;
		std::atomic<float> dragThresholdValue_{ 4.0f };
		bool dragActive_ = false;
		// api/3：隐式过渡通道（按属性地址管理；没有配置时为空）。
		std::unique_ptr<detail::TransitionManager> transitions_;
	};

	// ------------------------------------------------------------------
	// 能力分层：Component 层 / Leaf 层（docs/LAYOUT_V7.md §2）
	// ------------------------------------------------------------------

	// Component 层：能容纳子节点。`Add<T>` 只在这里，所以 Leaf 的"不能 Add"
	// 是**类型层面**保证的（契约 §5：不许靠运行期检查）。
	//
	// 内嵌容器由 App 持有（`containers_`），facade 只留裸指针：`Add` 是建立父子关系的
	// 唯一入口；容器类型固定为 `ContainerKind::Free`（自由定位 —— 子节点靠 anchors 摆，
	// 既没 anchors 也没显式 bounds 的子节点会被 Debug warning 提示，不静默）。
	class ComponentFacade : public WidgetFacade {
	public:
		// 返回具体类型引用（契约 §2.1：`auto& btn = panel.Add<ui::Button>(...)`）。
		template <typename T>
		T& Add(typename T::Options options = {});

		[[nodiscard]] Container* InnerContainer() const {
			return inner_;
		}

		// App 在第一次 Add 时分配内嵌容器后写回。
		void AttachInnerContainer(Container* container) {
			inner_ = container;
		}

		// 父布局写完 bounds 后递归排自己的子节点（定义在 app.hpp）。
		void ArrangeInner(const D2D1_RECT_F& bounds) override;

		[[nodiscard]] bool AcceptsChildren() const override {
			return true;
		}

		// 内嵌容器的 padding/gap（Panel 等可在 Options 里指定，第一次 Add 时生效）。
		void SetInnerSpacing(float padding, float gap) {
			innerPadding_ = padding;
			innerGap_ = gap;
		}

		[[nodiscard]] float InnerPadding() const {
			return innerPadding_;
		}

		[[nodiscard]] float InnerGap() const {
			return innerGap_;
		}

		// 内容高度 = 内嵌容器的自然高度（有流式子节点时才 > 0；锚定子节点不贡献）。
		[[nodiscard]] float ContentHeight(float availableWidth) const override;

	protected:
		Container* inner_ = nullptr;
		float innerPadding_ = 0.0f;
		float innerGap_ = 0.0f;
	};

	// Leaf 层：纯终端组件（文本/图标/徽标…）。编译期没有 Add。
	class LeafFacade : public WidgetFacade {};


	// ------------------------------------------------------------------
	// TextBlock
	// ------------------------------------------------------------------
	class TextBlock final : public LeafFacade {
	public:
		struct Options {
			std::wstring text;
			float fontSize = 0.0f;  // 0 = 主题 bodyFontSize
			bool bold = false;
			// 5f-2d（R35）：标题要用 caption 字体，不能硬编码字体名。
			std::wstring fontFamily;
			// R16：完整字体 spec（families/weight/style/stretch/size）。非空 families 时
			// 整体优先于 DefaultFont；fontFamily/fontSize/bold 仍可再覆盖。
			FontSpec font{};
			bool italic = false;
			// 垂直对齐（Top/Center/Bottom）与行距（0 = DWrite 默认）。
			DWRITE_PARAGRAPH_ALIGNMENT verticalAlign = DWRITE_PARAGRAPH_ALIGNMENT_NEAR;
			float lineSpacing = 0.0f;
			// 局部样式（与 detail::TextBlock::styledRanges 同形）：M1 视觉基线里
			// 副标题的 "Radix / shadcn inspired" 加粗、"tokens" 斜体+下划线靠它。
			std::vector<fusion::ui::StyledTextRange> styledRanges;
			// 6a-6b: wrap mode. Default WRAP (unchanged for demo/hello); gallery needs NO_WRAP.
			DWRITE_WORD_WRAPPING wrap = DWRITE_WORD_WRAPPING_WRAP;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		TextBlock(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  textFormat_([&context, this] {
				  const FontSpec spec = detail::MakeWidgetFontSpec(context, options_.font,
					  options_.fontSize, options_.bold, options_.italic, options_.fontFamily);
				  return detail::CreateWidgetTextFormat(context, spec, options_.verticalAlign,
					  DWRITE_TEXT_ALIGNMENT_LEADING, options_.wrap, options_.lineSpacing);
			  }()),
			  widget_(std::make_unique<fusion::ui::detail::TextBlock>(
				  options_.text,
				  context.dwriteFactory,
				  textFormat_,
				  context.tokens.foreground,
				  false,
				  context.fonts)),
			  text([this]() { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
				  [this, requestRedraw = context.requestRedraw](const std::wstring& value) {
					  textCell_.Store(value);
					  if (requestRedraw) {
						  requestRedraw();
					  }
				  }),
			  accentColor(
				  [this]() {
					  const auto* widget = Raw();
					  return widget ? widget->textStyle->color : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f);
				  },
				  [this, requestRedraw = context.requestRedraw](const D2D1_COLOR_F& value) {
					  accentCell_.Store(value);
					  if (requestRedraw) {
						  requestRedraw();
					  }
				  }),
			  // R16.5：textBlock.font = ui::FontSpec{ .families={"Microsoft YaHei"}, .size=16 }；
			  // 写到帧首 commit，和 text/颜色同一语义。
			  font([this]() {
					   const auto* widget = Raw();
					   return widget ? widget->font.Get() : FontSpec{};
				   },
				   [this, requestRedraw = context.requestRedraw](const FontSpec& value) {
					   fontCell_.Store(value);
					   if (requestRedraw) {
						   requestRedraw();
					   }
				   }),
			  // 现有 fontSize 保留：写 font.size（不改 families/weight）。
			  fontSize([this]() {
						   const auto* widget = Raw();
						   return widget ? widget->font.Get().size : 13.0f;
					   },
					   [this, requestRedraw = context.requestRedraw](float value) {
						   FontSpec spec = Raw() ? Raw()->font.Get() : FontSpec{};
						   spec.size = value;
						   fontCell_.Store(spec);
						   if (requestRedraw) {
							   requestRedraw();
						   }
					   }),
			  textCell_([this](const std::wstring& value) {
				  if (auto* widget = Raw()) {
					  widget->text = value;
					  // 定宽 + NO_WRAP 的单行 TextBlock（如时钟数字、标签）内容变化
					  // 不会改变布局；此时只重绘，避免整行重新排版导致其它控件跟着
					  // 微移（录屏里的“连带”）。多行/自适应宽度仍必须重排。
					  const bool fixedSingleLine =
						  PreferredWidth() > 0.0f && options_.wrap == DWRITE_WORD_WRAPPING_NO_WRAP;
					  if (fixedSingleLine) {
						  RequestRedrawOnly();
					  }
					  else {
						  // 8b：TextBlock 的高度由排版行数决定，内容换了必须重排，
						  // 只重绘会让 bounds 停在旧行数上（多行内容被裁掉）。
						  RequestLayoutAfterPropertyChange();
					  }
				  }
			  }),
			  accentCell_([this](const D2D1_COLOR_F& value) {
				  if (auto* widget = Raw()) {
					  widget->textStyle.Mutate([&value](fusion::ui::TextStyle& style) { style.color = value; });
				  }
			  }),
			  fontCell_([this](const FontSpec& value) {
				  if (auto* widget = Raw()) {
					  widget->font = value;
				  }
			  }) {
			component_ = widget_.get();
			InitPreferredHeight(context, 26.0f);
			// 把构造期解析出的完整 spec（含 features）落到控件属性上。
			widget_->font = detail::MakeWidgetFontSpec(context, options_.font,
				options_.fontSize, options_.bold, options_.italic, options_.fontFamily);
			if (!options_.styledRanges.empty()) {
				widget_->styledRanges = options_.styledRanges;
			}
			// 5f-2d：布局是用 TextStyle 重建的，format 的 paragraph 对齐会被
			// TextStyle.verticalAlign 覆盖；这里把 Options 的 verticalAlign 同步进去。
			const fusion::ui::VerticalAlign vertical = options_.verticalAlign == DWRITE_PARAGRAPH_ALIGNMENT_CENTER
				? fusion::ui::VerticalAlign::Center
				: (options_.verticalAlign == DWRITE_PARAGRAPH_ALIGNMENT_FAR ? fusion::ui::VerticalAlign::Bottom : fusion::ui::VerticalAlign::Top);
			widget_->textStyle.Mutate([vertical](fusion::ui::TextStyle& style) { style.verticalAlign = vertical; });
			// 8c：链接点击回调由组件在命中带 link 的 run 时触发。
			widget_->SetLinkClickedSink([this](const std::wstring& link, std::size_t charOffset) {
				onLinkClicked_.Emit(link, charOffset);
			});
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		// 文本度量：baseline 锚线用（相对 bounds.top）。TextBlock 是文本节点，
		// 所以 `label.anchors.baseline = x.anchors.baseline` 有确定语义。
		[[nodiscard]] float BaselineOffset() const override {
			const float size = options_.fontSize > 0.0f ? options_.fontSize : 13.0f;
			return size * 0.8f;
		}

		void CommitFrame() override {
			textCell_.Commit();
			accentCell_.Commit();
			fontCell_.Commit();
		}

		// R16.4：run 级字体入口（动作，允许括号）。传入后 text 变成 run 文本拼接；
		// 每个 run 的 family/weight/size/color 都落到 layout 区间上。
		void SetRuns(std::vector<fusion::ui::TextRun> runs) {
			if (auto* widget = Raw()) {
				widget->SetRuns(std::move(runs));
				RequestLayoutAfterPropertyChange();
			}
		}

		// ---- 8b：内容驱动高度（没有显式 preferredHeight 时按排版行数）----
		[[nodiscard]] float ContentHeight(float availableWidth) const override {
			const auto* widget = Raw();
			if (widget == nullptr) {
				return 0.0f;
			}
			float width = availableWidth;
			// 显式 preferredWidth 时它就是排版宽度（列里也可能只占一部分）。
			if (PreferredWidth() > 0.0f) {
				width = PreferredWidth();
			}
			if (width <= 0.0f) {
				const D2D1_RECT_F bounds = widget->Bounds();
				width = bounds.right - bounds.left;
			}
			return widget->MeasureContentHeight(width);
		}

		// 8b：内容实际宽度（WRAP 时取排版宽度；NO_WRAP 时取文本宽度，受可用宽度夹取）。
		[[nodiscard]] float ContentWidth(float availableWidth) const override {
			const auto* widget = Raw();
			if (widget == nullptr) {
				return 0.0f;
			}
			float width = availableWidth;
			if (PreferredWidth() > 0.0f) {
				width = PreferredWidth();
			}
			return widget->ContentSize(width).width;
		}

		// ---- 8c：富文本 run 命中（链接点击/选择用）----
		// 坐标是客户端 DIP；runIndex 是 styledRanges 下标（-1 = 不在任何 run 内）。
		[[nodiscard]] TextHitResult HitTestText(D2D1_POINT_2F point) const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->HitTestText(point) : TextHitResult{};
		}

		// 第 runIndex 个 styledRange 的客户端矩形（多行取并集）。
		[[nodiscard]] D2D1_RECT_F RunRect(std::size_t runIndex) const {
			const auto* widget = Raw();
			if (widget == nullptr) {
				return D2D1::RectF();
			}
			const auto& ranges = widget->styledRanges.Get();
			if (runIndex >= ranges.size()) {
				return D2D1::RectF();
			}
			return widget->RunRect(ranges[runIndex].start, ranges[runIndex].length);
		}

		[[nodiscard]] D2D1_RECT_F RunRect(std::size_t start, std::size_t length) const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->RunRect(start, length) : D2D1::RectF();
		}

		// 链接点击：仅在 styledRanges 里带 link 的区间上按下+抬起才触发。
		Connection OnLinkClicked(std::function<void(const std::wstring& link, std::size_t charOffset)> callback) {
			return onLinkClicked_.Connect(std::move(callback));
		}

		Property<std::wstring&> text;
		Property<D2D1_COLOR_F&> accentColor;
		Property<FontSpec&> font;
		Property<float&> fontSize;

	private:
		fusion::ui::detail::TextBlock* Raw() const {
			return static_cast<fusion::ui::detail::TextBlock*>(component_);
		}

		Options options_;
		Microsoft::WRL::ComPtr<IDWriteTextFormat> textFormat_;
		std::unique_ptr<fusion::ui::detail::TextBlock> widget_;
		WidgetCell<std::wstring> textCell_;
		WidgetCell<D2D1_COLOR_F> accentCell_;
		WidgetCell<FontSpec> fontCell_;
		Signal<std::wstring, std::size_t> onLinkClicked_;
	};

	// ------------------------------------------------------------------
	// Button
	// ------------------------------------------------------------------

	// 按钮视觉变体（对齐 shadcn 的 variant）：决定填充 / 描边 / 前景各取哪一组 token。
	//   Primary     深色主按钮（原 `.primary = true`）
	//   Secondary   浅灰底 + 描边（默认；次操作）
	//   Outline     白底 + 描边（"取消"这类，和次要按钮区分开）
	//   Ghost       无底无描边，hover/按下才出现 accent 底（工具栏、行内操作）
	//   Link        无底无描边，文字用 primary 色，hover 出现淡 accent 底
	//   Destructive 红底（删除/破坏性操作）
	// 变体在构造期决定，属于"外观"，不进布局；运行期要换变体就重建控件。
	enum class ButtonVariant {
		Primary,
		Secondary,
		Outline,
		Ghost,
		Link,
		Destructive,
	};

	namespace detail {
		// 变体 → 填充 / 描边 / 前景 / 悬停覆盖底 + 描边宽度。所有颜色都来自主题 tokens，
		// 控件源码不出现 #RRGGBB（R18）。
		//   hoverFill 的 alpha == 0：不叠加覆盖底，交互反馈仍走"原填充透明度调制"；
		//   borderWidth == 0：不画描边（Ghost/Link），焦点改用独立 ring 表示。
		struct ButtonPalette {
			D2D1_COLOR_F fill{};
			D2D1_COLOR_F border{};
			D2D1_COLOR_F text{};
			D2D1_COLOR_F hoverFill{};
			float borderWidth = 1.0f;
			// 文本下划线（Link 变体常驻下划线——hover 才出现的下划线要重建文字排版，
			// 代价和收益不成比例，所以按 shadcn 的静态形态处理）。
			bool underline = false;
		};

		[[nodiscard]] inline ButtonPalette ResolveButtonPalette(const ThemeTokens& tokens, ButtonVariant variant) {
			const D2D1_COLOR_F none = D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f);
			switch (variant) {
			case ButtonVariant::Primary:
				return { tokens.primary, tokens.border, tokens.primaryForeground, none, 1.0f, false };
			case ButtonVariant::Outline:
				// 白底 + 描边；hover 铺一层 accent（shadcn outline 的 hover 行为）。
				return { tokens.background, tokens.border, tokens.foreground, tokens.accent, 1.0f, false };
			case ButtonVariant::Ghost:
				return { none, tokens.border, tokens.foreground, tokens.accent, 0.0f, false };
			case ButtonVariant::Link:
				return { none, tokens.border, tokens.primary, tokens.accent, 0.0f, true };
			case ButtonVariant::Destructive:
				return { tokens.destructive, tokens.border, tokens.destructiveForeground, none, 1.0f, false };
			case ButtonVariant::Secondary:
			default:
				return { tokens.secondary, tokens.border, tokens.foreground, none, 1.0f, false };
			}
		}
	} // namespace detail

	class Button final : public ComponentFacade {
	public:
		struct Options {
			std::wstring text;
			// 兼容旧写法：`.primary = true` 等价于 `.variant = ButtonVariant::Primary`，
			// 且优先级高于 variant（老代码不用改）。
			bool primary = false;
			// 显式变体；不写 = Secondary（浅灰底的次按钮）。
			ButtonVariant variant = ButtonVariant::Secondary;
			float fontSize = 0.0f;  // 0 = 主题 bodyFontSize
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Button(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  variant_(options_.primary ? ButtonVariant::Primary : options_.variant),
			  palette_(detail::ResolveButtonPalette(context.tokens, variant_)),
			  widget_(std::make_unique<fusion::ui::detail::Button>(
				  options_.text,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context,
					  detail::ResolveFontSize(context, options_.fontSize),
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP),
				  // detail::Button 的两个填充槽是「primary 用 / secondary 用」，按最后一个
				  // 参数二选一。变体已经把"该用哪个 token"解析成 palette_，这里两个槽传同
				  // 一个颜色、统一走 primary 槽，避免"次要按钮画成 background（纯白）"那类
				  // 接线错误再次出现。
				  palette_.fill,
				  palette_.fill,
				  palette_.border,
				  palette_.text,
				  [this]() { onClick_.Emit(); },
				  true)),
			  text([this]() { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
				  [this, requestRedraw = context.requestRedraw](const std::wstring& value) {
					  textCell_.Store(value);
					  if (requestRedraw) {
						  requestRedraw();
					  }
				  }),
			  textCell_([this](const std::wstring& value) {
				  if (auto* widget = Raw()) {
					  widget->text = value;
				  }
			  }) {
			component_ = widget_.get();
			// 变体差异里不属于"颜色初值"的两项：描边宽度（Ghost/Link 为 0）与 hover 覆盖底。
			if (palette_.borderWidth != 1.0f) {
				widget_->SetSurfaceStyle(widget_->GetSurfaceStyle().WithEdgeWidth(palette_.borderWidth));
			}
			if (palette_.hoverFill.a > 0.0f) {
				widget_->SetHoverFillColor(palette_.hoverFill);
			}
			if (palette_.underline) {
				widget_->SetTextUnderline(true);
			}
			InitPreferredHeight(context, 44.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		void CommitFrame() override {
			textCell_.Commit();
		}

		Connection OnClick(std::function<void()> callback) {
			return onClick_.Connect(std::move(callback));
		}

		// 8b：按钮内容实际宽度（文本 + padding + 边框）。显式 preferredWidth 优先。
		[[nodiscard]] float ContentWidth(float availableWidth) const override {
			const auto* widget = Raw();
			return widget != nullptr ? widget->ContentSize(availableWidth).width : 0.0f;
		}

		Property<std::wstring&> text;

		// 构造期解析出来的变体（读回/调试用；运行期换变体需重建控件）。
		[[nodiscard]] ButtonVariant Variant() const { return variant_; }

	private:
		fusion::ui::detail::Button* Raw() const {
			return static_cast<fusion::ui::detail::Button*>(component_);
		}

		Options options_;
		ButtonVariant variant_ = ButtonVariant::Secondary;
		detail::ButtonPalette palette_{};
		std::unique_ptr<fusion::ui::detail::Button> widget_;
		Signal<> onClick_;
		WidgetCell<std::wstring> textCell_;
	};

	// ------------------------------------------------------------------
	// TextInput
	// ------------------------------------------------------------------
	class TextInput final : public ComponentFacade {
	public:
		struct Options {
			std::wstring label;
			std::wstring placeholder;
			std::wstring text;
			float fontSize = 0.0f;  // 0 = 主题 bodyFontSize
			// R16：完整字体 spec（families/weight/style/stretch/size）。
			FontSpec font{};
			bool multiline = false;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		TextInput(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::TextInput>(
				  options_.label,
				  options_.placeholder,
				  options_.text,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context,
					  detail::MakeWidgetFontSpec(context, options_.font, options_.fontSize, false, false, std::wstring{}),
					  DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.background,
				  context.tokens.border,
				  context.tokens.foreground,
				  context.tokens.mutedForeground,
				  context.tokens.primary,
				  options_.multiline,
				  [this](const fusion::ui::TextChange& change) { onTextChanged_.Emit(change); })),
			  text([this]() {
					   const auto* widget = Raw();
					   if (!widget) {
						   return std::wstring{};
					   }
					   auto read = widget->LockRead();
					   return std::wstring(read.Text());
				   },
				   [this, requestRedraw = context.requestRedraw](const std::wstring& value) {
					   auto* widget = Raw();
					   if (!widget) {
						   return;
					   }
					   // R23: 文本只有一份，TsfSetState 内部持 textMutex_。
					   widget->TsfSetState(value, value.size(), value.size());
					   if (requestRedraw) {
						   requestRedraw();
					   }
					   // 8b：多行输入的高度由内容决定，文本变了要重排。
					   if (options_.multiline) {
						   RequestLayoutAfterPropertyChange();
					   }
				   }),
			  multiline([this] { return options_.multiline; }),
			  font([this]() {
					   const auto* widget = Raw();
					   return widget ? widget->font.Get() : FontSpec{};
				   },
				   [this, requestRedraw = context.requestRedraw](const FontSpec& value) {
					   fontCell_.Store(value);
					   if (requestRedraw) {
						   requestRedraw();
					   }
				   }),
			  fontSize([this]() {
						   const auto* widget = Raw();
						   return widget ? widget->font.Get().size : 13.0f;
					   },
					   [this, requestRedraw = context.requestRedraw](float value) {
						   FontSpec spec = Raw() ? Raw()->font.Get() : FontSpec{};
						   spec.size = value;
						   fontCell_.Store(spec);
						   if (requestRedraw) {
							   requestRedraw();
						   }
					   }),
			  fontCell_([this](const FontSpec& value) {
				  if (auto* widget = Raw()) {
					  widget->font = value;
				  }
			  }) {
			component_ = widget_.get();
			InitPreferredHeight(context, options_.multiline ? 132.0f : 60.0f);
			widget_->font = detail::MakeWidgetFontSpec(context, options_.font, options_.fontSize, false, false, std::wstring{});
			// 8b：多行输入在任意线程编辑后请求重排（宿主侧原子置位，不阻塞）。
			widget_->SetLayoutChangedSink([this, requestLayout = context.requestLayout] {
				if (options_.multiline && requestLayout) {
					requestLayout();
				}
			});
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		void CommitFrame() override {
			fontCell_.Commit();
		}

		// 8b：多行输入按内容算高度（单行走默认 60，不随内容跳变）。
		[[nodiscard]] float ContentHeight(float availableWidth) const override {
			const auto* widget = Raw();
			return widget != nullptr ? widget->ContentPreferredHeight(availableWidth) : 0.0f;
		}

		// 订阅文本变化（触发线程：TSF 线程；回调在 textMutex_ 之外执行）。
		// 回调参数是**有界**的 TextChange（start/removedLength/insertedLength，插入 ≤64
		// 字符才带回显）；需要全文请自己读 `input.text`（LockRead，一次性读取）。
		Connection OnTextChanged(std::function<void(const TextChange&)> callback) {
			return onTextChanged_.Connect(std::move(callback));
		}

		// 测试用（FUSION_TSF_SELFTEST_LOG）：跑一遍 TSF 合成状态机自检。
		// 这是动作不是状态，保留括号（R29 的边界）。
		void SelftestTsfCompositionState() {
			if (auto* widget = Raw()) {
				widget->SelftestTsfCompositionState();
			}
		}

		Property<std::wstring&> text;
		// 只读：构造时定下的多行标志，驱动布局高度。
		Property<bool&> multiline;
		// R16.5：input.font = FontSpec{...} / input.fontSize = 16。
		Property<FontSpec&> font;
		Property<float&> fontSize;

	private:
		fusion::ui::detail::TextInput* Raw() const {
			return static_cast<fusion::ui::detail::TextInput*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::TextInput> widget_;
		Signal<fusion::ui::TextChange> onTextChanged_;
		WidgetCell<FontSpec> fontCell_;
	};

	// ------------------------------------------------------------------
	// ListBox
	// ------------------------------------------------------------------
	class ListBox final : public ComponentFacade {
	public:
		struct Options {
			std::vector<std::wstring> items;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		ListBox(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ListBox>(
				  options_.items,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context,
					  context.theme.bodyFontSize, DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_LEADING,
					  DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.background,
				  context.tokens.primary,
				  context.tokens.border,
				  context.tokens.foreground,
				  [this](std::wstring_view value) {
					  selected_.assign(value);
					  onSelectionChanged_.Emit(value);
				  })),
			  selected([this] { return selected_; }) {
			component_ = widget_.get();
			InitPreferredHeight(context, 132.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		Connection OnSelectionChanged(std::function<void(std::wstring_view)> callback) {
			return onSelectionChanged_.Connect(std::move(callback));
		}

		// 只读：选中项由用户点击驱动，赋值是 no-op。
		Property<std::wstring&> selected;

	private:
		fusion::ui::detail::ListBox* Raw() const {
			return static_cast<fusion::ui::detail::ListBox*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::ListBox> widget_;
		std::wstring selected_;
		Signal<std::wstring_view> onSelectionChanged_;
	};

	// ------------------------------------------------------------------
	// Checkbox
	// ------------------------------------------------------------------
	class Checkbox final : public LeafFacade {
	public:
		struct Options {
			std::wstring text;
			bool checked = false;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Checkbox(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  checked_(options_.checked),
			  widget_(std::make_unique<fusion::ui::detail::Checkbox>(
				  options_.text,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context,
					  context.theme.bodyFontSize, DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_LEADING,
					  DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.background,
				  context.tokens.primary,
				  context.tokens.foreground,
				  context.tokens.border,
				  options_.checked,
				  [this](bool value) {
					  checked_ = value;
					  onChanged_.Emit(value);
				  })),
			  text([this]() { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
				  [this, requestRedraw = context.requestRedraw](const std::wstring& value) {
					  textCell_.Store(value);
					  if (requestRedraw) {
						  requestRedraw();
					  }
				  }),
			  checked([this] { return checked_; },
				  [this, requestRedraw = context.requestRedraw](bool value) {
					  checked_ = value;
					  if (auto* widget = Raw()) {
						  widget->checked = value;
					  }
					  if (requestRedraw) {
						  requestRedraw();
					  }
				  }),
			  textCell_([this](const std::wstring& value) {
				  if (auto* widget = Raw()) {
					  widget->text = value;
				  }
			  }) {
			component_ = widget_.get();
			InitPreferredHeight(context, 32.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		Connection OnChanged(std::function<void(bool)> callback) {
			return onChanged_.Connect(std::move(callback));
		}

		void CommitFrame() override {
			textCell_.Commit();
		}

		Property<std::wstring&> text;
		Property<bool&> checked;

	private:
		fusion::ui::detail::Checkbox* Raw() const {
			return static_cast<fusion::ui::detail::Checkbox*>(component_);
		}

		Options options_;
		bool checked_ = false;
		std::unique_ptr<fusion::ui::detail::Checkbox> widget_;
		Signal<bool> onChanged_;
		WidgetCell<std::wstring> textCell_;
	};

	// ------------------------------------------------------------------
	// Switch
	// ------------------------------------------------------------------
	class Switch final : public LeafFacade {
	public:
		struct Options {
			std::wstring text;
			bool checked = false;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Switch(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  checked_(options_.checked),
			  widget_(std::make_unique<fusion::ui::detail::Switch>(
				  options_.text,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context,
					  context.theme.bodyFontSize, DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_LEADING,
					  DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.background,
				  context.tokens.primary,
				  context.tokens.foreground,
				  context.tokens.border,
				  options_.checked,
				  [this](bool value) {
					  checked_ = value;
					  onChanged_.Emit(value);
				  })),
			  text([this]() { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
				  [this, requestRedraw = context.requestRedraw](const std::wstring& value) {
					  textCell_.Store(value);
					  if (requestRedraw) {
						  requestRedraw();
					  }
				  }),
			  checked([this] { return checked_; },
				  [this, requestRedraw = context.requestRedraw](bool value) {
					  checked_ = value;
					  if (auto* widget = Raw()) {
						  widget->checked = value;
					  }
					  if (requestRedraw) {
						  requestRedraw();
					  }
				  }),
			  textCell_([this](const std::wstring& value) {
				  if (auto* widget = Raw()) {
					  widget->text = value;
				  }
			  }) {
			component_ = widget_.get();
			InitPreferredHeight(context, 32.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		Connection OnChanged(std::function<void(bool)> callback) {
			return onChanged_.Connect(std::move(callback));
		}

		void CommitFrame() override {
			textCell_.Commit();
		}

		Property<std::wstring&> text;
		Property<bool&> checked;

	private:
		fusion::ui::detail::Switch* Raw() const {
			return static_cast<fusion::ui::detail::Switch*>(component_);
		}

		Options options_;
		bool checked_ = false;
		std::unique_ptr<fusion::ui::detail::Switch> widget_;
		Signal<bool> onChanged_;
		WidgetCell<std::wstring> textCell_;
	};

	// anchors::AnchorNodeRef 的 facade 形态（core/anchors.hpp 只声明，避免循环依赖）。
	// 来源只有 facade / 容器 / 父哨兵三种，所以 `fill = anchors.left` 必然编译失败。
	namespace anchors {
		inline AnchorNodeRef::AnchorNodeRef(ui::WidgetFacade& node) : facade_(&node) {}
	} // namespace anchors

} // namespace ui

// 其余 18 个控件 facade（Avatar/Badge/…/ToggleButton）；include 本文件即可拿到 24 个。
#include "fusion/ui/api/facades.hpp"

#endif  // FUSION_UI_API_WIDGETS_HPP
