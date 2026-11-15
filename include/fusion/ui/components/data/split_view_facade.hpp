#ifndef FUSION_UI_COMPONENTS_DATA_SPLIT_VIEW_FACADE_HPP
#define FUSION_UI_COMPONENTS_DATA_SPLIT_VIEW_FACADE_HPP

// R22：`ui::SplitView` 公开 facade（构造即 Add：构造时把分栏宿主 / Pane / 分隔条
// 加进父容器；Pane 是可以继续 Add<T> 的 `ui::Container`）。
//
//   ui::SplitView split(app, root, ui::SplitOrientation::Horizontal, {
//       { .id = L"left",  .minSize = 160.0f },
//       { .id = L"right", .minSize = 120.0f },
//   });
//   split.Pane(0).Add<ui::TextBlock>({ .text = L"左栏" });
//   split.Pane(1).Add<ui::TextBlock>({ .text = L"右栏" });
//   split.ratio = 0.30f;          // Property（第一栏占比）
//   split.ResetToDefaults();      // 双击 / Ctrl+Home（200ms 动画）
//   split.AdjustBy(0, +8.0f);     // 键盘 ←→/↑↓：8 DIP，Shift ×4
//   const auto state = split.SaveState();
//   split.RestoreState(state);
//
// 嵌套：`auto& inner = ui::SplitView(...)` 的父容器传 `split.Pane(0)` 即可；
// 每一层的比例/分隔条/拖拽完全独立（各自的宿主 Container 与命中几何）。
//
// 尺寸求解（docs/SPLIT_VIEW.md §1）：
//   固定 size → minSize（含内容尺寸下限）→ 弹性 weight 分配剩余；每栏 ≥ minSize。
//   实际求值交给 Row/Column 布局：本 facade 只把「目标 extent → preferred/min/stretch」
//   写进 Pane 容器属性，一帧一次 Arrange（拖拽期间绝不手写像素落位）。
//
// 线程契约（R4）：
//   | 操作                       | 允许线程        | 同步机制             | 最坏阻塞 |
//   | ratio 写 / Pane 属性写     | 任意           | 既有 Property 写路径 | 一次赋值 |
//   | 拖拽 / 键盘 / 命中 / Render | 渲染线程        | 普通成员             | O(panes) |
//   | AddPane                    | App::Run() 之前 | 无（结构未提交）      | O(panes) |
//
// 生命周期：SplitView 本身不拥有控件/容器（宿主与父容器持有）；Run() 期间必须
// 存活（分隔条组件通过裸指针回调本对象）。Run() 结束后可安全析构。

