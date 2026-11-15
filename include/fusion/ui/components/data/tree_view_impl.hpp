#ifndef FUSION_UI_COMPONENTS_DATA_TREE_VIEW_IMPL_HPP
#define FUSION_UI_COMPONENTS_DATA_TREE_VIEW_IMPL_HPP

// TreeView 实现（由 ui/components/data/tree_view.hpp 末尾包含；不要单独 include）。
// R25：每节点独立进度槽（无固定槽上限）、可组合 Row、复选可点；
// R24：滚动条统一由 detail::UnifiedScrollBar 管理（不自绘 thumb）。

namespace fusion::ui::detail {

	inline double tree_now_ms() {
		using clock = std::chrono::steady_clock;
		return std::chrono::duration<double, std::milli>(clock::now().time_since_epoch()).count();
	}

	// R45 逐帧动画 trace（可选）：只有设了 FUSION_TREE_R45_TRACE 才打开。
	// 函数内静态对象 + 返回地址（R2），不 new 流对象；不给正常路径增加 IO。
	inline std::ofstream* TreeR45TraceStream() {
		static std::ofstream stream = [] {
			std::ofstream file;
			if (const wchar_t* path = _wgetenv(L"FUSION_TREE_R45_TRACE")) {
				if (path[0] != L'\0') {
					file.open(path, std::ios::binary | std::ios::out | std::ios::trunc);
				}
			}
			return file;
		}();
		return stream.is_open() ? &stream : nullptr;
	}

	// ------------------------------------------------------------------
	// 构造 / 动画槽
	// ------------------------------------------------------------------
	inline TreeView::TreeView(Options options, ComPtr<IDWriteTextFormat> format, ComPtr<IDWriteFactory> dwriteFactory,
		ComPtr<IDWriteTextFormat> iconFormat, ::ui::ThemeTokens tokens)
		: selectedId(std::wstring{}, [this]() { MarkContentChanged(); }),
		  selectedIds(std::vector<std::wstring>{}, [this]() { MarkContentChanged(); }),
		  checkedIds(std::vector<std::wstring>{}, [this]() { MarkContentChanged(); }),
		  multiSelect(options.multiSelect, [this]() { MarkContentChanged(); }),
		  options_(options),
		  format_(std::move(format)),
		  dwriteFactory_(std::move(dwriteFactory)),
		  iconFormat_(std::move(iconFormat)),
		  tokens_(tokens) {
		options_.rowHeight = (std::clamp)(options_.rowHeight, 16.0f, 64.0f);
		options_.indent = (std::clamp)(options_.indent, 8.0f, 48.0f);
		SetFixedRowHeight(options_.rowHeight);
		scrollbar_.Bind(this);
	}

	inline void TreeView::OnAttachAnimations() {
		for (size_t slot = 0; slot < kCrossfadeSlots; ++slot) {
			RegisterAnimationSlot(HoverSlotKey(slot), 0.0f);
			RegisterAnimationSlot(SelectionSlotKey(slot), 0.0f);
			RegisterAnimationSlot(ScrollSlotKey(slot), 0.0f);
		}
	}

	inline void TreeRowView::Render(ID2D1DeviceContext* context, const D2D1_RECT_F& rowRect) {
		if (owner_ != nullptr) {
			owner_->RenderRowView(context, BoundRow(), rowRect);
		}
	}

	// ------------------------------------------------------------------
	// 数据结构（R4：帧边界合并）
	// ------------------------------------------------------------------
	inline void TreeView::AddNode(std::wstring_view parentId, TreeNode node) {
		if (node.id.empty()) {
			structureOpsDropped_.fetch_add(1, std::memory_order_relaxed);
			return;
		}
		if (!frameStarted_.load(std::memory_order_acquire)) {
			(void)InsertNodeNow(parentId, std::move(node), false, 0);
			return;
		}
		StructureOp op;
		op.kind = OpKind::Add;
		op.parentId.assign(parentId);
		op.node = std::move(node);
		if (!structureQueue_.Push(std::move(op))) {
			structureOpsDropped_.fetch_add(1, std::memory_order_relaxed);
		}
	}

	inline void TreeView::RemoveNode(std::wstring_view id) {
		if (!frameStarted_.load(std::memory_order_acquire)) {
			RemoveNodeNow(std::wstring(id));
			return;
		}
		StructureOp op;
		op.kind = OpKind::Remove;
		op.id.assign(id);
		if (!structureQueue_.Push(std::move(op))) {
			structureOpsDropped_.fetch_add(1, std::memory_order_relaxed);
		}
	}

	inline void TreeView::Clear() {
		if (!frameStarted_.load(std::memory_order_acquire)) {
			ClearNow();
			return;
		}
		StructureOp op;
		op.kind = OpKind::Clear;
		if (!structureQueue_.Push(std::move(op))) {
			structureOpsDropped_.fetch_add(1, std::memory_order_relaxed);
		}
	}

	inline size_t TreeView::InsertNodeNow(std::wstring_view parentId, TreeNode node, bool expanded, uint8_t checked) {
		if (node.id.empty() || indexById_.contains(node.id)) {
			structureOpsDropped_.fetch_add(1, std::memory_order_relaxed);
			return kNoVirtualRow;
		}
		size_t parent = kNoVirtualRow;
		if (!parentId.empty()) {
			const auto found = indexById_.find(std::wstring(parentId));
			if (found != indexById_.end()) {
				parent = found->second;
			}
			else {
				structureOpsDropped_.fetch_add(1, std::memory_order_relaxed);
			}
		}
		NodeRecord record;
		record.id = std::move(node.id);
		record.text = std::move(node.text);
		record.parent = parent;
		record.depth = parent == kNoVirtualRow ? 0 : nodes_[parent].depth + 1;
		record.expanded = expanded;
		record.checked = checked;
		record.hasChildrenFlag = node.hasChildren;
		const size_t index = nodes_.size();
		nodes_.push_back(std::move(record));
		indexById_[nodes_.back().id] = index;
		if (parent == kNoVirtualRow) {
			roots_.push_back(index);
		}
		else {
			nodes_[parent].children.push_back(index);
			nodes_[parent].hasChildrenFlag = true;
		}
		flatDirty_ = true;
		return index;
	}

	inline void TreeView::RemoveNodeNow(const std::wstring& id) {
		const auto found = indexById_.find(id);
		if (found == indexById_.end()) {
			structureOpsDropped_.fetch_add(1, std::memory_order_relaxed);
			return;
		}
		const size_t root = found->second;
		std::unordered_set<size_t> removed;
		std::vector<size_t> stack{ root };
		while (!stack.empty()) {
			const size_t node = stack.back();
			stack.pop_back();
			if (!removed.insert(node).second) {
				continue;
			}
			for (const size_t child : nodes_[node].children) {
				stack.push_back(child);
			}
		}
		const std::wstring parentId = nodes_[root].parent == kNoVirtualRow
			? std::wstring{}
			: nodes_[nodes_[root].parent].id;
		const std::wstring previousSelected = CurrentSelectionId();
		const std::wstring previousAnchor = anchorNode_ == kNoVirtualRow ? std::wstring{} : nodes_[anchorNode_].id;
		std::vector<std::wstring> keepSelected;
		for (const size_t node : selectedSet_) {
			if (!removed.contains(node)) {
				keepSelected.push_back(nodes_[node].id);
			}
		}
		std::vector<std::wstring> keepChecked;
		for (const NodeRecord& node : nodes_) {
			if (node.checked == 1) {
				keepChecked.push_back(node.id);
			}
		}
		struct Snapshot {
			std::wstring id;
			std::wstring text;
			std::wstring parentId;
			bool hasChildren = false;
			bool expanded = false;
			uint8_t checked = 0;
		};
		std::vector<Snapshot> snapshots;
		snapshots.reserve(nodes_.size() - removed.size());
		for (size_t index = 0; index < nodes_.size(); ++index) {
			if (removed.contains(index)) {
				continue;
			}
			Snapshot snapshot;
			snapshot.id = nodes_[index].id;
			snapshot.text = nodes_[index].text;
			snapshot.parentId = nodes_[index].parent == kNoVirtualRow ? std::wstring{} : nodes_[nodes_[index].parent].id;
			snapshot.hasChildren = nodes_[index].hasChildrenFlag;
			snapshot.expanded = nodes_[index].expanded;
			snapshot.checked = nodes_[index].checked;
			snapshots.push_back(std::move(snapshot));
		}
		nodes_.clear();
		indexById_.clear();
		roots_.clear();
		flat_.clear();
		flatPos_.clear();
		layoutCache_.clear();
		rowSpecs_.clear();
		expandAnimations_.clear();
		for (const Snapshot& snapshot : snapshots) {
			TreeNode node;
			node.id = snapshot.id;
			node.text = snapshot.text;
			node.hasChildren = snapshot.hasChildren;
			(void)InsertNodeNow(snapshot.parentId, std::move(node), snapshot.expanded, snapshot.checked);
		}
		selectedSet_.clear();
		for (const std::wstring& selected : keepSelected) {
			const size_t node = FindNode(selected);
			if (node != kNoVirtualRow) {
				selectedSet_.insert(node);
			}
		}
		anchorNode_ = FindNode(previousAnchor);
		RebuildFlat();
		std::wstring nextSelected = previousSelected;
		if (FindNode(nextSelected) == kNoVirtualRow) {
			nextSelected = FindNode(parentId) != kNoVirtualRow ? parentId : std::wstring{};
		}
		for (const std::wstring& checked : keepChecked) {
			const size_t node = FindNode(checked);
			if (node != kNoVirtualRow) {
				nodes_[node].checked = 1;
			}
		}
		RefreshAllCheckedStates();
		ApplySelectionById(nextSelected, true);
		MarkContentChanged();
	}

