#pragma once

// TreeView 实现（由 ui/components/tree_view.hpp 末尾包含；不要单独 include）。
// 拆文件只为控制单头体积；所有函数 inline，header-only 语义不变。

namespace fusion::ui::detail {

	inline double tree_now_ms() {
		using clock = std::chrono::steady_clock;
		return std::chrono::duration<double, std::milli>(clock::now().time_since_epoch()).count();
	}

	// ------------------------------------------------------------------
	// 构造 / 动画槽
	// ------------------------------------------------------------------

	inline TreeView::TreeView(Options options, ComPtr<IDWriteTextFormat> format, ComPtr<IDWriteFactory> dwriteFactory, ::ui::ThemeTokens tokens)
		: selectedId(std::wstring{}, [this]() { MarkContentChanged(); }),
		  selectedIds(std::vector<std::wstring>{}, [this]() { MarkContentChanged(); }),
		  checkedIds(std::vector<std::wstring>{}, [this]() { MarkContentChanged(); }),
		  multiSelect(options.multiSelect, [this]() { MarkContentChanged(); }),
		  options_(options),
		  format_(std::move(format)),
		  dwriteFactory_(std::move(dwriteFactory)),
		  tokens_(tokens) {
		options_.rowHeight = (std::clamp)(options_.rowHeight, 16.0f, 64.0f);
		options_.indent = (std::clamp)(options_.indent, 8.0f, 48.0f);
		SetFixedRowHeight(options_.rowHeight);
	}

	inline void TreeView::OnAttachAnimations() {
		// 固定槽：展开/收起 8、悬停 2、选中 2、滚动 2 —— 都不随节点数增长（R21）。
		for (size_t slot = 0; slot < kExpandSlots; ++slot) {
			RegisterAnimationSlot(ExpandSlotKey(slot), 0.0f);
		}
		for (size_t slot = 0; slot < kCrossfadeSlots; ++slot) {
			RegisterAnimationSlot(HoverSlotKey(slot), 0.0f);
			RegisterAnimationSlot(SelectionSlotKey(slot), 0.0f);
			RegisterAnimationSlot(ScrollSlotKey(slot), 0.0f);
		}
	}

	// 行控件：只把绘制转发给 owner（数据/动画 owner 都在 TreeView 上，re-bind 不重建）。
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
		// 构造期（Run 之前）：单线程，同步生效，避免 1 万节点 O(n²) 队列拷贝。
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
				// 未知父 id：用户输入错误，按根节点接纳并计数（R3：不断言用户输入）。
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

		// 选中节点被删：回落到父节点（父不存在则空），不崩。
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
		layoutCache_.clear();
		selectedSet_.clear();
		anchorNode_ = kNoVirtualRow;
		currentRow_ = 0;
		flatDirty_ = false;
		CancelAllExpandAnimations();
		layoutCache_.clear();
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
			return;   // 构造期已同步生效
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
			// 回调里可能改树：传出**局部副本**的 view，回调期间一定有效（R23/R4 不持锁）。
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
			// 按 flat 顺序取第一个，保证确定性（unordered_set 迭代顺序不稳定）。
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
		if (row < flat_.size()) {
			VirtualList::EnsureVisible(row, ViewportHeight());
		}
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
		case VK_UP:
			MoveCurrent(-1, modifiers.shift);
			break;
		case VK_DOWN:
			MoveCurrent(1, modifiers.shift);
			break;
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
		case VK_HOME:
			selectRow(0, KeyModifiers{});
			break;
		case VK_END:
			selectRow(flat_.size() - 1, KeyModifiers{});
			break;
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
	// 指针 / 滚轮
	// ------------------------------------------------------------------

	inline void TreeView::OnHover(bool hovered) {
		UIComponent::OnHover(hovered);
		if (!hovered) {
			SetHoverRow(kNoVirtualRow);
		}
	}

	inline void TreeView::OnPointerMove(D2D1_POINT_2F point) {
		EnsureFrameState();
		if (!Enabled() || !Visible()) {
			return;
		}
		const D2D1_POINT_2F local = LocalPoint(point);
		SetHoverRow(HitTestRowLocal(local));
	}

