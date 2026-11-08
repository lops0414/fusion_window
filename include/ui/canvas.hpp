#pragma once

// ui::Canvas —— 与 Web CanvasRenderingContext2D 一比一对齐的 2D 画布控件。
//
// 用户视角（docs/CANVAS.md）：
//   auto& canvas = form.Add<ui::Canvas>({ .width = 320, .height = 200 });
//   canvas.ctx.fillStyle = ui::css::hex(0x2D6CDF);
//   canvas.ctx.fillRect(0, 0, 320, 120);
//
// 规则：
//   · ctx 的样式是**属性**（R29）：canvas.ctx.fillStyle = ... 没有 setFillStyle；
//   · ctx 的方法是**动作**（画图 = 触发行为），名字/参数顺序照抄 Web；
//   · 任意线程都能调 ctx 的绘制方法（R27）：绘制调用只把命令推进无锁 MPSC 环，
//     真正的 D2D 绘制在渲染线程；样式属性用 std::atomic（≤8 字节）或 seqlock
//     双槽（>8 字节 / 非平凡），没有互斥量，也没有 atomic<shared_ptr>。
//   · 绘制/属性变化会自动 MarkContentChanged()；用户也可以用 canvas.MarkDirty()
//     显式标脏（动作，保留括号）。
//
// Composited 模式把命令录进宿主层的静态命令列表；内容不变时整段重放，不重录。
// Swapchain 模式在 layers.hpp / canvas_layer.hpp 里实现（见 docs/LAYERS.md）。

#include "ui/widgets.hpp"