	inline void TreeView::ClearNow() {
		nodes_.clear();
		indexById_.clear();
		roots_.clear();
		flat_.clear();
		flatPos_.clear();
		selectedSet_.clear();
		anchorNode_ = kNoVirtualRow;
		currentRow_ = 0;
		flatDirty_ = false;
		CancelAllExpandAnimations();
		layoutCache_.clear();
		rowSpecs_.clear();
		SetRowCount(0);
		SetScrollY(0.0f);
		lastPublishedSelectedId_.clear();
		lastPublishedSelectedIds_.clear();
		lastPublishedCheckedIds_.clear();
		selectedId = std::wstring{};
		selectedIds = std::vector<std::wstring>{};
		checkedIds = std::vector<std::wstring>{};
		MarkContentChanged();
	}

	inline void TreeView::ProcessQueuedOps() {
		StructureOp op;
		size_t applied = 0;
		while (structureQueue_.Pop(op)) {
			switch (op.kind) {
			case OpKind::Add:
				(void)InsertNodeNow(op.parentId, std::move(op.node), false, 0);
				break;
			case OpKind::Remove:
				RemoveNodeNow(op.id);
				break;
			case OpKind::Clear:
				ClearNow();
				break;
			}
			++applied;
		}
		structureOpsApplied_ += applied;
	}

	inline void TreeView::ApplyPendingStructureChanges() {
		if (!frameStarted_.load(std::memory_order_acquire)) {
			return;
		}
		ProcessQueuedOps();
		if (flatDirty_) {
			RebuildFlat();
		}
	}

	inline void TreeView::RebuildFlat() {
		flat_.clear();
		flatPos_.assign(nodes_.size(), kNoVirtualRow);
		std::vector<size_t> stack;
		stack.reserve(roots_.size());
		for (auto it = roots_.rbegin(); it != roots_.rend(); ++it) {
			stack.push_back(*it);
		}
		while (!stack.empty()) {
			const size_t node = stack.back();
			stack.pop_back();
			if (node >= nodes_.size() || flatPos_[node] != kNoVirtualRow) {
				continue;
			}
			flatPos_[node] = flat_.size();
			flat_.push_back(node);
			if (nodes_[node].expanded || nodes_[node].collapsing) {
				for (auto it = nodes_[node].children.rbegin(); it != nodes_[node].children.rend(); ++it) {
					stack.push_back(*it);
				}
			}
		}
		SetRowCount(flat_.size());
		if (currentRow_ >= flat_.size()) {
			currentRow_ = flat_.empty() ? 0 : flat_.size() - 1;
		}
		flatDirty_ = false;
	}

	inline void TreeView::RebuildIndexById() {
		indexById_.clear();
		indexById_.reserve(nodes_.size());
		for (size_t index = 0; index < nodes_.size(); ++index) {
			indexById_[nodes_[index].id] = index;
		}
	}

	// ------------------------------------------------------------------
	// 外部 Property → 内部状态（帧边界同步）
	// ------------------------------------------------------------------
	inline void TreeView::EnsureFrameState() {
		ApplyPendingStructureChanges();
		if (flatDirty_) {
			RebuildFlat();
		}
		SyncExternalProperties();
		UpdateAnimations();
	}

	inline void TreeView::SyncExternalProperties() {
		if (selectedIds.Get() != lastPublishedSelectedIds_) {
			ApplySelectedIdsFromProperty();
			return;
		}
		if (selectedId.Get() != lastPublishedSelectedId_) {
			ApplySelectedIdFromProperty();
		}
		if (checkedIds.Get() != lastPublishedCheckedIds_) {
			ApplyCheckedIdsFromProperty();
		}
	}

	inline void TreeView::PublishSelectionState(bool emit) {
		lastPublishedSelectedId_ = CurrentSelectionId();
		lastPublishedSelectedIds_ = SelectedIdList();
		lastPublishedCheckedIds_ = CheckedIdList();
		if (selectedId.Get() != lastPublishedSelectedId_) {
			selectedId = lastPublishedSelectedId_;
		}
		selectedIds = lastPublishedSelectedIds_;
		checkedIds = lastPublishedCheckedIds_;
		if (emit) {
			const std::wstring copy = lastPublishedSelectedId_;
			onSelectionChanged_.Emit(copy);
		}
	}

	inline void TreeView::ApplySelectedIdFromProperty() {
		ApplySelectionById(selectedId.Get(), true);
	}

	inline void TreeView::ApplySelectedIdsFromProperty() {
		const std::vector<std::wstring> ids = selectedIds.Get();
		selectedSet_.clear();
		anchorNode_ = kNoVirtualRow;
		for (const std::wstring& id : ids) {
			size_t node = FindNode(id);
			if (node == kNoVirtualRow) {
				continue;
			}
			for (size_t parent = nodes_[node].parent; parent != kNoVirtualRow; parent = nodes_[parent].parent) {
				nodes_[parent].expanded = true;
				nodes_[parent].collapsing = false;
			}
			selectedSet_.insert(node);
			if (anchorNode_ == kNoVirtualRow) {
				anchorNode_ = node;
			}
		}
		flatDirty_ = true;
		RebuildFlat();
		currentRow_ = anchorNode_ != kNoVirtualRow && flatPos_[anchorNode_] != kNoVirtualRow
			? flatPos_[anchorNode_] : 0;
		StartSelectionFade(currentRow_);
		EnsureRowVisible(currentRow_);
		PublishSelectionState(true);
		MarkContentChanged();
	}

	inline void TreeView::ApplyCheckedIdsFromProperty() {
		for (NodeRecord& node : nodes_) {
			node.checked = 0;
		}
		for (const std::wstring& id : checkedIds.Get()) {
			const size_t node = FindNode(id);
			if (node != kNoVirtualRow) {
				nodes_[node].checked = 1;
			}
		}
		RefreshAllCheckedStates();
		lastPublishedCheckedIds_ = CheckedIdList();
		MarkContentChanged();
	}

	inline void TreeView::ApplySelectionById(const std::wstring& id, bool emit) {
		if (id.empty()) {
			selectedSet_.clear();
			anchorNode_ = kNoVirtualRow;
			currentRow_ = 0;
			PublishSelectionState(emit);
			MarkContentChanged();
			return;
		}
		const size_t node = FindNode(id);
		if (node == kNoVirtualRow) {
			selectedSet_.clear();
			anchorNode_ = kNoVirtualRow;
			PublishSelectionState(emit);
			MarkContentChanged();
			return;
		}
		for (size_t parent = nodes_[node].parent; parent != kNoVirtualRow; parent = nodes_[parent].parent) {
			nodes_[parent].expanded = true;
			nodes_[parent].collapsing = false;
		}
		flatDirty_ = true;
		RebuildFlat();
		selectedSet_.clear();
		selectedSet_.insert(node);
		anchorNode_ = node;
		currentRow_ = flatPos_[node] != kNoVirtualRow ? flatPos_[node] : 0;
		StartSelectionFade(currentRow_);
		EnsureRowVisible(currentRow_);
		PublishSelectionState(emit);
		MarkContentChanged();
	}

	// ------------------------------------------------------------------
	// 选择 / 键盘
	// ------------------------------------------------------------------
	inline size_t TreeView::FindNode(std::wstring_view id) const {
		if (id.empty()) {
			return kNoVirtualRow;
		}
		const auto found = indexById_.find(std::wstring(id));
		return found == indexById_.end() ? kNoVirtualRow : found->second;
	}

	inline int TreeView::NodeDepth(std::wstring_view id) const {
		const size_t node = FindNode(id);
		return node == kNoVirtualRow ? -1 : nodes_[node].depth;
	}