	inline void TreeView::OnPointerDown(D2D1_POINT_2F point) {
		UIComponent::OnPointerDown(point);
		if (!Enabled() || !Visible()) {
			return;
		}
		EnsureFrameState();
		const D2D1_POINT_2F local = LocalPoint(point);
		const size_t row = HitTestRowLocal(local);
		if (row == kNoVirtualRow) {
			return;
		}
		const size_t node = flat_[row];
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
			MarkContentChanged();
		}
		return changed;
	}

	// ------------------------------------------------------------------
	// 展开/收起动画（AnimateSlot，130ms ∈ 90–180ms）
	// ------------------------------------------------------------------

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

	inline const TreeView::ExpandAnimation* TreeView::FindActiveExpand(size_t node) const {
		for (const ExpandAnimation& animation : expandAnimations_) {
			if (animation.busy && animation.node == node && !animation.retiring) {
				return &animation;
			}
		}
		return nullptr;
	}

	inline float TreeView::ExpandProgressPercentage(const ExpandAnimation& animation) const {
		const float value = AnimationSlotValue(ExpandSlotKey(&animation - expandAnimations_.data()), 0.0f);
		return (std::clamp)(animation.expanding ? value : 1.0f - value, 0.0f, 1.0f);
	}

	inline bool TreeView::AnimationConflicts(size_t node) const {
		if (node >= flatPos_.size() || flatPos_[node] == kNoVirtualRow) {
			return false;
		}
		const size_t target = flatPos_[node];
		for (const ExpandAnimation& animation : expandAnimations_) {
			if (!animation.busy || animation.retiring || animation.node == kNoVirtualRow) {
				continue;
			}
			const size_t active = flatPos_[animation.node];
			if (active == kNoVirtualRow) {
				continue;
			}
			const size_t activeEnd = active + 1 + animation.subtreeRows;
			if (target >= active && target < activeEnd) {
				return true;
			}
			const size_t targetEnd = target + 1 + SubtreeRowCount(target);
			if (active >= target && active < targetEnd) {
				return true;
			}
		}
		return false;
	}

	inline void TreeView::StartExpandAnimation(size_t node, bool expanding) {
		if (node >= nodes_.size()) {
			return;
		}
		NodeRecord& record = nodes_[node];
		if (record.children.empty() && !record.hasChildrenFlag) {
			return;   // 叶子：无展开
		}
		if (expanding) {
			if (record.expanded && !record.collapsing) {
				return;
			}
			record.collapsing = false;
			record.expanded = true;
			flatDirty_ = true;
			RebuildFlat();
		}
		else {
			if (!record.expanded || record.collapsing) {
				return;
			}
			record.collapsing = true;
		}
		if (flatPos_[node] == kNoVirtualRow) {
			// 不可见（祖先折叠）：直接落终态，不做动画。
			record.expanded = expanding;
			record.collapsing = false;
			flatDirty_ = true;
			RebuildFlat();
			if (!expanding) {
				// 选中/焦点在子树内：回落到本节点
				ApplySelectionById(record.id, true);
			}
			MarkContentChanged();
			return;
		}
		for (ExpandAnimation& animation : expandAnimations_) {
			if (animation.busy && animation.node == node && !animation.retiring) {
				// 反向：p = expanding ? v : 1-v 在反转点连续，无需重置槽。
				animation.expanding = expanding;
				MarkContentChanged();
				return;
			}
		}
		if (AnimationConflicts(node)) {
			record.expanded = expanding;
			record.collapsing = false;
			flatDirty_ = true;
			RebuildFlat();
			MarkContentChanged();
			return;
		}
		const size_t subtreeRows = SubtreeRowCount(flatPos_[node]);
		int slot = -1;
		for (size_t index = 0; index < kExpandSlots; ++index) {
			if (!expandAnimations_[index].busy) {
				slot = static_cast<int>(index);
				break;
			}
		}
		if (slot < 0) {
			// 8 个槽都在跑：直接落终态（结构正确，只是没有动画）。
			record.expanded = expanding;
			record.collapsing = false;
			flatDirty_ = true;
			RebuildFlat();
			MarkContentChanged();
			return;
		}
		ExpandAnimation& animation = expandAnimations_[static_cast<size_t>(slot)];
		animation.node = node;
		animation.subtreeRows = subtreeRows;
		animation.subtreeHeight = static_cast<float>(subtreeRows) * RowHeightForRow(0);
		animation.busy = true;
		animation.expanding = expanding;
		animation.retiring = false;
		AnimateSlot(ExpandSlotKey(static_cast<size_t>(slot)), 1.0f, 0.13);
		MarkContentChanged();
	}

	inline void TreeView::FinalizeExpandAnimation(ExpandAnimation& animation) {
		if (animation.node >= nodes_.size()) {
			return;
		}
		NodeRecord& record = nodes_[animation.node];
		const std::wstring nodeId = record.id;
		if (animation.expanding) {
			record.expanded = true;
			record.collapsing = false;
		}
		else {
			record.expanded = false;
			record.collapsing = false;
			flatDirty_ = true;
			RebuildFlat();
			// R21：折叠后隐藏焦点回落父节点（这里回落到被折叠节点本身）。
			if (CurrentSelectionId().empty() || (anchorNode_ != kNoVirtualRow && flatPos_[anchorNode_] == kNoVirtualRow)) {
				ApplySelectionById(nodeId, true);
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
		for (size_t slot = 0; slot < kExpandSlots; ++slot) {
			ExpandAnimation& animation = expandAnimations_[slot];
			if (!animation.busy) {
				continue;
			}
			const float value = AnimationSlotValue(ExpandSlotKey(slot), 0.0f);
			if (animation.retiring || animation.node >= nodes_.size()) {
				// 退休：槽从 1 悄悄回到 0，视觉上已经是终态；回到 0 才允许复用。
				if (value <= 0.01f) {
					animation = ExpandAnimation{};
				}
				else {
					if (!animation.retiring) {
						animation.retiring = true;
						AnimateSlot(ExpandSlotKey(slot), 0.0f, 0.13);
					}
					animating = true;
				}
				continue;
			}
			const float progress = animation.expanding ? value : 1.0f - value;
			const bool finished = animation.expanding ? progress >= 0.999f : progress <= 0.001f;
			if (finished) {
				FinalizeExpandAnimation(animation);
				animation.retiring = true;
				AnimateSlot(ExpandSlotKey(slot), 0.0f, 0.13);
				animating = true;
			}
			else {
				animating = true;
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
		for (size_t slot = 0; slot < kExpandSlots; ++slot) {
			if (!expandAnimations_[slot].busy) {
				continue;
			}
			AnimateSlot(ExpandSlotKey(slot), 0.0f, 0.10);
			expandAnimations_[slot] = ExpandAnimation{};
			expandAnimations_[slot].busy = true;
			expandAnimations_[slot].retiring = true;
		}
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
		// 隐藏的焦点回落到根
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
			return animation->expanding;
		}
		return nodes_[node].expanded && !nodes_[node].collapsing;
	}

	inline float TreeView::ExpandProgressByNode(size_t node) const {
		if (node >= nodes_.size()) {
			return 0.0f;
		}
		const ExpandAnimation* animation = FindActiveExpand(node);
		if (animation != nullptr) {
			return ExpandProgressPercentage(*animation);
		}
		return nodes_[node].expanded && !nodes_[node].collapsing ? 1.0f : 0.0f;
	}

	inline float TreeView::ExpandProgress(std::wstring_view id) const {
		const size_t node = FindNode(id);
		return node == kNoVirtualRow ? 0.0f : ExpandProgressByNode(node);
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
				alpha = 1.0f;   // 多选里的非当前行：满高亮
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
	// 滚动（R21：ScrollToIndex 带动画 150–250ms）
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
				return;   // 已可见
			}
		}
		target = (std::clamp)(target, 0.0f, MaxScrollY(viewport));
		if (scrollAnimActive_) {
			// 新请求立刻结束上一个动画，再从当前偏移开始（不跳）。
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
		// 父节点索引一定小于子节点（AddNode 要求父先存在；删除重建保持顺序），逆序即可后序。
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
		for (const ExpandAnimation& animation : expandAnimations_) {
			if (!animation.busy || animation.retiring) {
				continue;
			}
			if (animation.node >= flatPos_.size()) {
				continue;
			}
			const size_t parentRow = flatPos_[animation.node];
			if (parentRow == kNoVirtualRow) {
				continue;
			}
			const size_t childStart = parentRow + 1;
			const size_t childEnd = childStart + animation.subtreeRows;
			const float progress = ExpandProgressPercentage(animation);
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
	// 绘制
	// ------------------------------------------------------------------

	inline void TreeView::DrawRowBackground(ID2D1DeviceContext* context, const D2D1_RECT_F& rowRect, size_t row) {
		const D2D1_RECT_F background = D2D1::RectF(
			rowRect.left + 2.0f, rowRect.top + 1.0f,
			(rowRect.right - 2.0f) > (rowRect.left + 2.0f) ? rowRect.right - 2.0f : rowRect.left + 2.0f,
			(rowRect.bottom - 1.0f) > (rowRect.top + 1.0f) ? rowRect.bottom - 1.0f : rowRect.top + 1.0f);
		const float selected = SelectionAlpha(row);
		if (selected > 0.002f) {
			auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.accent, selected);
			if (brush != nullptr) {
				context->FillRoundedRectangle(
					D2D1::RoundedRect(background, tokens_.radiusSm, tokens_.radiusSm), brush);
			}
		}
		const float hover = HoverAlpha(row);
		if (hover > 0.002f) {
			auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.muted, hover * 0.85f);
			if (brush != nullptr) {
				context->FillRoundedRectangle(
					D2D1::RoundedRect(background, tokens_.radiusSm, tokens_.radiusSm), brush);
			}
		}
	}

	inline void TreeView::DrawFocusRing(ID2D1DeviceContext* context, const D2D1_RECT_F& area) {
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
			if (brush != nullptr) {
				const float centerX = x0 + 4.0f;
				const float size = 3.5f;
				const float progress = ExpandProgressByNode(nodeIndex);
				if (progress >= 0.5f) {
					// ▾
					context->DrawLine(D2D1::Point2F(centerX - size, centerY - size * 0.6f),
						D2D1::Point2F(centerX, centerY + size * 0.6f), brush, 1.2f);
					context->DrawLine(D2D1::Point2F(centerX, centerY + size * 0.6f),
						D2D1::Point2F(centerX + size, centerY - size * 0.6f), brush, 1.2f);
				}
				else {
					// ▸
					context->DrawLine(D2D1::Point2F(centerX - size * 0.5f, centerY - size),
						D2D1::Point2F(centerX + size * 0.5f, centerY), brush, 1.2f);
					context->DrawLine(D2D1::Point2F(centerX + size * 0.5f, centerY),
						D2D1::Point2F(centerX - size * 0.5f, centerY + size), brush, 1.2f);
				}
			}
		}
		float cursorX = x0 + 16.0f;
		if (options_.checkable) {
			const D2D1_RECT_F box = D2D1::RectF(cursorX, centerY - 7.0f, cursorX + 14.0f, centerY + 7.0f);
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
			cursorX += 20.0f;
		}
		const float textRight = rowRect.right - 8.0f;
		if (cursorX < textRight && !node.text.empty()) {
			auto* textBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, tokens_.foreground, 1.0f);
			if (textBrush != nullptr) {
				ComPtr<IDWriteTextLayout>& layout = layoutCache_[nodeIndex];
				if (!layout && dwriteFactory_ && format_) {
					const float width = (std::max)(32.0f, bounds_.right - bounds_.left);
					if (FAILED(dwriteFactory_->CreateTextLayout(node.text.c_str(),
						static_cast<UINT32>(node.text.size()), format_.Get(), width,
						RowHeightForRow(0), &layout))) {
						layout.Reset();
					}
				}
				if (layout) {
					context->DrawTextLayout(D2D1::Point2F(cursorX, rowRect.top), layout.Get(), textBrush);
				}
				else {
					const D2D1_RECT_F textRect = D2D1::RectF(cursorX, rowRect.top, textRight, rowRect.bottom);
					context->DrawTextW(node.text.c_str(), static_cast<UINT32>(node.text.size()), format_.Get(),
						textRect, textBrush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
				if (layoutCache_.size() > 256) {
					layoutCache_.clear();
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
			if (geometry.clipped) {
				context->PushAxisAlignedClip(rowRect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
			}
			row.view->Render(context, rowRect);
			if (geometry.clipped) {
				context->PopAxisAlignedClip();
			}
		}
		context->PopAxisAlignedClip();
		DrawFocusRing(context, area);
	}

} // namespace fusion::ui::detail