#include <d2d1_1.h>
#include <dwrite.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ui {

	enum class CanvasMode {
		Composited,  // 画进宿主层的命令列表（默认）
		Swapchain,   // 自己的 flip swapchain + DComp visual = 一个 Layer
	};

	// CSS 风格颜色：hex(0xRRGGBB[, a]) / rgba(r,g,b,a)，参数顺序照 Web CSS。
	// 返回 D2D1_COLOR_F（非预乘，alpha 0..1）；画进命令时再乘 globalAlpha。
	namespace css {
		inline D2D1_COLOR_F hex(uint32_t rgb, float alpha = 1.0f) {
			return D2D1::ColorF(
				static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
				static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
				static_cast<float>(rgb & 0xFF) / 255.0f,
				alpha);
		}

		inline D2D1_COLOR_F rgba(int r, int g, int b, float alpha = 1.0f) {
			return D2D1::ColorF(
				static_cast<float>(r) / 255.0f,
				static_cast<float>(g) / 255.0f,
				static_cast<float>(b) / 255.0f,
				alpha);
		}
	} // namespace css

	struct TextMetrics {
		float width = 0.0f;
		float actualBoundingBoxAscent = 0.0f;
		float actualBoundingBoxDescent = 0.0f;
		float fontBoundingBoxAscent = 0.0f;
		float fontBoundingBoxDescent = 0.0f;
	};

	// ------------------------------------------------------------------
	// 无锁属性：≤8 字节 POD 用 std::atomic，其余用 seqlock + 双槽（R27）。
	// 双槽写法保证读侧永远读"非当前写入槽"：写方写另一槽，发布 seq+2；
	// 读侧 s1 → 读当前槽 → s2，s1==s2 且为偶数才算成功。
	// ------------------------------------------------------------------
	namespace detail {

		template <typename T, bool Small>
		class CanvasSlot;

		template <typename T>
		class CanvasSlot<T, true> {
		public:
			T Read() const {
				return value_.load(std::memory_order_acquire);
			}

			void Write(const T& value) {
				value_.store(value, std::memory_order_release);
			}

		private:
			std::atomic<T> value_{};
		};

		template <typename T>
		class CanvasSlot<T, false> {
		public:
			T Read() const {
				for (;;) {
					const uint64_t s1 = seq_.load(std::memory_order_acquire);
					if ((s1 & 1u) != 0) {
						std::this_thread::yield();
						continue;
					}
					T copy = slots_[(s1 / 2) & 1u];
					const uint64_t s2 = seq_.load(std::memory_order_acquire);
					if (s1 == s2) {
						return copy;
					}
				}
			}

			void Write(const T& value) {
				const uint64_t s = seq_.load(std::memory_order_relaxed);
				seq_.store(s + 1, std::memory_order_relaxed);   // 奇数：写入中
				// 写"非当前槽"：当前槽 = (s/2)&1，写另一个。
				slots_[((s / 2) + 1) & 1u] = value;
				seq_.store(s + 2, std::memory_order_release);
			}

		private:
			T slots_[2]{};
			std::atomic<uint64_t> seq_{ 0 };
		};

	} // namespace detail

	template <typename T>
	class CanvasValue {
	public:
		static constexpr bool kSmall = std::is_trivially_copyable_v<T> && sizeof(T) <= 8;

		explicit CanvasValue(T initial, std::function<void()> onChanged = {})
			: onChanged_(std::move(onChanged)) {
			slot_.Write(initial);
		}

		// 转发模式（facade 用）：读/写都落到底层组件。
		CanvasValue(std::function<T()> getter, std::function<void(const T&)> setter)
			: getter_(std::move(getter)), setter_(std::move(setter)) {
		}

		CanvasValue(const CanvasValue&) = delete;
		CanvasValue& operator=(const CanvasValue&) = delete;

		operator T() const {
			return Read();
		}

		CanvasValue& operator=(const T& value) {
			Assign(value);
			return *this;
		}

		bool operator==(const T& value) const {
			return Read() == value;
		}

		bool operator!=(const T& value) const {
			return !(*this == value);
		}

		void SetOnChanged(std::function<void()> onChanged) {
			onChanged_ = std::move(onChanged);
		}

		void Touch() {
			Notify();
		}

	private:
		T Read() const {
			if (getter_) {
				return getter_();
			}
			return slot_.Read();
		}

		void Assign(const T& value) {
			if (setter_) {
				setter_(value);
			}
			else {
				slot_.Write(value);
			}
			Notify();
		}

		void Notify() {
			if (onChanged_) {
				onChanged_();
			}
		}

		detail::CanvasSlot<T, kSmall> slot_{};
		std::function<T()> getter_;
		std::function<void(const T&)> setter_;
		std::function<void()> onChanged_;
	};

	// ------------------------------------------------------------------
	// 绘制命令
	// ------------------------------------------------------------------
	enum class CanvasOp : uint8_t {
		BeginPath,
		MoveTo,
		LineTo,
		Arc,
		Rect,
		ClosePath,
		Fill,
		Stroke,
		FillRect,
		StrokeRect,
		ClearRect,
		FillText,
		Save,
		Restore,
		Translate,
		Scale,
		Rotate,
		SetTransform,
		Clip,
	};

	struct CanvasPathVerb {
		enum class Kind : uint8_t { MoveTo, LineTo, Arc, Rect, Close };
		Kind kind = Kind::MoveTo;
		float x = 0.0f;
		float y = 0.0f;
		float r = 0.0f;
		float startAngle = 0.0f;
		float endAngle = 0.0f;
		bool counterClockwise = false;
	};

	struct CanvasStyleSnapshot {
		D2D1_COLOR_F fillStyle{ 0.0f, 0.0f, 0.0f, 1.0f };
		D2D1_COLOR_F strokeStyle{ 0.0f, 0.0f, 0.0f, 1.0f };
		float lineWidth = 1.0f;
		float globalAlpha = 1.0f;
		std::wstring font = L"10px Segoe UI";
		std::wstring textAlign = L"start";
		std::wstring textBaseline = L"alphabetic";
	};

	struct CanvasCommand {
		CanvasOp op = CanvasOp::BeginPath;
		float a = 0.0f;
		float b = 0.0f;
		float c = 0.0f;
		float d = 0.0f;
		float e = 0.0f;
		float f = 0.0f;
		bool flag = false;
		uint8_t rule = 0;  // 0 = nonzero, 1 = evenodd
		std::wstring text;
		std::vector<CanvasPathVerb> path;
		CanvasStyleSnapshot style;
	};

	namespace detail {

		// 无锁 MPSC 命令环（Vyukov 有界队列）。
		// 写方：fetch_add 预留序号 → 等槽位 seq==pos（上一圈已被消费）→ 写命令 →
		//       发布 seq=pos+1（release）。读方只由渲染线程调用：看到 seq==pos+1
		//       就把命令 move 走，并把槽位标回"空"（seq=pos+Capacity）。
		// 容量满时写方自旋等待：调用线程不会丢绘制命令；读方每帧都会排空。
		class CanvasCommandRing {
		public:
			static constexpr size_t kCapacity = 2048;
			static constexpr size_t kMask = kCapacity - 1;

			void Push(CanvasCommand&& command) {
				const uint64_t pos = enqueue_.fetch_add(1, std::memory_order_relaxed);
				Slot& slot = slots_[pos & kMask];
				while (slot.seq.load(std::memory_order_acquire) != pos) {
					std::this_thread::yield();
				}
				slot.command = std::move(command);
				slot.seq.store(pos + 1, std::memory_order_release);
			}

			// 把已经发布的命令按入队顺序 move 到 out。返回是否有新命令。
			bool Drain(std::vector<CanvasCommand>& out) {
				bool any = false;
				uint64_t head = dequeue_.load(std::memory_order_relaxed);
				const uint64_t tail = enqueue_.load(std::memory_order_acquire);
				for (; head < tail; ++head) {
					Slot& slot = slots_[head & kMask];
					if (slot.seq.load(std::memory_order_acquire) != head + 1) {
						break;
					}
					out.push_back(std::move(slot.command));
					slot.command = CanvasCommand{};
					slot.seq.store(head + kCapacity, std::memory_order_release);
					any = true;
				}
				dequeue_.store(head, std::memory_order_relaxed);
				return any;
			}

			[[nodiscard]] bool Empty() const {
				return dequeue_.load(std::memory_order_acquire) == enqueue_.load(std::memory_order_acquire);
			}

		private:
			struct Slot {
				std::atomic<uint64_t> seq{ 0 };
				CanvasCommand command{};
			};

			std::vector<Slot> slots_{ std::vector<Slot>(kCapacity) };
			std::atomic<uint64_t> enqueue_{ 0 };
			std::atomic<uint64_t> dequeue_{ 0 };
		};

	} // namespace detail

	// ------------------------------------------------------------------
	// CanvasRenderingContext2D
	// ------------------------------------------------------------------
	class CanvasRenderingContext2D {
	public:
		CanvasRenderingContext2D();

		// 反向引用：ctx.canvas 可选，由 Canvas 构造时填。
		UIComponent* canvas = nullptr;

		// ---- 样式属性（R29：属性，不是 setter）----
		CanvasValue<D2D1_COLOR_F> fillStyle{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f) };
		CanvasValue<D2D1_COLOR_F> strokeStyle{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f) };
		CanvasValue<float> lineWidth{ 1.0f };
		CanvasValue<float> globalAlpha{ 1.0f };
		CanvasValue<std::wstring> font{ std::wstring(L"10px Segoe UI") };
		CanvasValue<std::wstring> textAlign{ std::wstring(L"start") };
		CanvasValue<std::wstring> textBaseline{ std::wstring(L"alphabetic") };

		// ---- 状态/变换 ----
		void save();
		void restore();
		void translate(float x, float y);
		void scale(float sx, float sy);
		void rotate(float radians);
		void setTransform(float a, float b, float c, float d, float e, float f);
		void resetTransform();

		// ---- 路径 ----
		void beginPath();
		void moveTo(float x, float y);
		void lineTo(float x, float y);
		void arc(float x, float y, float radius, float startAngle, float endAngle, bool counterClockwise = false);
		void rect(float x, float y, float width, float height);
		void closePath();

		// ---- 绘制 ----
		void fill(const wchar_t* fillRule = L"nonzero");
		void stroke();
		void fillRect(float x, float y, float width, float height);
		void strokeRect(float x, float y, float width, float height);
		void clearRect(float x, float y, float width, float height);
		void fillText(const std::wstring& text, float x, float y);
		void strokeText(const std::wstring& text, float x, float y);
		TextMetrics measureText(const std::wstring& text) const;

		// ---- 裁剪 / 命中 ----
		void clip(const wchar_t* fillRule = L"nonzero");
		bool isPointInPath(float x, float y, const wchar_t* fillRule = L"nonzero") const;

		// 清空状态与路径（不清画布），与 Web ctx.reset() 同名同义。
		void reset();

		// 内部：Canvas 组件注册"内容变了"回调；绘制线程取走命令。
		void SetContentChangedCallback(std::function<void()> callback);
		bool DrainCommands(std::vector<CanvasCommand>& out);
		[[nodiscard]] bool HasPendingCommands() const {
			return !ring_.Empty();
		}
		[[nodiscard]] size_t PathPointCount() const {
			return path_.size();
		}
		void SetDwriteFactory(IDWriteFactory* factory);
		IDWriteFactory* DwriteFactory() const;

		// 已录制的路径（只读快照；供 isPointInPath 使用）。
		const std::vector<CanvasPathVerb>& CurrentPath() const {
			return path_;
		}

	private:
		void Push(CanvasCommand command);
		CanvasStyleSnapshot Snapshot() const;
		void MarkContentChanged();

		mutable detail::CanvasCommandRing ring_;
		std::function<void()> onContentChanged_;
		IDWriteFactory* dwriteFactory_ = nullptr;

		// 写方线程本地的路径/状态。跨线程同时 beginPath/fill 的语义未定义；
		// 单线程内与 Web 完全一致（文档 §5 已写清线程契约）。
		std::vector<CanvasPathVerb> path_;
		std::vector<CanvasStyleSnapshot> stateStack_;
	};

	namespace detail {

		// Canvas 的 UIComponent 实现：负责把命令回放成 D2D 绘制。
		// Composited 模式由宿主静态段缓存；Swapchain 模式由 canvas_layer 单独画。
		class CanvasComponent final : public UIComponent {
		public:
			CanvasComponent(float width, float height, CanvasMode mode, IDWriteFactory* dwriteFactory);
			~CanvasComponent() override = default;

			void Render(ID2D1DeviceContext* context) override;

			bool SupportsCachedRendering() const override {
				return true;
			}

			// Swapchain 层渲染用：从 (0,0) 起画自己的内容（层内坐标）。
			void RenderLayerContent(ID2D1DeviceContext* context);

			// 内容/属性变化：清缓存并请求下一帧。
			void Invalidate() {
				MarkContentChanged();
			}

			CanvasRenderingContext2D ctx;
			CanvasMode mode = CanvasMode::Composited;

			[[nodiscard]] float Width() const {
				return width_;
			}

			[[nodiscard]] float Height() const {
				return height_;
			}

			[[nodiscard]] bool HasCommands() const {
				return !commands_.empty() || ctx.HasPendingCommands();
			}

			// 渲染线程每帧取一次；返回是否有新命令。
			bool DrainPendingCommands() {
				return ctx.DrainCommands(commands_);
			}

		private:
			Microsoft::WRL::ComPtr<IDWriteTextFormat> TextFormatFor(const std::wstring& font);
			Microsoft::WRL::ComPtr<ID2D1PathGeometry> BuildPathGeometry(ID2D1Factory1* factory, const std::vector<CanvasPathVerb>& verbs, bool evenOdd);
			void RenderCommands(ID2D1DeviceContext* context, D2D1_POINT_2F origin);

			float width_ = 320.0f;
			float height_ = 200.0f;
			std::vector<CanvasCommand> commands_;
			std::unordered_map<std::wstring, Microsoft::WRL::ComPtr<IDWriteTextFormat>> textFormats_;
		};

	} // namespace detail

	// ------------------------------------------------------------------
	// Canvas facade
	// ------------------------------------------------------------------
	class Canvas final : public WidgetFacade {
	public:
		struct Options {
			float width = 320.0f;
			float height = 200.0f;
			CanvasMode mode = CanvasMode::Composited;
		};

		Canvas(const detail::WidgetContext& context, Options options);

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			component_ = widget_.get();
			return std::move(widget_);
		}

		// 动作（R29 的边界）：用户/宿主显式标记内容已变，下一帧重录。
		void MarkContentChanged();
		void MarkDirty();

		CanvasRenderingContext2D& ctx;
		CanvasValue<CanvasMode> mode;
		// 便捷属性：画布逻辑尺寸（改尺寸触发重排 + 重录）。
		Property<float> width = Property<float>(
			[this] { return widthValue_; },
			[this](float value) {
				widthValue_ = (std::max)(1.0f, value);
				if (component_) {
					component_->Invalidate();
				}
				RequestCanvasRedraw();
			});
		Property<float> height = Property<float>(
			[this] { return heightValue_; },
			[this](float value) {
				heightValue_ = (std::max)(1.0f, value);
				if (component_) {
					component_->Invalidate();
				}
				RequestCanvasRedraw();
			});

		void OnHostDestroyed() override {
			component_ = nullptr;
		}

	private:
		void RequestCanvasRedraw();
		float widthValue_ = 320.0f;
		float heightValue_ = 200.0f;
		detail::CanvasComponent* component_ = nullptr;
		std::unique_ptr<detail::CanvasComponent> widget_;
	};

	// ------------------------------------------------------------------
	// 实现
	// ------------------------------------------------------------------
	inline CanvasRenderingContext2D::CanvasRenderingContext2D() {
		fillStyle.SetOnChanged([this] { MarkContentChanged(); });
		strokeStyle.SetOnChanged([this] { MarkContentChanged(); });
		lineWidth.SetOnChanged([this] { MarkContentChanged(); });
		globalAlpha.SetOnChanged([this] { MarkContentChanged(); });
		font.SetOnChanged([this] { MarkContentChanged(); });
		textAlign.SetOnChanged([this] { MarkContentChanged(); });
		textBaseline.SetOnChanged([this] { MarkContentChanged(); });
	}

	inline void CanvasRenderingContext2D::SetContentChangedCallback(std::function<void()> callback) {
		onContentChanged_ = std::move(callback);
	}

	inline void CanvasRenderingContext2D::SetDwriteFactory(IDWriteFactory* factory) {
		dwriteFactory_ = factory;
	}

	inline IDWriteFactory* CanvasRenderingContext2D::DwriteFactory() const {
		return dwriteFactory_;
	}

	inline void CanvasRenderingContext2D::MarkContentChanged() {
		if (onContentChanged_) {
			onContentChanged_();
		}
	}

	inline bool CanvasRenderingContext2D::DrainCommands(std::vector<CanvasCommand>& out) {
		return ring_.Drain(out);
	}

	inline CanvasStyleSnapshot CanvasRenderingContext2D::Snapshot() const {
		CanvasStyleSnapshot snapshot;
		snapshot.fillStyle = fillStyle;
		snapshot.strokeStyle = strokeStyle;
		snapshot.lineWidth = lineWidth;
		snapshot.globalAlpha = globalAlpha;
		snapshot.font = font;
		snapshot.textAlign = textAlign;
		snapshot.textBaseline = textBaseline;
		return snapshot;
	}

	inline void CanvasRenderingContext2D::Push(CanvasCommand command) {
		ring_.Push(std::move(command));
		MarkContentChanged();
	}

	inline void CanvasRenderingContext2D::save() {
		stateStack_.push_back(Snapshot());
		CanvasCommand command;
		command.op = CanvasOp::Save;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::restore() {
		if (!stateStack_.empty()) {
			const CanvasStyleSnapshot snapshot = stateStack_.back();
			stateStack_.pop_back();
			fillStyle = snapshot.fillStyle;
			strokeStyle = snapshot.strokeStyle;
			lineWidth = snapshot.lineWidth;
			globalAlpha = snapshot.globalAlpha;
			font = snapshot.font;
			textAlign = snapshot.textAlign;
			textBaseline = snapshot.textBaseline;
		}
		CanvasCommand command;
		command.op = CanvasOp::Restore;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::translate(float x, float y) {
		CanvasCommand command;
		command.op = CanvasOp::Translate;
		command.a = x;
		command.b = y;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::scale(float sx, float sy) {
		CanvasCommand command;
		command.op = CanvasOp::Scale;
		command.a = sx;
		command.b = sy;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::rotate(float radians) {
		CanvasCommand command;
		command.op = CanvasOp::Rotate;
		command.a = radians;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::setTransform(float a, float b, float c, float d, float e, float f) {
		CanvasCommand command;
		command.op = CanvasOp::SetTransform;
		command.a = a;
		command.b = b;
		command.c = c;
		command.d = d;
		command.e = e;
		command.f = f;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::resetTransform() {
		setTransform(1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
	}

	inline void CanvasRenderingContext2D::beginPath() {
		path_.clear();
		CanvasCommand command;
		command.op = CanvasOp::BeginPath;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::moveTo(float x, float y) {
		path_.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::MoveTo, .x = x, .y = y });
		CanvasCommand command;
		command.op = CanvasOp::MoveTo;
		command.a = x;
		command.b = y;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::lineTo(float x, float y) {
		path_.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::LineTo, .x = x, .y = y });
		CanvasCommand command;
		command.op = CanvasOp::LineTo;
		command.a = x;
		command.b = y;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::arc(float x, float y, float radius, float startAngle, float endAngle, bool counterClockwise) {
		path_.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::Arc, .x = x, .y = y, .r = radius,
			.startAngle = startAngle, .endAngle = endAngle, .counterClockwise = counterClockwise });
		CanvasCommand command;
		command.op = CanvasOp::Arc;
		command.a = x;
		command.b = y;
		command.c = radius;
		command.d = startAngle;
		command.e = endAngle;
		command.flag = counterClockwise;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::rect(float x, float y, float width, float height) {
		path_.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::Rect, .x = x, .y = y, .r = width, .startAngle = height });
		CanvasCommand command;
		command.op = CanvasOp::Rect;
		command.a = x;
		command.b = y;
		command.c = width;
		command.d = height;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::closePath() {
		path_.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::Close });
		CanvasCommand command;
		command.op = CanvasOp::ClosePath;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::fill(const wchar_t* fillRule) {
		CanvasCommand command;
		command.op = CanvasOp::Fill;
		command.rule = (fillRule != nullptr && std::wstring_view(fillRule) == L"evenodd") ? 1 : 0;
		command.path = path_;
		command.style = Snapshot();
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::stroke() {
		CanvasCommand command;
		command.op = CanvasOp::Stroke;
		command.path = path_;
		command.style = Snapshot();
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::fillRect(float x, float y, float width, float height) {
		CanvasCommand command;
		command.op = CanvasOp::FillRect;
		command.a = x;
		command.b = y;
		command.c = width;
		command.d = height;
		command.style = Snapshot();
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::strokeRect(float x, float y, float width, float height) {
		CanvasCommand command;
		command.op = CanvasOp::StrokeRect;
		command.a = x;
		command.b = y;
		command.c = width;
		command.d = height;
		command.style = Snapshot();
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::clearRect(float x, float y, float width, float height) {
		CanvasCommand command;
		command.op = CanvasOp::ClearRect;
		command.a = x;
		command.b = y;
		command.c = width;
		command.d = height;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::fillText(const std::wstring& text, float x, float y) {
		CanvasCommand command;
		command.op = CanvasOp::FillText;
		command.a = x;
		command.b = y;
		command.text = text;
		command.style = Snapshot();
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::strokeText(const std::wstring& text, float x, float y) {
		CanvasCommand command;
		command.op = CanvasOp::FillText;  // 以填充近似描边文本（Web 的 strokeText 暂不单独实现）
		command.a = x;
		command.b = y;
		command.text = text;
		command.style = Snapshot();
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::clip(const wchar_t* fillRule) {
		CanvasCommand command;
		command.op = CanvasOp::Clip;
		command.rule = (fillRule != nullptr && std::wstring_view(fillRule) == L"evenodd") ? 1 : 0;
		command.path = path_;
		Push(std::move(command));
	}

	inline bool CanvasRenderingContext2D::isPointInPath(float x, float y, const wchar_t* fillRule) const {
		// 单层多边形（move/line/close）：射线法。弧/矩形先按采样近似。
		(void)fillRule;
		std::vector<D2D1_POINT_2F> points;
		for (const auto& verb : path_) {
			if (verb.kind == CanvasPathVerb::Kind::MoveTo || verb.kind == CanvasPathVerb::Kind::LineTo) {
				points.push_back(D2D1::Point2F(verb.x, verb.y));
			}
			else if (verb.kind == CanvasPathVerb::Kind::Rect) {
				points.push_back(D2D1::Point2F(verb.x, verb.y));
				points.push_back(D2D1::Point2F(verb.x + verb.r, verb.y));
				points.push_back(D2D1::Point2F(verb.x + verb.r, verb.y + verb.startAngle));
				points.push_back(D2D1::Point2F(verb.x, verb.y + verb.startAngle));
			}
		}
		if (points.size() < 3) {
			return false;
		}
		bool inside = false;
		for (size_t i = 0, j = points.size() - 1; i < points.size(); j = i++) {
			const D2D1_POINT_2F& pi = points[i];
			const D2D1_POINT_2F& pj = points[j];
			if (((pi.y > y) != (pj.y > y))
				&& (x < (pj.x - pi.x) * (y - pi.y) / (pj.y - pi.y) + pi.x)) {
				inside = !inside;
			}
		}
		return inside;
	}

	inline void CanvasRenderingContext2D::reset() {
		path_.clear();
		stateStack_.clear();
		fillStyle = D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f);
		strokeStyle = D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f);
		lineWidth = 1.0f;
		globalAlpha = 1.0f;
		font = std::wstring(L"10px Segoe UI");
		textAlign = std::wstring(L"start");
		textBaseline = std::wstring(L"alphabetic");
	}

} // namespace ui