	inline std::wstring TreeView::RowId(size_t row) const {
		return row < flat_.size() ? nodes_[flat_[row]].id : std::wstring{};
	}

	inline size_t TreeView::CurrentFlatRow() const {
		if (flat_.empty()) {
			return 0;
		}
		if (currentRow_ < flat_.size() && selectedSet_.contains(flat_[currentRow_])) {
			return currentRow_;
		}
		if (anchorNode_ != kNoVirtualRow && anchorNode_ < flatPos_.size() && flatPos_[anchorNode_] != kNoVirtualRow) {
			return flatPos_[anchorNode_];
		}
		return currentRow_ < flat_.size() ? currentRow_ : 0;
	}

	inline std::wstring TreeView::CurrentRowId() const {
		return RowId(CurrentFlatRow());
	}

	inline std::wstring TreeView::CurrentSelectionId() const {
		if (anchorNode_ != kNoVirtualRow && anchorNode_ < nodes_.size()
			&& selectedSet_.contains(anchorNode_)) {
			return nodes_[anchorNode_].id;
		}
		if (!selectedSet_.empty()) {
			for (const size_t node : flat_) {
				if (selectedSet_.contains(node)) {
					return nodes_[node].id;
				}
			}
		}
		return std::wstring{};
	}

	inline std::vector<std::wstring> TreeView::SelectedIdList() const {
		std::vector<std::wstring> ids;
		for (const size_t node : flat_) {
			if (selectedSet_.contains(node)) {
				ids.push_back(nodes_[node].id);
			}
		}
		return ids;
	}

	inline std::vector<std::wstring> TreeView::CheckedIdList() const {
		std::vector<std::wstring> ids;
		for (const NodeRecord& node : nodes_) {
			if (node.checked == 1) {
				ids.push_back(node.id);
			}
		}
		return ids;
	}

	inline void TreeView::selectRow(size_t row, const KeyModifiers& modifiers) {
		EnsureFrameState();
		if (row >= flat_.size()) {
			return;
		}
		const size_t node = flat_[row];
		const bool multi = multiSelect.Get();
		if (multi && modifiers.shift && anchorNode_ != kNoVirtualRow) {
			size_t anchorRow = flatPos_[anchorNode_];
			if (anchorRow == kNoVirtualRow) {
				anchorRow = row;
			}
			const size_t low = (std::min)(anchorRow, row);
			const size_t high = (std::max)(anchorRow, row);
			selectedSet_.clear();
			for (size_t cursor = low; cursor <= high; ++cursor) {
				selectedSet_.insert(flat_[cursor]);
			}
		}
		else if (multi && modifiers.ctrl) {
			if (selectedSet_.contains(node)) {
				selectedSet_.erase(node);
			}
			else {
				selectedSet_.insert(node);
			}
			anchorNode_ = node;
		}
		else {
			selectedSet_.clear();
			selectedSet_.insert(node);
			anchorNode_ = node;
		}
		currentRow_ = row;
		StartSelectionFade(row);
		EnsureRowVisible(row);
		PublishSelectionState(true);
		MarkContentChanged();
	}

	inline void TreeView::MoveCurrent(int delta, bool extend) {
		if (flat_.empty()) {
			return;
		}
		long target = static_cast<long>(CurrentFlatRow()) + static_cast<long>(delta);
		target = (std::clamp)(target, 0L, static_cast<long>(flat_.size()) - 1L);
		KeyModifiers modifiers;
		modifiers.shift = extend;
		selectRow(static_cast<size_t>(target), modifiers);
	}

	inline void TreeView::EnsureRowVisible(size_t row) {
		if (row >= flat_.size()) {
			return;
		}
		VirtualList::EnsureVisible(row, ViewportHeight());
		scrollbar_.ContentScrolled();
	}

	inline void TreeView::OnKeyDown(WPARAM key, const KeyModifiers& modifiers) {
		lastKey_ = static_cast<int>(key);
		EnsureFrameState();
		if (flat_.empty()) {
			return;
		}
		const size_t current = CurrentFlatRow();
		const size_t node = flat_[current];
		switch (key) {
		case VK_UP: MoveCurrent(-1, modifiers.shift); break;
		case VK_DOWN: MoveCurrent(1, modifiers.shift); break;
		case VK_LEFT:
			if (nodes_[node].expanded && !nodes_[node].collapsing && !nodes_[node].children.empty()) {
				collapse(nodes_[node].id);
			}
			else if (nodes_[node].parent != kNoVirtualRow) {
				selectRow(flatPos_[nodes_[node].parent], modifiers);
			}
			break;
		case VK_RIGHT:
			if ((!nodes_[node].expanded || nodes_[node].collapsing) && !nodes_[node].children.empty()) {
				expand(nodes_[node].id);
			}
			else if (!nodes_[node].children.empty()) {
				const size_t firstChild = nodes_[node].children.front();
				if (flatPos_[firstChild] != kNoVirtualRow) {
					selectRow(flatPos_[firstChild], modifiers);
				}
			}
			break;
		case VK_HOME: selectRow(0, KeyModifiers{}); break;
		case VK_END: selectRow(flat_.size() - 1, KeyModifiers{}); break;
		case VK_PRIOR: {
			const size_t page = (std::max)(1.0f, static_cast<float>(VisibleRowCountForTest()));
			MoveCurrent(-static_cast<int>(page), modifiers.shift);
			break;
		}
		case VK_NEXT: {
			const size_t page = (std::max)(1.0f, static_cast<float>(VisibleRowCountForTest()));
			MoveCurrent(static_cast<int>(page), modifiers.shift);
			break;
		}
		case VK_RETURN:
			if (!nodes_[node].children.empty()) {
				toggleExpand(nodes_[node].id);
			}
			selectRow(current, modifiers);
			break;
		case VK_SPACE:
			if (options_.checkable) {
				toggleCheck(nodes_[node].id);
			}
			else {
				toggleExpand(nodes_[node].id);
			}
			break;
		case VK_ESCAPE:
			if (nodes_[node].expanded && !nodes_[node].collapsing && !nodes_[node].children.empty()) {
				collapse(nodes_[node].id);
			}
			else {
				selectedSet_.clear();
				anchorNode_ = kNoVirtualRow;
				PublishSelectionState(true);
				MarkContentChanged();
			}
			break;
		default:
			break;
		}
		MarkContentChanged();
	}

	// ------------------------------------------------------------------
	// 指针 / 滚轮（R24：ScrollBar 优先）
	// ------------------------------------------------------------------
	inline void TreeView::OnHover(bool hovered) {
		UIComponent::OnHover(hovered);
		// R38：宿主 hover 必须传给 ScrollBar，否则条永远停在 opacity=0（不淡入）。
		scrollbar_.bounds = ScrollbarBounds();
		scrollbar_.SetHostHovered(hovered);
		if (!hovered) {
			SetHoverRow(kNoVirtualRow);
			scrollbar_.OnHover(false);
		}
	}

	inline void TreeView::OnPointerMove(D2D1_POINT_2F point) {
		EnsureFrameState();
		if (!Enabled() || !Visible()) {
			return;
		}
		scrollbar_.bounds = ScrollbarBounds();
		const D2D1_POINT_2F local = LocalPoint(point);
		if (scrollbar_.VisibleForTest() && scrollbar_.HitBar(local)) {
			scrollbar_.OnHover(true);
			scrollbar_.OnPointerMove(point);
			SetHoverRow(kNoVirtualRow);
			MarkContentChanged();
			return;
		}
		scrollbar_.OnHover(false);
		SetHoverRow(HitTestRowLocal(local));
	}

	inline void TreeView::OnPointerDown(D2D1_POINT_2F point) {
		UIComponent::OnPointerDown(point);
		if (!Enabled() || !Visible()) {
			return;
		}
		EnsureFrameState();
		scrollbar_.bounds = ScrollbarBounds();
		const D2D1_POINT_2F local = LocalPoint(point);
		if (scrollbar_.VisibleForTest() && scrollbar_.HitBar(local)) {
			scrollbar_.OnPointerDown(point);
			CapturePointer(ActivePointerId());
			MarkContentChanged();
			return;
		}
		const size_t row = HitTestRowLocal(local);
		if (row == kNoVirtualRow) {
			return;
		}
		const size_t node = flat_[row];
		if (RowHitCheckbox(row, local)) {
			toggleCheck(nodes_[node].id);
			return;
		}
		const RowSpec& spec = SpecForNode(node);
		const D2D1_RECT_F area = ContentRect();
		const RowGeometry geometry = GeometryForRow(row);
		const D2D1_RECT_F rowRect = D2D1::RectF(area.left, area.top + geometry.top, area.right,
			area.top + (std::max)(geometry.top + 1.0f, geometry.visibleBottom));
		const std::vector<D2D1_RECT_F> partRects = LayoutRowParts(node, spec, rowRect);
		for (size_t index = 0; index < spec.parts.size() && index < partRects.size(); ++index) {
			const RowPart& part = spec.parts[index];
			if (part.kind != RowPart::Kind::Custom || !part.onClick) {
				continue;
			}
			const D2D1_RECT_F& rect = partRects[index];
			if (local.x >= rect.left && local.x <= rect.right && local.y >= rect.top && local.y <= rect.bottom) {
				part.onClick();
				rowInlineClickId_ = part.id;
				MarkContentChanged();
				return;
			}
		}
		const double now = tree_now_ms();
		const bool doubleClick = node == lastClickNode_ && lastClickMs_ >= 0.0 && (now - lastClickMs_) < 450.0;
		lastClickNode_ = node;
		lastClickMs_ = now;
		const bool arrow = HitTestArrow(local, row);
		if ((arrow || doubleClick) && (!nodes_[node].children.empty() || nodes_[node].hasChildrenFlag)) {
			toggleExpand(nodes_[node].id);
		}
		selectRow(row, KeyModifiers{});
		MarkContentChanged();
	}

