#pragma once

// 宿主：DemoUiHost（场景/布局/事件/渲染循环）+ RenderEngine + EventDispatcher。

#include "ui/core/scene_graph.hpp"

namespace fusion::ui {

	// 宿主窗口约定的自定义消息：应用发它来让 TextInput 同步 TextStore 状态。
	inline constexpr UINT kWmAppSyncTextStoreState = WM_APP + 0x4C;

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
			// 记下承载这棵场景的窗口：TextInput 的 IME 上下文必须绑到它，
			// 不能去读 GetActiveWindow() 那种进程级全局（多窗口时会把候选窗算到别的窗口去）。
			host.hwnd_ = hwnd;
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
			case kWmAppSyncTextStoreState: {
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
				// 打开了弹层的控件（ComboBox 下拉等）永远画在最后，也就是最上层；
				// 否则会被同一张卡片里排在它后面的兄弟控件盖住。
				const bool lhsPopup = lhs->HasOpenPopup();
				const bool rhsPopup = rhs->HasOpenPopup();
				if (lhsPopup != rhsPopup) {
					return !lhsPopup;
				}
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

		// 场景构建 API：给库外的宿主用。
		// 库内的 BuildDefaultScene 直接摸私有成员，库外宿主（比如控件画廊）只能走这几个入口。
		void SetRootLayout(std::unique_ptr<LayoutBase> layout) {
			layout_ = std::move(layout);
			MarkLayoutDirty(kLayoutDirtyStructure | kLayoutDirtySize);
			hitIndexDirty_ = true;
			zOrderDirty_ = true;
			dynamicDirty_ = true;
		}

		LayoutBase* RootLayout() const {
			return layout_.get();
		}

		// 给库外宿主的时钟：ProgressBar 需要一个 UIAnimation 驱动。
		UIAnimation* ProgressAnimation() {
			return &progressAnimation_;
		}

		UIComponent* FocusedComponent() const { return focused_; }

		// 最近一次由 TextInput 发布的插入符矩形（本宿主私有的，不跨窗口共享）。
		const ImeCaretRect& ImeCaret() const { return imeCaret_; }
		const std::vector<UIComponent*>& FocusOrder() const { return focusOrder_; }

		// 控件契约自检：对每个可聚焦组件"点它的中心"，报告命中与可聚焦是否成立。
		// 宿主迁移（换窗口/换布局/新集成）后跑一次，就能发现"控件画出来了但点不到"
		// 这类集成缺陷，比只数组件个数可靠得多。
		struct FocusContract {
			UIComponent* component = nullptr;
			bool hit = false;
			bool focused = false;
		};

		std::vector<FocusContract> RunFocusContractCheck() {
			std::vector<FocusContract> results;
			results.reserve(focusOrder_.size());
			for (auto* component : focusOrder_) {
				if (!component || !component->Visible() || !component->IsFocusable()) {
					continue;
				}
				const D2D1_RECT_F area = component->Bounds();
				if (area.right - area.left <= 0.0f || area.bottom - area.top <= 0.0f) {
					results.push_back(FocusContract{ component, false, false });
					continue;
				}
				const D2D1_POINT_2F center = D2D1::Point2F((area.left + area.right) * 0.5f, (area.top + area.bottom) * 0.5f);
				// 只做只读判定，不真的切焦点：UpdateFocused 会触发 IME/TSF 绑定，
				// 自检这种没有真实键盘焦点的场景会踩空。
				results.push_back(FocusContract{ component, Pick(center) == component, component->IsFocusable() });
			}
			return results;
		}
		// 固定左卡宽度、右卡铺满剩余空间（控件画廊用它把侧栏定宽、内容区铺满）。
		void SetCardLayout(float leftWidth) {
			fixedLeftWidth_ = leftWidth;
			MarkLayoutDirty(kLayoutDirtyStructure | kLayoutDirtySize);
			hitIndexDirty_ = true;
			zOrderDirty_ = true;
			dynamicDirty_ = true;
		}

		// 单栏内容模式：隐藏左卡片，右卡片占满 (leftInset, 24)..(右-24, 底-24)。
		// 控件画廊用它把内容区放到自绘侧栏右侧。
		void SetContentLayout(bool singleColumn, float leftInset) {
			singleColumn_ = singleColumn;
			contentLeftInset_ = leftInset;
			MarkLayoutDirty(kLayoutDirtyStructure | kLayoutDirtySize);
			hitIndexDirty_ = true;
			zOrderDirty_ = true;
			dynamicDirty_ = true;
		}

		// 左右两张卡片由宿主自己创建并 AdoptComponent，这里只登记指针。
		void SetCardSurfaces(detail::ScrollArea* left, detail::ScrollArea* right) {
			leftCard_ = left;
			rightCard_ = right;
			MarkLayoutDirty(kLayoutDirtyStructure | kLayoutDirtySize);
			hitIndexDirty_ = true;
			zOrderDirty_ = true;
			dynamicDirty_ = true;
		}

		// 给库外宿主的只读场景统计（自检/调试用）。
		size_t SceneComponentCount() const { return components_.size(); }
		size_t LeftLaneCount() const { return leftLayoutOrder_.size(); }
		size_t RightLaneCount() const { return rightLayoutOrder_.size(); }
		size_t FocusLaneCount() const { return focusOrder_.size(); }

		// Debug 构建下右上角那块 "Dirty redraws" 浮层，自绘整窗的宿主需要关掉它。
		void SetCacheDiagnostics(bool enabled) {
			showCacheDiagnostics_ = enabled;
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
			// 弹层开关会改变绘制顺序：状态一变就把 z 序标脏，让弹层浮到最上层。
			bool anyPopup = false;
			for (const auto& component : components_) {
				if (component && component->Visible() && component->HasOpenPopup()) {
					anyPopup = true;
					break;
				}
			}
			if (anyPopup != hasOpenPopup_) {
				hasOpenPopup_ = anyPopup;
				zOrderDirty_ = true;
			}
			// 进度条演示：ProgressAnimation() 没挂 UIAnimation 变量，这里用三角波让它来回跑。
			const float elapsed = static_cast<float>(GetTickCount64() % 2000000ULL) * 0.001f;
			progressAnimation_.ObserveValue(1.0f - std::fabs(std::fmod(elapsed * 0.35f, 2.0f) - 1.0f));
			if (HasLayoutDirty()) {
				Arrange();
			}
			renderEngine_.Render(*this, targetContext);
#ifndef NDEBUG
			if (showCacheDiagnostics_) {
				RenderCacheDiagnostics(targetContext);
			}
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
			// 组件增删是结构变化：不能只挪卡片，必须重排内容，否则新加的控件没有 bounds、
			// 卡片内容高度停在 0，整页会渲染成空白。
			if (HasLayoutDirty(kLayoutDirtyStructure)) {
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
			const float inset = singleColumn_ ? (std::max)(contentLeftInset_, 24.0f) : 24.0f;
			const float availableWidth = viewport_.right - viewport_.left - inset - 24.0f;
			const bool fixedLeft = !singleColumn_ && fixedLeftWidth_ > 0.0f;
			const bool twoColumn = !singleColumn_ && (fixedLeft || availableWidth >= 420.0f);
			const float top = viewport_.top + 24.0f;
			const float bottom = viewport_.bottom - 24.0f;
			const float cardWidth = fixedLeft
				? fixedLeftWidth_
				: (std::min)(detail::kCardWidth, twoColumn ? (availableWidth - gap) * 0.5f : (std::max)(300.0f, availableWidth));
			const D2D1_RECT_F leftCardBounds = D2D1::RectF(viewport_.left + 24.0f, top, viewport_.left + 24.0f + cardWidth, bottom);
			const D2D1_RECT_F rightCardBounds = twoColumn
				? D2D1::RectF(leftCardBounds.right + gap, top, fixedLeft ? viewport_.right - 24.0f : leftCardBounds.right + gap + cardWidth, bottom)
				: D2D1::RectF(viewport_.left + inset, top, viewport_.right - 24.0f, bottom);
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
			// 聚焦路径不止"鼠标点击"一条（Tab、程序设置焦点也一样），
			// 所以 IME 窗口在这里统一绑定，别只挂在 WM_LBUTTONDOWN 上。
			if (auto* textInput = dynamic_cast<TextInput*>(focused_); textInput) {
				// 顺序很重要：先注入 sink，再绑窗口触发插入符发布。
				// 反过来的话第一次发布没有接收方（全局已经删了），宿主拿到的位置就是空的。
				textInput->SetImeCaretSink([this](const ImeCaretRect& rect) { imeCaret_ = rect; });
				if (hwnd_) {
					textInput->BindImeWindow(hwnd_);
				}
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
		bool showCacheDiagnostics_ = true;
		bool hasOpenPopup_ = false;
		HWND hwnd_ = nullptr;
		ImeCaretRect imeCaret_;
		bool singleColumn_ = false;
		float contentLeftInset_ = 24.0f;
		float fixedLeftWidth_ = 0.0f;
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



} // namespace fusion::ui