#include "fusion/ui/api/app.hpp"
#include "fusion/ui/components/data/split_view.hpp"
#include "fusion/ui/api/widgets.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ui {

	class SplitView final : private fusion::ui::detail::SplitViewTarget {
	public:
		struct Options {
			float defaultRatio = 0.5f;      // ResetToDefaults 的目标（第一栏占比）
			float minHostHeight = 80.0f;    // 宿主最小高度（父布局给剩余空间）
			float separator = fusion::ui::detail::kSplitSeparatorExtent;
		};

		SplitView(App& app, Container& parent, SplitOrientation orientation,
			std::vector<PaneSpec> panes, Options options = {})
			: orientation_(orientation),
			  options_(options),
			  specs_(std::move(panes)),
			  parent_(&parent) {
			(void)app;
			if (options_.separator < 1.0f) {
				options_.separator = fusion::ui::detail::kSplitSeparatorExtent;
			}
			if (specs_.empty()) {
				specs_.push_back(PaneSpec{});
			}
			ratioValue_ = (std::clamp)(options_.defaultRatio, 0.0f, 1.0f);
			BuildHost();
		}

		~SplitView() override = default;

		SplitView(const SplitView&) = delete;
		SplitView& operator=(const SplitView&) = delete;

		// ---- Pane ----
		Container& Pane(std::size_t index) {
			aver::verify(index < panes_.size(), "SplitView::Pane 下标越界");
			return *panes_[index];
		}
		[[nodiscard]] std::size_t PaneCount() const {
			return panes_.size();
		}

		// 新增 Pane（必须在 App::Run() 之前调用；结构变更规则同 Container::Add）。
		Container& AddPane(PaneSpec spec) {
			aver::verify(parent_ != nullptr, "SplitView::AddPane 没有父容器");
			if (endProbeFacade_ != nullptr) {
				host_->Remove(*endProbeFacade_);
				endProbeFacade_ = nullptr;
				endProbe_ = nullptr;
			}
			const std::size_t index = specs_.size();
			specs_.push_back(std::move(spec));
			if (index > 0) {
				AddHandle(static_cast<int>(index - 1));
			}
			AddPaneContainer();
			endProbeFacade_ = &host_->Add<fusion::ui::detail::SplitBoundsProbeFacade>({});
			endProbe_ = endProbeFacade_->raw();
			InitializePaneProps();
			hasGeometry_ = false;
			return *panes_.back();
		}

		// 显式内容下限（R16 SizeHint 的可选入口）：例如把文本的 ContentSize().width
		// 传进来，拖拽就不会把栏挤到内容以下。
		void SetPaneContentMin(std::size_t index, float minDIP) {
			aver::verify(index < panes_.size(), "SplitView::SetPaneContentMin 下标越界");
			contentMin_[index] = (std::max)(0.0f, minDIP);
			hasGeometry_ = false;
		}

		[[nodiscard]] float PaneContentMin(std::size_t index) const {
			return index < contentMin_.size() ? contentMin_[index] : 0.0f;
		}

		// ---- 比例 ----
		// 第一栏占比（所有 Pane 都弹性时 = 第一栏宽度 / 所有栏宽度合计）。
		Property<float> ratio = Property<float>(
			[this] { return ratioValue_; },
			[this](float value) { ApplyUserRatio(value); });

		void ResetToDefaults() {
			const float target = (std::clamp)(options_.defaultRatio, 0.0f, 1.0f);
			if (!handles_.empty()) {
				handles_.front()->StartRatioAnimation(ratioValue_, target);
			}
			else {
				ratio = target;
			}
		}

		// 键盘/动作：把 pane 的尺寸增加 deltaDIP（负值缩小）。
		void AdjustBy(int pane, float deltaDIP) {
			if (!hasGeometry_ || elasticSpace_ <= 1.0f) {
				return;
			}
			const int count = static_cast<int>(panes_.size());
			float next = ratioValue_;
			if (pane <= 0) {
				next = ratioValue_ + deltaDIP / elasticSpace_;
			}
			else if (pane >= count - 1) {
				next = ratioValue_ - deltaDIP / elasticSpace_;
			}
			else {
				// 中间分隔条：调整该栏与其右侧栏的边界（ratio 语义只覆盖第一栏，
				// 这里按"该分隔条左侧的栏"处理）。
				next = ratioValue_ + deltaDIP / elasticSpace_;
			}
			ratio = next;
		}

		// ---- 持久化 ----
		[[nodiscard]] std::wstring SaveState() const {
			std::wstring state = L"split.v1";
			state += std::format(L";{:.6f}", ratioValue_);
			for (const PaneSpec& spec : specs_) {
				state += L";";
				state += spec.id;
			}
			return state;
		}

		bool RestoreState(std::wstring_view state) {
			const std::wstring_view prefix = L"split.v1;";
			if (state.substr(0, prefix.size()) != prefix) {
				return false;
			}
			const std::size_t end = state.find(L';', prefix.size());
			const std::wstring_view value = state.substr(prefix.size(),
				end == std::wstring_view::npos ? std::wstring_view::npos : end - prefix.size());
			try {
				const float parsed = std::stof(std::wstring(value));
				ratio = parsed;
				return true;
			}
			catch (...) {
				return false;
			}
		}

		// ---- 只读读数（验收/诊断） ----
		[[nodiscard]] SplitOrientation orientation() const {
			return orientation_;
		}

		[[nodiscard]] SplitViewMetrics Metrics() const {
			SplitViewMetrics metrics;
			metrics.ratio = ratioValue_;
			metrics.available = available_;
			metrics.content = content_;
			metrics.minSizes = mins_;
			metrics.separators.reserve(handleComponents_.size());
			for (const auto* handle : handleComponents_) {
				metrics.separators.push_back(handle != nullptr ? handle->Bounds() : D2D1::RectF());
			}
			metrics.panes.reserve(panes_.size());
			const bool horizontal = orientation_ == SplitOrientation::Horizontal;
			for (std::size_t index = 0; index < panes_.size(); ++index) {
				const D2D1_RECT_F start = index == 0
					? content_
					: metrics.separators[index - 1];
				const D2D1_RECT_F finish = index + 1 < panes_.size()
					? metrics.separators[index]
					: content_;
				D2D1_RECT_F rect{};
				if (horizontal) {
					rect = D2D1::RectF(index == 0 ? content_.left : start.right, content_.top,
						index + 1 < panes_.size() ? finish.left : content_.right, content_.bottom);
				}
				else {
					rect = D2D1::RectF(content_.left, index == 0 ? content_.top : start.bottom,
						content_.right, index + 1 < panes_.size() ? finish.top : content_.bottom);
				}
				metrics.panes.push_back(rect);
			}
			return metrics;
		}

		[[nodiscard]] fusion::ui::UIComponent* SeparatorComponent(std::size_t index) const {
			return index < handleComponents_.size() ? handleComponents_[index] : nullptr;
		}

		[[nodiscard]] D2D1_RECT_F SeparatorRect(std::size_t index) const {
			return index < handleComponents_.size() && handleComponents_[index] != nullptr
				? handleComponents_[index]->Bounds() : D2D1::RectF();
		}

		[[nodiscard]] bool RatioAnimationActive() const {
			return !handles_.empty() && handles_.front()->RatioAnimationActiveForTest();
		}

		[[nodiscard]] float HoverProgress() const {
			return !handles_.empty() ? handles_.front()->HoverProgressForTest() : 0.0f;
		}

		[[nodiscard]] float FocusProgress() const {
			return !handles_.empty() ? handles_.front()->FocusProgressForTest() : 0.0f;
		}

		[[nodiscard]] bool SeparatorCursorApplied() const {
			return !handles_.empty() && handles_.front()->CursorAppliedForTest();
		}

		// R33：CursorAt 的真实返回值（验收探针：8DIP 内 SizeWE/SizeNS，外 Arrow）。
		[[nodiscard]] fusion::ui::CursorKind SeparatorCursorAt(std::size_t index,
			D2D1_POINT_2F point) const {
			return index < handles_.size() && handles_[index] != nullptr
				? handles_[index]->CursorAt(point) : fusion::ui::CursorKind::Arrow;
		}

		[[nodiscard]] bool SeparatorDragging(std::size_t index) const {
			return index < handles_.size() && handles_[index] != nullptr
				&& handles_[index]->DraggingForTest();
		}

		// 内容尺寸下限的自动采集（R16/R22）：水平分栏时 Pane 容器自己的
		// PreferredWidth 汇总了子控件显式 SizeHint；用户之后写入更大的值会被采到。
		[[nodiscard]] std::vector<float> MinSizes() const {
			return mins_;
		}

	private:
		// ---- 构建 ----
		void BuildHost() {
			if (orientation_ == SplitOrientation::Horizontal) {
				host_ = &parent_->Add(Row{ .gap = 0.0f, .padding = 0.0f });
			}
			else {
				host_ = &parent_->Add(Column{ .gap = 0.0f, .padding = 0.0f });
			}
			host_->stretch = 1.0f;
			host_->minHeight = options_.minHostHeight > 0.0f ? options_.minHostHeight : 80.0f;
			startProbeFacade_ = &host_->Add<fusion::ui::detail::SplitBoundsProbeFacade>({});
			startProbe_ = startProbeFacade_->raw();
			for (std::size_t index = 0; index < specs_.size(); ++index) {
				if (index > 0) {
					AddHandle(static_cast<int>(index - 1));
				}
				AddPaneContainer();
			}
			endProbeFacade_ = &host_->Add<fusion::ui::detail::SplitBoundsProbeFacade>({});
			endProbe_ = endProbeFacade_->raw();
			InitializePaneProps();
		}

		void AddHandle(int index) {
			auto& facade = host_->Add<fusion::ui::detail::SplitViewHandleFacade>(
				fusion::ui::detail::SplitViewHandleFacade::Options{
					.orientation = orientation_,
					.index = index,
					.owner = this,
				});
			handles_.push_back(facade.raw());
			handleComponents_.push_back(facade.raw());
		}

		void AddPaneContainer() {
			Container& pane = host_->Add(Column{ .gap = 4.0f, .padding = 0.0f });
			panes_.push_back(&pane);
			appliedExtent_.push_back(-1.0f);
			contentMin_.push_back(0.0f);
		}

		[[nodiscard]] bool IsElastic(std::size_t index) const {
			const PaneSpec& spec = specs_[index];
			return spec.size <= 0.0f && spec.weight > 0.0f;
		}

		[[nodiscard]] float RawMin(std::size_t index) const {
			const PaneSpec& spec = specs_[index];
			float value = spec.minSize > 0.0f ? spec.minSize : 0.0f;
			if (index < contentMin_.size()) {
				value = (std::max)(value, contentMin_[index]);
			}
			return value;
		}

		[[nodiscard]] float FixedExtent(std::size_t index) const {
			const PaneSpec& spec = specs_[index];
			float extent = (std::max)(spec.size, RawMin(index));
			if (spec.maxSize > 0.0f) {
				extent = (std::min)(extent, (std::max)(spec.maxSize, RawMin(index)));
			}
			return extent;
		}

		[[nodiscard]] float MaxExtent(std::size_t index) const {
			const PaneSpec& spec = specs_[index];
			return spec.maxSize > 0.0f ? (std::max)(spec.maxSize, RawMin(index)) : 0.0f;
		}

		void InitializePaneProps() {
			for (std::size_t index = 0; index < panes_.size(); ++index) {
				Container& pane = *panes_[index];
				const float extent = IsElastic(index) ? RawMin(index) : FixedExtent(index);
				const float maxExtent = MaxExtent(index);
				if (orientation_ == SplitOrientation::Horizontal) {
					pane.minWidth = RawMin(index);
					pane.maxWidth = maxExtent;
					// 弹性栏首帧不要写显式 preferredWidth（0 = 由子控件 SizeHint 汇总），
					// 否则容器的 PreferredWidth 会遮蔽内容尺寸，R16 下限采不到。
					pane.preferredWidth = IsElastic(index) ? 0.0f : extent;
					pane.stretch = IsElastic(index) ? 1.0f : 0.0f;
				}
				else {
					pane.minHeight = RawMin(index);
					pane.maxHeight = maxExtent;
					pane.preferredHeight = extent;
					pane.stretch = IsElastic(index) ? 1.0f : 0.0f;
				}
				appliedExtent_[index] = IsElastic(index) && orientation_ == SplitOrientation::Horizontal
					? 0.0f : extent;
			}
		}

		// 采集用户/内容写进 Pane 的尺寸（我们每次会把 preferredWidth 写回下限，
		// 所以"比上次写的值更大"就说明外部给了新的 SizeHint）。
		void CaptureExternalSizeHints() {
			if (orientation_ != SplitOrientation::Horizontal) {
				return;
			}
			for (std::size_t index = 0; index < panes_.size(); ++index) {
				const float external = panes_[index]->PreferredWidth();
				if (external > appliedExtent_[index] + 0.5f && external > contentMin_[index]) {
					contentMin_[index] = external;
					hasGeometry_ = false;
				}
			}
		}

		// ---- 尺寸求解 ----
		void ApplyLayout() {
			if (!hasGeometry_ || panes_.empty() || available_ <= 1.0f) {
				return;
			}
			const std::size_t count = panes_.size();
			mins_.assign(count, 0.0f);
			desired_.assign(count, 0.0f);
			float fixedTotal = 0.0f;
			for (std::size_t index = 0; index < count; ++index) {
				mins_[index] = RawMin(index);
				if (!IsElastic(index)) {
					fixedTotal += FixedExtent(index);
				}
			}
			const float elasticSpace = (std::max)(0.0f, available_ - fixedTotal);
			elasticSpace_ = elasticSpace;

			std::vector<std::size_t> elastic;
			for (std::size_t index = 0; index < count; ++index) {
				if (IsElastic(index)) {
					elastic.push_back(index);
				}
			}
			if (!elastic.empty() && elasticSpace > 0.0f) {
				const std::size_t first = elastic.front();
				float minOthers = 0.0f;
				for (std::size_t index = 1; index < elastic.size(); ++index) {
					minOthers += mins_[elastic[index]];
				}
				const float upper = (std::max)(mins_[first], elasticSpace - minOthers);
				const float firstExtent = (std::clamp)(ratioValue_ * elasticSpace, mins_[first], upper);
				ratioValue_ = elasticSpace > 0.001f ? firstExtent / elasticSpace : 0.0f;
				desired_[first] = firstExtent;

				const float remaining = elasticSpace - firstExtent;
				float weightTotal = 0.0f;
				for (std::size_t index = 1; index < elastic.size(); ++index) {
					weightTotal += (std::max)(specs_[elastic[index]].weight, 1.0e-6f);
				}
				float minRest = 0.0f;
				for (std::size_t index = 1; index < elastic.size(); ++index) {
					minRest += mins_[elastic[index]];
				}
				const float extra = remaining - minRest;
				for (std::size_t index = 1; index < elastic.size(); ++index) {
					const std::size_t pane = elastic[index];
					const float share = weightTotal > 0.0f
						? (extra > 0.0f ? extra * (std::max)(specs_[pane].weight, 1.0e-6f) / weightTotal : 0.0f)
						: 0.0f;
					desired_[pane] = mins_[pane] + share;
				}
			}
			for (std::size_t index = 0; index < count; ++index) {
				if (!IsElastic(index)) {
					desired_[index] = FixedExtent(index);
				}
			}
			ApplyPaneProps();
		}

		void ApplyPaneProps() {
			for (std::size_t index = 0; index < panes_.size(); ++index) {
				Container& pane = *panes_[index];
				const float minExtent = mins_[index];
				const float maxExtent = MaxExtent(index);
				float extent = desired_[index];
				extent = (std::max)(extent, minExtent);
				if (maxExtent > 0.0f) {
					extent = (std::min)(extent, (std::max)(maxExtent, minExtent));
				}
				if (orientation_ == SplitOrientation::Horizontal) {
					pane.minWidth = minExtent;
					pane.maxWidth = maxExtent;
					if (IsElastic(index)) {
						// Row 的弹性：起点 = 下限，weight = 目标 - 下限（剩余空间按权重分配）。
						pane.preferredWidth = minExtent;
						pane.stretch = (std::max)(0.0f, extent - minExtent);
						appliedExtent_[index] = minExtent;
					}
					else {
						pane.preferredWidth = extent;
						pane.stretch = 0.0f;
						appliedExtent_[index] = extent;
					}
				}
				else {
					pane.minHeight = minExtent;
					pane.maxHeight = maxExtent;
					if (IsElastic(index)) {
						pane.preferredHeight = minExtent;
						// Column 的弹性项从 minHeight 起步；weight 必须 >0 才会参与分配。
						pane.stretch = (std::max)(extent - minExtent, 1.0e-4f);
						appliedExtent_[index] = minExtent;
					}
					else {
						pane.preferredHeight = extent;
						pane.stretch = 0.0f;
						appliedExtent_[index] = extent;
					}
				}
			}
		}

		void ApplyUserRatio(float value) {
			ratioValue_ = (std::clamp)(value, 0.0f, 1.0f);
			if (hasGeometry_) {
				ApplyLayout();
			}
		}

		// ---- SplitViewTarget ----
		void SplitHandleBeginDrag(int index, D2D1_POINT_2F point) override {
			SplitRefreshGeometry();
			dragIndex_ = index;
			dragStartPoint_ = point;
			dragStartRatio_ = ratioValue_;
			dragActive_ = true;
		}

		void SplitHandleDragTo(int index, D2D1_POINT_2F point) override {
			if (!dragActive_ || index != dragIndex_ || elasticSpace_ <= 1.0f) {
				return;
			}
			const bool horizontal = orientation_ == SplitOrientation::Horizontal;
			const float axis = horizontal ? point.x - dragStartPoint_.x : point.y - dragStartPoint_.y;
			ratio = dragStartRatio_ + axis / elasticSpace_;
		}

		void SplitHandleEndDrag(int index) override {
			(void)index;
			dragActive_ = false;
		}

		void SplitHandleDoubleClick(int index) override {
			(void)index;
			ResetToDefaults();
		}

		void SplitHandleKey(int index, WPARAM key, const fusion::ui::KeyModifiers& modifiers) override {
			if (modifiers.ctrl && key == VK_HOME) {
				ResetToDefaults();
				return;
			}
			const bool horizontal = orientation_ == SplitOrientation::Horizontal;
			float delta = 0.0f;
			if (horizontal) {
				if (key == VK_LEFT) {
					delta = -8.0f;
				}
				else if (key == VK_RIGHT) {
					delta = 8.0f;
				}
			}
			else {
				if (key == VK_UP) {
					delta = -8.0f;
				}
				else if (key == VK_DOWN) {
					delta = 8.0f;
				}
			}
			if (delta == 0.0f) {
				return;
			}
			if (modifiers.shift) {
				delta *= 4.0f;
			}
			AdjustBy(index, delta);
		}

		void SplitRefreshGeometry() override {
			if (startProbe_ == nullptr || endProbe_ == nullptr || host_ == nullptr) {
				return;
			}
			const D2D1_RECT_F start = startProbe_->Bounds();
			const D2D1_RECT_F end = endProbe_->Bounds();
			const std::size_t count = panes_.size();
			const float separators = count > 1 ? options_.separator * static_cast<float>(count - 1) : 0.0f;
			D2D1_RECT_F content{};
			float available = 0.0f;
			if (orientation_ == SplitOrientation::Horizontal) {
				content = D2D1::RectF(start.left, start.top, end.left, start.bottom);
				available = (end.left - start.left) - separators;
			}
			else {
				content = D2D1::RectF(start.left, start.bottom, start.right, end.top);
				available = (end.top - start.bottom) - separators;
			}
			available = (std::max)(0.0f, available);
			CaptureExternalSizeHints();
			const bool changed = !hasGeometry_
				|| std::fabs(available_ - available) > 0.01f
				|| std::fabs(content_.left - content.left) > 0.01f
				|| std::fabs(content_.top - content.top) > 0.01f
				|| std::fabs(content_.right - content.right) > 0.01f
				|| std::fabs(content_.bottom - content.bottom) > 0.01f;
			if (!changed) {
				return;
			}
			hasGeometry_ = true;
			available_ = available;
			content_ = content;
			ApplyLayout();
		}

		void SplitApplyAnimatedRatio(int index, float value) override {
			(void)index;
			ratio = value;
		}

		[[nodiscard]] float SplitCurrentRatio() const override {
			return ratioValue_;
		}

		SplitOrientation orientation_ = SplitOrientation::Horizontal;
		Options options_{};
		std::vector<PaneSpec> specs_{};
		std::vector<float> contentMin_{};
		std::vector<float> appliedExtent_{};
		Container* parent_ = nullptr;
		Container* host_ = nullptr;
		fusion::ui::detail::SplitBoundsProbeFacade* startProbeFacade_ = nullptr;
		fusion::ui::detail::SplitBoundsProbeFacade* endProbeFacade_ = nullptr;
		fusion::ui::detail::SplitBoundsProbe* startProbe_ = nullptr;
		fusion::ui::detail::SplitBoundsProbe* endProbe_ = nullptr;
		std::vector<Container*> panes_{};
		std::vector<fusion::ui::detail::SplitViewHandle*> handles_{};
		std::vector<fusion::ui::UIComponent*> handleComponents_{};
		D2D1_RECT_F content_{};
		float available_ = 0.0f;
		float elasticSpace_ = 0.0f;
		float ratioValue_ = 0.5f;
		bool hasGeometry_ = false;
		int dragIndex_ = -1;
		D2D1_POINT_2F dragStartPoint_{};
		float dragStartRatio_ = 0.5f;
		bool dragActive_ = false;
		std::vector<float> mins_{};
		std::vector<float> desired_{};
	};

} // namespace ui

#endif  // FUSION_UI_COMPONENTS_DATA_SPLIT_VIEW_FACADE_HPP