	inline void TreeView::OnPointerUp(D2D1_POINT_2F point) {
		scrollbar_.bounds = ScrollbarBounds();
		scrollbar_.OnPointerUp(point);
		ReleasePointer(ActivePointerId());
		UIComponent::OnPointerUp(point);
	}

	inline bool TreeView::OnMouseWheel(int delta, D2D1_POINT_2F point) {
		if (!ContainsPoint(point)) {
			return false;
		}
		EnsureFrameState();
		const float before = ScrollY();
		const float step = (std::max)(1.0f, options_.rowHeight) * 3.0f;
		VirtualList::ScrollBy(delta > 0 ? -step : step);
		const bool changed = std::fabs(ScrollY() - before) > 0.01f;
		if (changed) {
			scrollbar_.ContentScrolled();
			MarkContentChanged();
		}
		return changed;
	}

	// ------------------------------------------------------------------
	// 展开/收起动画（每节点一个槽，R25/R26）
	// ------------------------------------------------------------------
	inline std::wstring TreeView::ExpandSlotKeyForNode(size_t node) const {
		return L"treeExpandNode" + std::to_wstring(node);
	}

	inline const TreeView::ExpandAnimation* TreeView::FindActiveExpand(size_t node) const {
		const auto found = expandAnimations_.find(node);
		return found == expandAnimations_.end() ? nullptr : &found->second;
	}

	inline size_t TreeView::SubtreeRowCount(size_t flatRow) const {
		if (flatRow >= flat_.size()) {
			return 0;
		}
		const int depth = nodes_[flat_[flatRow]].depth;
		size_t end = flatRow + 1;
		while (end < flat_.size() && nodes_[flat_[end]].depth > depth) {
			++end;
		}
		return end - flatRow - 1;
	}

	inline float TreeView::ExpandProgressByNode(size_t node) const {
		if (node >= nodes_.size()) {
			return 0.0f;
		}
		const auto found = expandAnimations_.find(node);
		if (found != expandAnimations_.end()) {
			return (std::clamp)(AnimationSlotValue(found->second.key, found->second.target), 0.0f, 1.0f);
		}
		return nodes_[node].expanded && !nodes_[node].collapsing ? 1.0f : 0.0f;
	}

	inline float TreeView::ExpandProgress(std::wstring_view id) const {
		const size_t node = FindNode(id);
		return node == kNoVirtualRow ? 0.0f : ExpandProgressByNode(node);
	}

	inline void TreeView::StartExpandAnimation(size_t node, bool expanding) {
		if (node >= nodes_.size()) {
			return;
		}
		NodeRecord& record = nodes_[node];
		if (record.children.empty() && !record.hasChildrenFlag) {
			return;
		}
		const float target = expanding ? 1.0f : 0.0f;
		const auto existing = expandAnimations_.find(node);
		if (existing != expandAnimations_.end()) {
			existing->second.target = target;
			record.collapsing = !expanding;
			if (expanding) {
				record.expanded = true;
				record.collapsing = false;
				flatDirty_ = true;
				RebuildFlat();
			}
			AnimateSlot(existing->second.key, target, kExpandDurationSeconds);
			MarkContentChanged();
			return;
		}
		if (expanding) {
			if (record.expanded && !record.collapsing) {
				return;
			}
			record.expanded = true;
			record.collapsing = false;
			flatDirty_ = true;
			RebuildFlat();
		}
		else {
			if (!record.expanded || record.collapsing) {
				return;
			}
			record.collapsing = true;
		}
		ExpandAnimation animation;
		animation.node = node;
		// 槽复用：只有"当前槽值已不等于起点"时才需要换一个带代次的新槽（R25/R26）。
		// 例：expandAll/collapseAll 直接翻标志、取消动画后，旧槽值会停在 1/0；
		// 这时若沿用旧槽，UIAnimation 因 current==target 不会启动（表现为该节点瞬变）。
		const float from = expanding ? 0.0f : 1.0f;
		animation.key = ExpandSlotKeyForNode(node);
		if (std::fabs(AnimationSlotValue(animation.key, from) - from) > 0.001f) {
			animation.key += L"g" + std::to_wstring(++expandKeyGeneration_);
		}
		animation.target = target;
		const size_t flatRow = flatPos_[node];
		animation.subtreeRows = flatRow == kNoVirtualRow ? 0 : SubtreeRowCount(flatRow);
		animation.subtreeHeight = static_cast<float>(animation.subtreeRows) * RowHeightForRow(0);
		RegisterAnimationSlot(animation.key, from);
		expandAnimations_[node] = animation;
		AnimateSlot(animation.key, target, kExpandDurationSeconds);
		MarkContentChanged();
	}

	inline void TreeView::FinalizeExpandAnimation(ExpandAnimation& animation) {
		if (animation.node >= nodes_.size()) {
			return;
		}
		NodeRecord& record = nodes_[animation.node];
		if (animation.target >= 0.5f) {
			record.expanded = true;
			record.collapsing = false;
		}
		else {
			record.expanded = false;
			record.collapsing = false;
			flatDirty_ = true;
			RebuildFlat();
			if (anchorNode_ != kNoVirtualRow && flatPos_[anchorNode_] == kNoVirtualRow) {
				ApplySelectionById(record.id, true);
			}
			else if (!selectedSet_.empty()) {
				for (auto it = selectedSet_.begin(); it != selectedSet_.end();) {
					if (*it >= flatPos_.size() || flatPos_[*it] == kNoVirtualRow) {
						it = selectedSet_.erase(it);
					}
					else {
						++it;
					}
				}
			}
		}
		MarkContentChanged();
	}

	inline void TreeView::UpdateAnimations() {
		bool animating = false;
		for (auto it = expandAnimations_.begin(); it != expandAnimations_.end();) {
			ExpandAnimation& animation = it->second;
			if (animation.node >= nodes_.size()) {
				it = expandAnimations_.erase(it);
				continue;
			}
			const float value = AnimationSlotValue(animation.key, animation.target);
			if (std::ofstream* stream = TreeR45TraceStream()) {
				*stream << std::format("tree_anim node={} progress={:.4f} subtreeRows={} rowHeight={:.2f}\n",
					animation.node, value, animation.subtreeRows, RowHeightForRow(0));
				stream->flush();
			}
			const bool finished = animation.target >= 0.5f ? value >= 0.999f : value <= 0.001f;
			if (finished) {
				FinalizeExpandAnimation(animation);
				it = expandAnimations_.erase(it);
			}
			else {
				animating = true;
				++it;
			}
		}
		if (scrollAnimActive_ && scrollAnimSlot_ >= 0) {
			const float value = AnimationSlotValue(ScrollSlotKey(static_cast<size_t>(scrollAnimSlot_)), 0.0f);
			if (value >= 0.999f) {
				SetScrollY(scrollAnimTo_);
				scrollAnimActive_ = false;
				scrollAnimRetiring_ = true;
				AnimateSlot(ScrollSlotKey(static_cast<size_t>(scrollAnimSlot_)), 0.0f, 0.12);
				animating = true;
			}
			else {
				SetScrollY(scrollAnimFrom_ + (scrollAnimTo_ - scrollAnimFrom_) * value);
				animating = true;
			}
		}
		else if (scrollAnimRetiring_ && scrollAnimSlot_ >= 0) {
			const float value = AnimationSlotValue(ScrollSlotKey(static_cast<size_t>(scrollAnimSlot_)), 0.0f);
			if (value <= 0.01f) {
				scrollSlotFree_[static_cast<size_t>(scrollAnimSlot_)] = true;
				scrollAnimSlot_ = -1;
				scrollAnimRetiring_ = false;
			}
			else {
				animating = true;
			}
		}
		if (animating) {
			MarkCacheDirty();
		}
	}

	inline void TreeView::CancelAllExpandAnimations() {
		expandAnimations_.clear();
	}

	inline void TreeView::expand(std::wstring_view id) {
		EnsureFrameState();
		const size_t node = FindNode(id);
		if (node != kNoVirtualRow) {
			StartExpandAnimation(node, true);
		}
	}

	inline void TreeView::collapse(std::wstring_view id) {
		EnsureFrameState();
		const size_t node = FindNode(id);
		if (node != kNoVirtualRow) {
			StartExpandAnimation(node, false);
		}
	}

	inline void TreeView::toggleExpand(std::wstring_view id) {
		EnsureFrameState();
		const size_t node = FindNode(id);
		if (node == kNoVirtualRow) {
			return;
		}
		const bool expanding = !nodes_[node].expanded || nodes_[node].collapsing;
		StartExpandAnimation(node, expanding);
	}

	inline void TreeView::expandAll() {
		EnsureFrameState();
		CancelAllExpandAnimations();
		for (NodeRecord& node : nodes_) {
			node.expanded = true;
			node.collapsing = false;
		}
		flatDirty_ = true;
		RebuildFlat();
		MarkContentChanged();
	}

	inline void TreeView::collapseAll() {
		EnsureFrameState();
		CancelAllExpandAnimations();
		for (NodeRecord& node : nodes_) {
			node.expanded = false;
			node.collapsing = false;
		}
		flatDirty_ = true;
		RebuildFlat();
		if (anchorNode_ != kNoVirtualRow && flatPos_[anchorNode_] == kNoVirtualRow) {
			ApplySelectionById(roots_.empty() ? std::wstring{} : nodes_[roots_.front()].id, true);
		}
		else if (!selectedSet_.empty()) {
			for (auto it = selectedSet_.begin(); it != selectedSet_.end();) {
				if (*it >= flatPos_.size() || flatPos_[*it] == kNoVirtualRow) {
					it = selectedSet_.erase(it);
				}
				else {
					++it;
				}
			}
			PublishSelectionState(false);
		}
		SetScrollY(0.0f);
		MarkContentChanged();
	}

	inline bool TreeView::IsExpanded(std::wstring_view id) const {
		const size_t node = FindNode(id);
		if (node == kNoVirtualRow) {
			return false;
		}
		const ExpandAnimation* animation = FindActiveExpand(node);
		if (animation != nullptr) {
			return animation->target >= 0.5f;
		}
		return nodes_[node].expanded && !nodes_[node].collapsing;
	}

	// ------------------------------------------------------------------
	// 悬停/选中交叉淡入淡出
	// ------------------------------------------------------------------
	inline float TreeView::HoverAlpha(size_t row) const {
		float alpha = 0.0f;
		for (size_t slot = 0; slot < kCrossfadeSlots; ++slot) {
			if (hoverRow_[slot] == row) {
				alpha += AnimationSlotValue(HoverSlotKey(slot), 0.0f);
			}
		}
		return (std::clamp)(alpha, 0.0f, 1.0f);
	}

	inline float TreeView::SelectionAlpha(size_t row) const {
		float alpha = 0.0f;
		if (row < flat_.size() && selectedSet_.contains(flat_[row])) {
			const size_t activeRow = selectRow_[selectActiveSlot_];
			if (activeRow != row) {
				alpha = 1.0f;
			}
		}
		for (size_t slot = 0; slot < kCrossfadeSlots; ++slot) {
			if (selectRow_[slot] == row) {
				alpha = (std::max)(alpha, AnimationSlotValue(SelectionSlotKey(slot), 0.0f));
			}
		}
		return (std::clamp)(alpha, 0.0f, 1.0f);
	}

	inline void TreeView::SetHoverRow(size_t row) {
		if (row == hoverRow_[hoverActiveSlot_]) {
			return;
		}
		const size_t previous = hoverActiveSlot_;
		const size_t next = 1 - previous;
		hoverRow_[next] = row;
		hoverActiveSlot_ = next;
		AnimateSlot(HoverSlotKey(previous), 0.0f, 0.10);
		AnimateSlot(HoverSlotKey(next), row == kNoVirtualRow ? 0.0f : 1.0f, 0.10);
		MarkContentChanged();
	}

	inline void TreeView::StartSelectionFade(size_t row) {
		if (row == selectRow_[selectActiveSlot_]) {
			return;
		}
		const size_t previous = selectActiveSlot_;
		const size_t next = 1 - previous;
		selectRow_[next] = row;
		selectActiveSlot_ = next;
		AnimateSlot(SelectionSlotKey(previous), 0.0f, 0.12);
		AnimateSlot(SelectionSlotKey(next), 1.0f, 0.12);
	}

	// ------------------------------------------------------------------
	// 滚动动画（ScrollToIndex 150–250ms）
	// ------------------------------------------------------------------
	inline void TreeView::scrollToRowAnimated(size_t row, bool alignTop) {
		EnsureFrameState();
		if (row >= flat_.size()) {
			return;
		}
		const float viewport = ViewportHeight();
		float target = 0.0f;
		if (alignTop) {
			target = VirtualList::RowTop(row);
		}
		else {
			const float top = VirtualList::RowTop(row);
			const float bottom = top + RowHeightForRow(row);
			if (top < ScrollY()) {
				target = top;
			}
			else if (bottom > ScrollY() + viewport) {
				target = bottom - viewport;
			}
			else {
				return;
			}
		}
		target = (std::clamp)(target, 0.0f, MaxScrollY(viewport));
		if (scrollAnimActive_) {
			SetScrollY(scrollAnimTo_);
			scrollAnimActive_ = false;
			scrollAnimRetiring_ = false;
		}
		int slot = -1;
		for (size_t index = 0; index < scrollSlotFree_.size(); ++index) {
			if (scrollSlotFree_[index]) {
				slot = static_cast<int>(index);
				break;
			}
		}
		if (slot < 0) {
			SetScrollY(target);
			MarkContentChanged();
			return;
		}
		scrollSlotFree_[static_cast<size_t>(slot)] = false;
		scrollAnimSlot_ = slot;
		scrollAnimFrom_ = ScrollY();
		scrollAnimTo_ = target;
		scrollAnimActive_ = true;
		AnimateSlot(ScrollSlotKey(static_cast<size_t>(slot)), 1.0f, 0.20);
		MarkContentChanged();
	}

	inline float TreeView::ScrollAnimationProgress() const {
		if (scrollAnimSlot_ < 0 || (!scrollAnimActive_ && !scrollAnimRetiring_)) {
			return 0.0f;
		}
		return AnimationSlotValue(ScrollSlotKey(static_cast<size_t>(scrollAnimSlot_)), 0.0f);
	}

	// ------------------------------------------------------------------
	// 复选（三态）
	// ------------------------------------------------------------------
	inline void TreeView::SetSubtreeChecked(size_t node, uint8_t state) {
		if (node >= nodes_.size()) {
			return;
		}
		std::vector<size_t> stack{ node };
		while (!stack.empty()) {
			const size_t current = stack.back();
			stack.pop_back();
			nodes_[current].checked = state;
			for (const size_t child : nodes_[current].children) {
				stack.push_back(child);
			}
		}
	}

	inline void TreeView::RefreshCheckedState(size_t node) {
		for (size_t parent = nodes_[node].parent; parent != kNoVirtualRow; parent = nodes_[parent].parent) {
			bool all = true;
			bool none = true;
			for (const size_t child : nodes_[parent].children) {
				const uint8_t state = nodes_[child].checked;
				if (state != 1) {
					all = false;
				}
				if (state != 0) {
					none = false;
				}
			}
			nodes_[parent].checked = all ? 1 : (none ? 0 : 2);
		}
	}

	inline void TreeView::RefreshAllCheckedStates() {
		for (size_t index = nodes_.size(); index-- > 0;) {
			NodeRecord& node = nodes_[index];
			if (node.children.empty()) {
				continue;
			}
			bool all = true;
			bool none = true;
			for (const size_t child : node.children) {
				const uint8_t state = nodes_[child].checked;
				if (state != 1) {
					all = false;
				}
				if (state != 0) {
					none = false;
				}
			}
			node.checked = all ? 1 : (none ? 0 : 2);
		}
	}

	inline void TreeView::toggleCheck(std::wstring_view id) {
		EnsureFrameState();
		const size_t node = FindNode(id);
		if (node == kNoVirtualRow || !options_.checkable) {
			return;
		}
		const uint8_t next = nodes_[node].checked == 1 ? 0 : 1;
		SetSubtreeChecked(node, next);
		RefreshAllCheckedStates();
		PublishSelectionState(false);
		MarkContentChanged();
		++checkedCallbacks_;
		const std::wstring copy = nodes_[node].id;
		onCheckedChanged_.Emit(copy, next == 1);
	}

	// ------------------------------------------------------------------
	// 几何（滚动 + 展开动画 + 命中同帧）
	// ------------------------------------------------------------------
	inline TreeView::RowGeometry TreeView::GeometryForRow(size_t row) const {
		RowGeometry geometry;
		geometry.top = static_cast<float>(VirtualList::RowTop(row)) - ScrollY();
		const float height = RowHeightForRow(row);
		geometry.visibleBottom = geometry.top + height;
		geometry.clipped = false;
		for (const auto& [node, animation] : expandAnimations_) {
			if (node >= flatPos_.size()) {
				continue;
			}
			const size_t parentRow = flatPos_[node];
			if (parentRow == kNoVirtualRow) {
				continue;
			}
			const float progress = (std::clamp)(AnimationSlotValue(animation.key, animation.target), 0.0f, 1.0f);
			const size_t childStart = parentRow + 1;
			const size_t childEnd = childStart + animation.subtreeRows;
			if (row >= childStart && row < childEnd) {
				const float parentBottom = static_cast<float>(VirtualList::RowTop(parentRow)) - ScrollY()
					+ RowHeightForRow(parentRow);
				const float reveal = parentBottom + progress * animation.subtreeHeight;
				if (reveal < geometry.visibleBottom) {
					geometry.visibleBottom = reveal;
					geometry.clipped = true;
				}
			}
			else if (row >= childEnd) {
				const float shift = (1.0f - progress) * animation.subtreeHeight;
				geometry.top -= shift;
				geometry.visibleBottom -= shift;
			}
		}
		if (geometry.visibleBottom < geometry.top) {
			geometry.visibleBottom = geometry.top;
			geometry.clipped = true;
		}
		return geometry;
	}

	inline float TreeView::RowTopInView(size_t row) const {
		return GeometryForRow(row).top;
	}

	inline float TreeView::RowTopForTest(size_t row) {
		EnsureFrameState();
		return ContentRect().top + GeometryForRow(row).top;
	}

	inline size_t TreeView::HitTestRowLocal(D2D1_POINT_2F local) {
		const D2D1_RECT_F area = ContentRect();
		if (local.x < area.left || local.x > area.right || local.y < area.top || local.y > area.bottom) {
			return kNoVirtualRow;
		}
		scrollbar_.bounds = ScrollbarBounds();
		if (scrollbar_.VisibleForTest() && scrollbar_.HitBar(local)) {
			return kNoVirtualRow;
		}
		const float contentY = local.y - area.top;
		(void)BindWindow(area.bottom - area.top);
		for (const WindowRow& row : Window()) {
			if (row.row >= flat_.size()) {
				continue;
			}
			const RowGeometry geometry = GeometryForRow(row.row);
			if (contentY >= geometry.top && contentY < geometry.visibleBottom) {
				return row.row;
			}
		}
		return kNoVirtualRow;
	}

	inline size_t TreeView::RowFromClientPoint(D2D1_POINT_2F point) {
		EnsureFrameState();
		return HitTestRowLocal(LocalPoint(point));
	}

	inline std::wstring TreeView::HitTestRowId(D2D1_POINT_2F point) {
		return RowId(RowFromClientPoint(point));
	}

	inline size_t TreeView::RowIndexOf(std::wstring_view id) const {
		const size_t node = FindNode(id);
		return node != kNoVirtualRow && node < flatPos_.size() ? flatPos_[node] : kNoVirtualRow;
	}

	inline size_t TreeView::RowAtClientY(float y) {
		const D2D1_RECT_F area = ContentRect();
		return RowFromClientPoint(D2D1::Point2F(area.left + 12.0f, y));
	}

	inline bool TreeView::HitTestArrow(D2D1_POINT_2F local, size_t row) const {
		if (row >= flat_.size()) {
			return false;
		}
		const NodeRecord& node = nodes_[flat_[row]];
		if (node.children.empty() && !node.hasChildrenFlag) {
			return false;
		}
		const float x = ContentRect().left + 6.0f + static_cast<float>(node.depth) * options_.indent;
		return local.x >= x - 2.0f && local.x <= x + 16.0f;
	}

	// ------------------------------------------------------------------
	// 行内容（R25：可组合 Row）
	// ------------------------------------------------------------------
	inline IDWriteTextLayout* TreeView::TextLayoutFor(size_t node, size_t part, const std::wstring& text,
		float width, float height) {
		if (!dwriteFactory_ || !format_) {
			return nullptr;
		}
		(void)node;
		// R16/R21：layout 只由"文本 + 槽宽 + 槽高 + part 序"决定，**与节点号无关**。
		// 1M 行里大量行文本相同（如 "row"）时复用同一份 layout，避免每帧为每个新行
		// 新建 DWrite 排版对象（Debug 下会把滚动帧 CPU 推过 3ms）。
		std::uint32_t widthBits = 0;
		std::memcpy(&widthBits, &width, sizeof(widthBits));
		const std::uint64_t key = (static_cast<std::uint64_t>(std::hash<std::wstring>{}(text)) << 16)
			^ (static_cast<std::uint64_t>(widthBits) << 32)
			^ (static_cast<std::uint64_t>(part & 0xFFu) << 8)
			^ static_cast<std::uint64_t>(std::llround(height * 4.0f));
		const auto found = textLayouts_.find(key);
		if (found != textLayouts_.end()) {
			return found->second.Get();
		}
		if (textLayouts_.size() > 512) {
			textLayouts_.clear();
		}
		ComPtr<IDWriteTextLayout> layout;
		if (FAILED(dwriteFactory_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
			format_.Get(), width, height, &layout)) || !layout) {
			return nullptr;
		}
		layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
		DWRITE_TRIMMING trimming{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
		ComPtr<IDWriteInlineObject> ellipsis;
		if (SUCCEEDED(dwriteFactory_->CreateEllipsisTrimmingSign(format_.Get(), &ellipsis)) && ellipsis) {
			layout->SetTrimming(&trimming, ellipsis.Get());
		}
		const auto inserted = textLayouts_.emplace(key, std::move(layout));
		return inserted.first->second.Get();
	}

	inline D2D1_RECT_F TreeView::ScrollbarBounds() const {
		return D2D1::RectF(bounds_.right - 14.0f, bounds_.top + 1.0f, bounds_.right - 1.0f, bounds_.bottom - 1.0f);
	}

	// R45：chevron 是**一个**文本 layout（▸），每帧只换旋转角度（0° 收起 → 90° 展开），
	// 与高度动画共用同一条进度曲线；不新建控件、不每帧重建排版。
	inline IDWriteTextLayout* TreeView::ChevronLayout() {
		if (chevronLayout_ || !dwriteFactory_ || !format_) {
			return chevronLayout_.Get();
		}
		constexpr wchar_t kChevronGlyph[] = L"\u25B8";
		if (FAILED(dwriteFactory_->CreateTextLayout(kChevronGlyph, 1, format_.Get(), 16.0f,
			options_.rowHeight, &chevronLayout_)) || !chevronLayout_) {
			return nullptr;
		}
		chevronLayout_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
		chevronLayout_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
		return chevronLayout_.Get();
	}

	inline D2D1_RECT_F TreeView::RowCheckboxRect(size_t row) const {
		const D2D1_RECT_F area = ContentRect();
		const size_t nodeIndex = row < flat_.size() ? flat_[row] : kNoVirtualRow;
		if (nodeIndex == kNoVirtualRow) {
			return D2D1::RectF();
		}
		const RowGeometry geometry = GeometryForRow(row);
		const float x = area.left + 6.0f + static_cast<float>(nodes_[nodeIndex].depth) * options_.indent + 16.0f;
		const float centerY = area.top + geometry.top + RowHeightForRow(row) * 0.5f;
		return D2D1::RectF(x, centerY - 10.0f, x + 20.0f, centerY + 10.0f);
	}

	inline bool TreeView::RowHitCheckbox(size_t row, D2D1_POINT_2F local) const {
		if (!options_.checkable) {
			return false;
		}
		const D2D1_RECT_F box = RowCheckboxRect(row);
		return local.x >= box.left && local.x <= box.right && local.y >= box.top && local.y <= box.bottom;
	}

	inline const RowSpec& TreeView::SpecForNode(size_t node) {
		static RowSpec defaultSpec;
		if (rowFactory_) {
			rowSpecs_[node] = rowFactory_(TreeNode{ .id = nodes_[node].id, .text = nodes_[node].text,
				.hasChildren = !nodes_[node].children.empty() || nodes_[node].hasChildrenFlag });
			return rowSpecs_[node];
		}
		defaultSpec.parts.clear();
		defaultSpec.parts.push_back(RowPart{ .kind = RowPart::Kind::Text, .text = nodes_[node].text });
		return defaultSpec;
	}

	inline std::vector<D2D1_RECT_F> TreeView::LayoutRowParts(size_t node, const RowSpec& spec,
		const D2D1_RECT_F& rowRect) const {
		std::vector<D2D1_RECT_F> rects;
		const NodeRecord& record = nodes_[node];
		float x = rowRect.left + 6.0f + static_cast<float>(record.depth) * options_.indent;
		// R28：箭头槽位**始终**保留（叶子行也留 16DIP），否则可勾选的叶子行文本会
		// 从复选框底下开始画（"b504" 的 5 被复选框压住）。
		x += 16.0f;
		if (options_.checkable) {
			x += 24.0f;
		}
		const float right = rowRect.right - 8.0f;
		const float gap = spec.gap;
		float fixed = 0.0f;
		for (const RowPart& part : spec.parts) {
			if (part.kind == RowPart::Kind::Text) {
				continue;
			}
			float width = part.width;
			if (width <= 0.0f) {
				switch (part.kind) {
				case RowPart::Kind::Icon: width = 20.0f; break;
				case RowPart::Kind::Badge: width = static_cast<float>(part.text.size()) * 7.0f + 16.0f; break;
				case RowPart::Kind::Checkbox: width = 20.0f; break;
				case RowPart::Kind::Custom: width = 72.0f; break;
				default: width = 0.0f; break;
				}
			}
			fixed += width;
		}
		if (spec.parts.size() > 1) {
			fixed += gap * static_cast<float>(spec.parts.size() - 1);
		}
		const float remaining = (std::max)(0.0f, right - x - fixed);
		size_t textCount = 0;
		for (const RowPart& part : spec.parts) {
			if (part.kind == RowPart::Kind::Text) {
				++textCount;
			}
		}
		const float textWidth = textCount > 0 ? remaining / static_cast<float>(textCount) : 0.0f;
		for (const RowPart& part : spec.parts) {
			float width = part.width;
			if (part.kind == RowPart::Kind::Text) {
				width = textWidth;
			}
			else if (width <= 0.0f) {
				switch (part.kind) {
				case RowPart::Kind::Icon: width = 20.0f; break;
				case RowPart::Kind::Badge: width = static_cast<float>(part.text.size()) * 7.0f + 16.0f; break;
				case RowPart::Kind::Checkbox: width = 20.0f; break;
				case RowPart::Kind::Custom: width = 72.0f; break;
				default: width = 0.0f; break;
				}
			}
			rects.push_back(D2D1::RectF(x, rowRect.top, x + width, rowRect.bottom));
			x += width + gap;
		}
		return rects;
	}

	// R28 验收探针：真实行槽位 + trimming 读数（与 RenderRowView 同一套几何）。
	inline float TreeView::MeasureTextNaturalWidth(const std::wstring& text) const {
		if (!dwriteFactory_ || !format_ || text.empty()) {
			return 0.0f;
		}
		ComPtr<IDWriteTextLayout> layout;
		if (FAILED(dwriteFactory_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
			format_.Get(), 100000.0f, 64.0f, &layout)) || !layout) {
			return 0.0f;
		}
		DWRITE_TEXT_METRICS metrics{};
		if (FAILED(layout->GetMetrics(&metrics))) {
			return 0.0f;
		}
		return metrics.widthIncludingTrailingWhitespace;
	}

	inline TreeView::RowLayoutProbe TreeView::ProbeRowLayout(size_t row) {
		RowLayoutProbe probe;
		EnsureFrameState();
		if (row >= flat_.size()) {
			return probe;
		}
		const size_t nodeIndex = flat_[row];
		const NodeRecord& node = nodes_[nodeIndex];
		const D2D1_RECT_F area = ContentRect();
		const RowGeometry geometry = GeometryForRow(row);
		const D2D1_RECT_F rowRect = D2D1::RectF(area.left, area.top + geometry.top, area.right,
			area.top + (std::max)(geometry.top + 1.0f, geometry.visibleBottom));
		probe.row = row;
		probe.depth = node.depth;
		probe.rowRect = rowRect;
		probe.rowHeight = rowRect.bottom - rowRect.top;
		probe.indent = static_cast<float>(node.depth) * options_.indent;
		const float slotX = rowRect.left + 6.0f + probe.indent;
		if (!node.children.empty() || node.hasChildrenFlag) {
			probe.hasArrow = true;
			probe.arrow = D2D1::RectF(slotX, rowRect.top, slotX + 16.0f, rowRect.bottom);
		}
		if (options_.checkable) {
			probe.hasCheckbox = true;
			probe.checkbox = RowCheckboxRect(row);
		}
		const RowSpec& spec = SpecForNode(nodeIndex);
		const std::vector<D2D1_RECT_F> rects = LayoutRowParts(nodeIndex, spec, rowRect);
		bool textSeen = false;
		for (size_t index = 0; index < spec.parts.size() && index < rects.size(); ++index) {
			probe.parts.push_back(RowPartRect{
				static_cast<int>(spec.parts[index].kind), spec.parts[index].id, rects[index] });
			if (spec.parts[index].kind != RowPart::Kind::Text || textSeen) {
				continue;
			}
			textSeen = true;
			const float width = (std::max)(1.0f, rects[index].right - rects[index].left);
			probe.textWidth = rects[index].right - rects[index].left;
			probe.textNaturalWidth = MeasureTextNaturalWidth(spec.parts[index].text);
			IDWriteTextLayout* layout = TextLayoutFor(nodeIndex, index, spec.parts[index].text,
				width, RowHeightForRow(row));
			if (layout == nullptr) {
				continue;
			}
			DWRITE_TRIMMING trimming{};
			ComPtr<IDWriteInlineObject> sign;
			if (SUCCEEDED(layout->GetTrimming(&trimming, &sign))) {
				probe.textTrimming = trimming.granularity == DWRITE_TRIMMING_GRANULARITY_CHARACTER
					|| trimming.granularity == DWRITE_TRIMMING_GRANULARITY_WORD;
				probe.textEllipsisSign = sign != nullptr;
			}
			DWRITE_TEXT_METRICS metrics{};
			if (SUCCEEDED(layout->GetMetrics(&metrics))) {
				probe.textLaidOutWidth = metrics.width;
			}
		}
		return probe;
	}

	inline TreeView::RowWindowStats TreeView::ProbeRowWindow() {
		RowWindowStats stats;
		EnsureFrameState();
		const D2D1_RECT_F area = ContentRect();
		const float viewport = (std::max)(1.0f, area.bottom - area.top);
		const auto window = BindWindow(viewport);
		stats.bound = window.size();
		stats.visible = VisibleRowCount(viewport);
		if (!window.empty()) {
			stats.first = window.front().row;
			stats.last = window.back().row;
		}
		for (const WindowRow& row : window) {
			if (row.row >= flat_.size() || RowHeightForRow(row.row) <= 0.01f) {
				++stats.empty;
				continue;
			}
			const RowGeometry geometry = GeometryForRow(row.row);
			if (geometry.top < viewport && geometry.visibleBottom > 0.01f) {
				++stats.rendered;
			}
		}
		return stats;
	}

	// ------------------------------------------------------------------
	// 绘制
	// ------------------------------------------------------------------
	inline void TreeView::DrawRowBackground(ID2D1DeviceContext* context, const D2D1_RECT_F& rowRect, size_t row) {
		// R45：选中行 accent **撑满行宽**（左右到 rowRect 边界），圆角取 theme radiusMd（默认 6）。
		const float top = rowRect.top + 1.0f;
		const float bottom = (std::max)(top + 1.0f, rowRect.bottom - 1.0f);
		const D2D1_RECT_F background = D2D1::RectF(rowRect.left, top, rowRect.right, bottom);
		const float radius = tokens_.radiusMd;
		const float selected = SelectionAlpha(row);
		if (selected > 0.002f) {
			auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.accent, selected);
			if (brush != nullptr) {
				context->FillRoundedRectangle(
					D2D1::RoundedRect(background, radius, radius), brush);
			}
		}
		const float hover = HoverAlpha(row);
		if (hover > 0.002f) {
			auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.muted, hover * 0.85f);
			if (brush != nullptr) {
				context->FillRoundedRectangle(
					D2D1::RoundedRect(background, radius, radius), brush);
			}
		}
	}

	inline void TreeView::DrawFocusRing(ID2D1DeviceContext* context, const D2D1_RECT_F& area) {
		// R45：gallery 左栏等宿主可显式关掉外圈焦点环；其它控件仍保留自己的 focus-visible 环。
		if (!focusRing) {
			return;
		}
		const float progress = FocusProgress();
		if (progress <= 0.01f) {
			return;
		}
		auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, tokens_.ring, 0.9f * progress);
		if (brush == nullptr) {
			return;
		}
		const float inset = 1.5f;
		context->DrawRoundedRectangle(
			D2D1::RoundedRect(
				D2D1::RectF(area.left + inset, area.top + inset, area.right - inset, area.bottom - inset),
				tokens_.radiusMd, tokens_.radiusMd),
			brush, 1.5f);
	}

	inline void TreeView::RenderRowView(ID2D1DeviceContext* context, size_t row, const D2D1_RECT_F& rowRect) {
		if (context == nullptr || row >= flat_.size()) {
			return;
		}
		const size_t nodeIndex = flat_[row];
		const NodeRecord& node = nodes_[nodeIndex];
		DrawRowBackground(context, rowRect, row);
		const float centerY = (rowRect.top + rowRect.bottom) * 0.5f;
		const float x0 = rowRect.left + 6.0f + static_cast<float>(node.depth) * options_.indent;
		const bool hasChildren = !node.children.empty() || node.hasChildrenFlag;
		if (hasChildren) {
			auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.mutedForeground, 0.9f);
			IDWriteTextLayout* chevron = ChevronLayout();
			if (brush != nullptr && chevron != nullptr) {
				// R45：chevron 连续 90° 旋转（0° 收起 → 90° 展开），进度与高度动画同源；
				// 命中槽（16DIP）不变，符号绕槽中心旋转，不换控件。
				const float angle = 90.0f * ExpandProgressByNode(nodeIndex);
				const D2D1_POINT_2F center = D2D1::Point2F(
					x0 + 8.0f, rowRect.top + RowHeightForRow(row) * 0.5f);
				D2D1_MATRIX_3X2_F previous{};
				context->GetTransform(&previous);
				const D2D1_MATRIX_3X2_F rotation = D2D1::Matrix3x2F::Rotation(angle, center);
				context->SetTransform(rotation * previous);
				context->DrawTextLayout(D2D1::Point2F(x0, rowRect.top), chevron, brush);
				context->SetTransform(previous);
			}
		}
		if (options_.checkable) {
			const D2D1_RECT_F hit = RowCheckboxRect(row);
			const D2D1_RECT_F box = D2D1::RectF(hit.left + 2.0f, hit.top + 2.0f, hit.right - 2.0f, hit.bottom - 2.0f);
			if (node.checked == 1) {
				auto* fillBrush = PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.primary, 1.0f);
				if (fillBrush != nullptr) {
					context->FillRoundedRectangle(D2D1::RoundedRect(box, 3.0f, 3.0f), fillBrush);
				}
				auto* glyphBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.primaryForeground, 1.0f);
				if (glyphBrush != nullptr) {
					context->DrawLine(D2D1::Point2F(box.left + 3.0f, centerY),
						D2D1::Point2F(box.left + 6.0f, centerY + 3.0f), glyphBrush, 1.6f);
					context->DrawLine(D2D1::Point2F(box.left + 6.0f, centerY + 3.0f),
						D2D1::Point2F(box.right - 3.0f, centerY - 3.0f), glyphBrush, 1.6f);
				}
			}
			else if (node.checked == 2) {
				auto* fillBrush = PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.primary, 0.30f);
				if (fillBrush != nullptr) {
					context->FillRoundedRectangle(D2D1::RoundedRect(box, 3.0f, 3.0f), fillBrush);
				}
				auto* glyphBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.primary, 1.0f);
				if (glyphBrush != nullptr) {
					context->DrawLine(D2D1::Point2F(box.left + 3.0f, centerY),
						D2D1::Point2F(box.right - 3.0f, centerY), glyphBrush, 1.6f);
				}
			}
			else {
				auto* borderBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.input, 1.0f);
				if (borderBrush != nullptr) {
					context->DrawRoundedRectangle(D2D1::RoundedRect(box, 3.0f, 3.0f), borderBrush, 1.0f);
				}
			}
		}
		const RowSpec& spec = SpecForNode(nodeIndex);
		const std::vector<D2D1_RECT_F> rects = LayoutRowParts(nodeIndex, spec, rowRect);
		for (size_t index = 0; index < spec.parts.size() && index < rects.size(); ++index) {
			const RowPart& part = spec.parts[index];
			const D2D1_RECT_F& rect = rects[index];
			const D2D1_COLOR_F color = part.hasColor ? part.color
				: (part.kind == RowPart::Kind::Icon ? tokens_.mutedForeground : tokens_.foreground);
			switch (part.kind) {
			case RowPart::Kind::Text: {
				auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, color, 1.0f);
				if (brush != nullptr && !part.text.empty()) {
					// R28：文本槽宽 = 行宽 − 所有槽位；CharacterEllipsis，不硬裁。
					// 高度用整行高度（不是动画中的裁剪高度）：裁剪交给行级 clip，
					// 否则展开动画里文本会在被裁的小高度里重新垂直居中（抖动）。
					IDWriteTextLayout* layout = TextLayoutFor(nodeIndex, index, part.text,
						(std::max)(1.0f, rect.right - rect.left), RowHeightForRow(row));
					if (layout != nullptr) {
						context->DrawTextLayout(D2D1::Point2F(rect.left, rect.top), layout, brush);
					}
					else {
						context->DrawTextW(part.text.c_str(), static_cast<UINT32>(part.text.size()), format_.Get(),
							rect, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
					}
				}
				break;
			}
			case RowPart::Kind::Icon: {
				auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, color, 0.9f);
				IDWriteTextFormat* iconFormat = iconFormat_ ? iconFormat_.Get() : format_.Get();
				if (brush != nullptr && iconFormat != nullptr && !part.text.empty()) {
					context->DrawTextW(part.text.c_str(), static_cast<UINT32>(part.text.size()), iconFormat,
						rect, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
				break;
			}
			case RowPart::Kind::Badge: {
				const D2D1_RECT_F badge = D2D1::RectF(rect.left, centerY - 10.0f,
					(rect.right) > rect.left + 8.0f ? rect.right : rect.left + 8.0f, centerY + 10.0f);
				context->FillRoundedRectangle(D2D1::RoundedRect(badge, 10.0f, 10.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.secondary, 1.0f));
				auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, color, 1.0f);
				if (brush != nullptr && !part.text.empty()) {
					const D2D1_RECT_F textRect = D2D1::RectF(badge.left + 6.0f, badge.top, badge.right - 4.0f, badge.bottom);
					context->DrawTextW(part.text.c_str(), static_cast<UINT32>(part.text.size()), format_.Get(),
						textRect, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
				break;
			}
			case RowPart::Kind::Checkbox: {
				const D2D1_RECT_F box = D2D1::RectF(rect.left + 2.0f, centerY - 8.0f, rect.left + 18.0f, centerY + 8.0f);
				auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.input, 1.0f);
				if (brush != nullptr) {
					context->DrawRoundedRectangle(D2D1::RoundedRect(box, 3.0f, 3.0f), brush, 1.0f);
				}
				break;
			}
			case RowPart::Kind::Custom: {
				const bool hot = hoverRow_[hoverActiveSlot_] == row;
				if (part.drawCustom) {
					part.drawCustom(context, rect, hot);
				}
				break;
			}
			}
		}
	}

	inline void TreeView::Render(ID2D1DeviceContext* context) {
		if (context == nullptr) {
			return;
		}
		frameStarted_.store(true, std::memory_order_release);
		EnsureFrameState();
		if (!visible_) {
			return;
		}
		const D2D1_RECT_F area = ContentRect();
		if (area.right <= area.left || area.bottom <= area.top) {
			return;
		}
		context->PushAxisAlignedClip(area, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
		const auto window = BindWindow(area.bottom - area.top);
		for (const WindowRow& row : window) {
			if (row.row >= flat_.size()) {
				continue;
			}
			const RowGeometry geometry = GeometryForRow(row.row);
			if (geometry.visibleBottom <= geometry.top + 0.01f) {
				continue;
			}
			const D2D1_RECT_F rowRect = D2D1::RectF(area.left, area.top + geometry.top, area.right, area.top + geometry.visibleBottom);
			// R28：每行绘制都裁剪到行 bounds，元素/文本不越行。
			context->PushAxisAlignedClip(rowRect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
			row.view->Render(context, rowRect);
			context->PopAxisAlignedClip();
		}
		context->PopAxisAlignedClip();
		scrollbar_.bounds = ScrollbarBounds();
		scrollbar_.Render(context);
		DrawFocusRing(context, area);
	}

} // namespace fusion::ui::detail

#endif  // FUSION_UI_COMPONENTS_DATA_TREE_VIEW_IMPL_HPP
