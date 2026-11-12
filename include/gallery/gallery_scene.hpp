#pragma once

// 控件画廊：左右两栏都用本库的控件搭出来（证明定制性），
// 17 个页面把全部控件都摆一遍（Home 页是总览，其余页按分类展开）。
//
//   gallery/main.cpp          入口 + 自检驱动
//   gallery/gallery_scene.hpp 场景（本文件）
//   platform/ui_window.hpp    可复用的窗口层
//   ui/native_ui.hpp          组件库聚合头
//
// M2-a：场景不再自己当宿主。窗口由 ui::App 创建、UiHost 由 App 拥有，
// 本类只是"往宿主里摆场景"的普通对象：GalleryScene(UiHost&)。
// 宿主虚函数（WarmupPending 等）不再被重写，预热改由
// platform::UiWindowHooks 的 warmup* 钩子驱动（接线见 src/gallery.cpp）。

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "gallery/catalog.hpp"
#include "ui/detail/theme_color_map.hpp"
#include "ui/native_ui.hpp"
#include "utils/aver.hpp"

namespace gallery {

	namespace gd = fusion::ui::detail;
	using Microsoft::WRL::ComPtr;
	using fusion::ui::UIComponent;
	using fusion::ui::SceneGraph;
	using fusion::ui::UiHost;

	// R45：左栏分类树的持久化状态（HKCU\Software\FusionWindow\Gallery）。
	// expandedCategories = 分类 id 列表；selectedPage = 叶子 id（== 页面 id）。
	struct NavPersistState {
		std::vector<std::wstring> expandedCategories;
		std::wstring selectedPage;
		bool fromRegistry = false;
	};

	class GalleryScene {
	public:
		// 宿主由 App 拥有；工厂从宿主同一份 GraphicsContext 来（D2D 对象必须
		// 与设备上下文同源，否则 EndDraw 会返回 D2DERR_WRONG_FACTORY）。
		// requestRedraw：facade 的属性写之后叫醒渲染线程（任意线程可调）；为空时
		// 只在场景自身请求帧的路径上生效。
		GalleryScene(fusion::ui::UiHost& host, ComPtr<ID2D1Factory1> d2dFactory, ComPtr<IDWriteFactory> dwriteFactory,
			std::function<void()> requestRedraw = {}, NavPersistState navState = {},
			std::function<void(const NavPersistState&)> persistNav = {}, HWND hwnd = nullptr)
			: host_(host),
			  dwriteFactory_(std::move(dwriteFactory)),
			  d2dFactory_(std::move(d2dFactory)),
			  requestRedraw_(std::move(requestRedraw)),
			  navState_(std::move(navState)),
			  persistNav_(std::move(persistNav)),
			  hwnd_(hwnd) {
			CreateFormats();
			BuildWidgetContext();
			BuildGallery();
		}

		// 先把页内控件还回场景再析构：ProgressBar/Spinner 这类组件持有指向
		// 宿主对象（动画系统）的指针。facade 先 OnHostDestroyed 切断裸指针，
		// 再让宿主删组件。调用点保证 host 还活着（onShutdown）。
		~GalleryScene() {
			// 导航树的行工厂捕获了 this（Badge 自绘），必须先摘掉再析构。
			host_.RemoveSceneComponentById("gallery.nav.tree");
			for (auto& widget : pageWidgets_) {
				widget->OnHostDestroyed();
			}
			ClearPage();
		}

		GalleryScene(const GalleryScene&) = delete;
		GalleryScene& operator=(const GalleryScene&) = delete;

		// 宿主读数（自检用）：RightCardScrollOffset / FocusOrder / LastFramePhases …
		UiHost& Host() {
			return host_;
		}

		// facade 的帧首提交：WidgetCell → 底层 Property。必须在布局/绘制之前调用，
		// 由 src/gallery.cpp 的帧首钩子驱动（与 App 的 ShadowHost::CommitFrame 同义）。
		void CommitFrame() {
			for (auto& widget : pageWidgets_) {
				widget->CommitFrame();
			}
			// R45：展开状态/选中项变化后才写注册表（不是每帧写）。
			PersistNavIfChanged();
		}

		// R44：自动模式自己驱动（内部合成点击/按键，不碰物理鼠标键盘）。
		// 置位后叶子点击直接切页（不等 PostMessage），保证自驱动时序可复现。
		void SetAutoDriving(bool on) {
			autoDriving_ = on;
		}

		// ---- R45 导航观测/驱动（只能在渲染线程的帧回调里调用）----
		int NavCategoryCount() const { return static_cast<int>(catalog::kCategoryCount); }
		int NavLeafCount() const { return static_cast<int>(catalog::kLeafCount); }
		std::wstring NavCategoryId(int index) const {
			const auto* category = catalog::CategoryAt(index);
			return category != nullptr ? std::wstring(category->id) : std::wstring{};
		}
		std::wstring NavCategoryName(int index) const {
			const auto* category = catalog::CategoryAt(index);
			return category != nullptr ? std::wstring(category->name) : std::wstring{};
		}
		std::wstring NavLeafId(int index) const {
			const auto* leaf = catalog::LeafAt(index);
			return leaf != nullptr ? std::wstring(leaf->id) : std::wstring{};
		}
		std::wstring NavLeafName(int index) const {
			const auto* leaf = catalog::LeafAt(index);
			return leaf != nullptr ? std::wstring(leaf->name) : std::wstring{};
		}
		std::wstring NavLeafBadge(int index) const {
			const auto* leaf = catalog::LeafAt(index);
			return leaf != nullptr ? std::wstring(leaf->badge) : std::wstring{};
		}
		int NavLeafCategory(int index) const { return catalog::LeafCategoryIndex(index); }
		int NavCurrentPageIndex() const { return currentPage_; }
		std::wstring NavCurrentPageId() const {
			if (currentPage_ < 0 || static_cast<size_t>(currentPage_) >= catalog::kLeafCount) {
				return std::wstring{};
			}
			return std::wstring(catalog::kLeaves[static_cast<size_t>(currentPage_)].id);
		}
		std::wstring NavSelectedRowId() const {
			const auto* tree = NavTree();
			return tree != nullptr ? tree->selectedId.Get() : std::wstring{};
		}
		std::wstring NavSelectedLeafId() const { return selectedLeafId_; }
		bool NavCategoryExpanded(int index) const {
			const auto* tree = NavTree();
			const auto* category = catalog::CategoryAt(index);
			return tree != nullptr && category != nullptr && tree->IsExpanded(category->id);
		}
		float NavCategoryExpandProgress(int index) const {
			const auto* tree = NavTree();
			const auto* category = catalog::CategoryAt(index);
			return tree != nullptr && category != nullptr ? tree->ExpandProgress(category->id) : 0.0f;
		}
		int NavRowIndexForId(std::wstring_view id) const {
			const auto* tree = NavTree();
			return tree != nullptr ? static_cast<int>(tree->RowIndexOf(id)) : -1;
		}
		// 保证某行完整可见；需要滚动时启动 150–250ms 动画并返回 false，下一帧再来。
		bool NavPrepareRow(std::wstring_view id) {
			auto* tree = NavTree();
			if (tree == nullptr) {
				return false;
			}
			const size_t row = tree->RowIndexOf(id);
			if (row == fusion::ui::detail::kNoVirtualRow || row >= tree->FlatRowCount()) {
				return false;
			}
			if (tree->RowFullyVisible(row)) {
				navScrollRow_ = fusion::ui::detail::kNoVirtualRow;
				return true;
			}
			if (navScrollRow_ != row || tree->ScrollAnimationProgress() <= 0.0f) {
				navScrollRow_ = row;
				tree->scrollToRowAnimated(row, true);
			}
			return tree->RowFullyVisible(row);
		}
		// 内部合成点击（R44：不移动/捕获真实指针）。行内点避开箭头，走"行体点击"。
		bool NavClickRow(std::wstring_view id) {
			auto* tree = NavTree();
			if (tree == nullptr) {
				return false;
			}
			const size_t row = tree->RowIndexOf(id);
			if (row == fusion::ui::detail::kNoVirtualRow || row >= tree->FlatRowCount()) {
				return false;
			}
			const auto probe = tree->ProbeRowLayout(row);
			if (probe.rowHeight <= 0.0f) {
				return false;
			}
			const D2D1_POINT_2F point = D2D1::Point2F(
				probe.rowRect.left + 80.0f, (probe.rowRect.top + probe.rowRect.bottom) * 0.5f);
			syntheticNavClick_ = true;
			syntheticNavPoint_ = point;
			tree->OnPointerDown(point);
			tree->OnPointerUp(point);
			syntheticNavClick_ = false;
			navScrollRow_ = fusion::ui::detail::kNoVirtualRow;
			return true;
		}
		bool NavKey(int vk) {
			auto* tree = NavTree();
			if (tree == nullptr) {
				return false;
			}
			tree->OnKeyDown(static_cast<WPARAM>(vk), fusion::ui::KeyModifiers{});
			return true;
		}
		bool NavFocusTree() {
			auto* tree = NavTree();
			if (tree == nullptr) {
				return false;
			}
			host_.FocusComponentForTest(tree);
			return true;
		}
		bool NavCollapseAll() {
			auto* tree = NavTree();
			if (tree == nullptr) {
				return false;
			}
			tree->collapseAll();
			return true;
		}
		bool NavExpandCategory(int index) {
			auto* tree = NavTree();
			const auto* category = catalog::CategoryAt(index);
			if (tree == nullptr || category == nullptr) {
				return false;
			}
			tree->expand(category->id);
			return true;
		}
		// 分类行是否真的画了 chevron（R45：9 个分类各一个）。
		int NavChevronRowCount() {
			auto* tree = NavTree();
			if (tree == nullptr) {
				return 0;
			}
			int count = 0;
			for (size_t index = 0; index < catalog::kCategoryCount; ++index) {
				const size_t row = tree->RowIndexOf(catalog::kCategories[index].id);
				if (row != fusion::ui::detail::kNoVirtualRow && tree->ProbeRowLayout(row).hasArrow) {
					++count;
				}
			}
			return count;
		}
		// 行高（40DIP，R45）。
		float NavRowHeightPx() {
			auto* tree = NavTree();
			if (tree == nullptr) {
				return 0.0f;
			}
			const size_t row = tree->RowIndexOf(catalog::kCategories[0].id);
			return row != fusion::ui::detail::kNoVirtualRow ? tree->ProbeRowLayout(row).rowHeight : 0.0f;
		}
		// 叶子 Badge 槽的取值种类数（New / Updated / Planned = 3）。
		int NavBadgeKindCount() const {
			std::vector<std::wstring> kinds;
			for (const auto& leaf : catalog::kLeaves) {
				const std::wstring badge = leaf.badge;
				if (badge.empty()) {
					continue;
				}
				if (std::ranges::find(kinds, badge) == kinds.end()) {
					kinds.push_back(badge);
				}
			}
			return static_cast<int>(kinds.size());
		}
		// 选中行高亮几何：整行（树内部按 rowRect 左右各内缩 2 绘制 accent）。
		bool NavSelectedRowIsFullWidth() {
			auto* tree = NavTree();
			if (tree == nullptr || selectedLeafId_.empty()) {
				return false;
			}
			const size_t row = tree->RowIndexOf(selectedLeafId_);
			if (row == fusion::ui::detail::kNoVirtualRow) {
				return false;
			}
			const auto probe = tree->ProbeRowLayout(row);
			const D2D1_RECT_F bounds = tree->Bounds();
			return probe.rowRect.right - probe.rowRect.left >= (bounds.right - bounds.left) - 4.0f;
		}
		// 统一 ScrollBar（R24/R43）：宽 8、内容溢出时滚动范围 > 0。
		bool NavScrollbarReady() {
			auto* facade = navTreeFacade_;
			auto* tree = NavTree();
			if (facade == nullptr || tree == nullptr) {
				return false;
			}
			return facade->scrollbarWidthPx() == 8.0f && facade->maxScrollOffset() > 0.0f
				&& facade->scrollbarTrackPx() > 0.0f;
		}
		float NavScrollbarWidthPx() {
			return navTreeFacade_ != nullptr ? navTreeFacade_->scrollbarWidthPx() : 0.0f;
		}
		float NavMaxScroll() {
			return navTreeFacade_ != nullptr ? navTreeFacade_->maxScrollOffset() : 0.0f;
		}
		// 诊断：树/左卡几何（截图前确认行可见）。
		std::wstring NavDebugGeometry() {
			auto* tree = NavTree();
			if (tree == nullptr) {
				return L"nav=<null>";
			}
			const D2D1_RECT_F treeBounds = tree->Bounds();
			const int viewportRows = static_cast<int>((treeBounds.bottom - treeBounds.top) / 40.0f);
			std::wstring text = L"nav.bounds=" + ToWide(treeBounds.left) + L"," + ToWide(treeBounds.top) + L","
				+ ToWide(treeBounds.right) + L"," + ToWide(treeBounds.bottom)
				+ L" rows=" + std::to_wstring(viewportRows);
			if (leftCard_ != nullptr) {
				const D2D1_RECT_F card = leftCard_->Bounds();
				const D2D1_RECT_F viewport = leftCard_->ContentClipBounds();
				text += L" card=" + ToWide(card.top) + L".." + ToWide(card.bottom)
					+ L" viewport=" + ToWide(viewport.top) + L".." + ToWide(viewport.bottom);
			}
			return text;
		}
		NavPersistState NavPersistSnapshot() const {
			NavPersistState state;
			const auto* tree = NavTree();
			for (const auto& category : catalog::kCategories) {
				if (tree != nullptr && tree->IsExpanded(category.id)) {
					state.expandedCategories.emplace_back(category.id);
				}
			}
			state.selectedPage = selectedLeafId_;
			state.fromRegistry = true;
			return state;
		}

		int PageCount() const {
			return static_cast<int>(catalog::PageCount());
		}

		int CurrentPage() const {
			return currentPage_;
		}

		const wchar_t* CurrentPageName() const {
			if (currentPage_ < 0 || currentPage_ >= PageCount()) {
				return L"";
			}
			return catalog::Pages()[static_cast<size_t>(currentPage_)].label;
		}

		size_t PageComponentCount() const {
			return pageIds_.size();
		}

		// 按"页号 + 页内短 id"找控件。
		// 只服务于 FUSION_ANIM_PROBE 逐帧取证：探针要在渲染线程上直接
		// 调 OnPointerDown/OnHover 触发动画，拿到控件指针才有办法读补间值。
		// 没设该环境变量时没有任何调用点。
		UIComponent* FindPageComponent(int page, const wchar_t* localId) const {
			const auto key = std::to_string(page) + "." + ToAscii(localId);
			auto found = pageComponentById_.find(key);
			return found == pageComponentById_.end() ? nullptr : found->second;
		}

		int NavItemCount() const {
			return PageCount();
		}

		// 点击导航时的切页要延迟到消息循环里执行：直接在事件派发栈里增删场景组件，
		// 会让派发器手里的指针失效，页面变成空白。
		void SetPageRequestHandler(std::function<void(int)> handler) {
			pageRequest_ = std::move(handler);
		}

		// R19：工具栏主题按钮的命令回调（0=Light 1=Dark 2=System 3=brand）。
		void SetThemeCommand(std::function<void(int)> handler) {
			themeCommand_ = std::move(handler);
		}

		// R27 回归探针：右卡（内容卡）的卡片矩形/内容视口/滚动范围。
		struct RightCardClipProbe {
			D2D1_RECT_F card{};
			D2D1_RECT_F viewport{};
			float maxScroll = 0.0f;
		};
		[[nodiscard]] RightCardClipProbe RightCardClip() const {
			RightCardClipProbe probe;
			if (rightCard_ != nullptr) {
				probe.card = rightCard_->Bounds();
				probe.viewport = rightCard_->ContentClipBounds();
				probe.maxScroll = rightCard_->MaxScrollOffset();
			}
			return probe;
		}
		// ratio ∈ [0,1]：滚到内容的 25% / 50% / 100%。
		void ScrollRightTo(float ratio) {
			if (rightCard_ == nullptr) {
				return;
			}
			rightCard_->scrollOffset = (std::clamp)(ratio, 0.0f, 1.0f) * rightCard_->MaxScrollOffset();
			if (requestRedraw_) {
				requestRedraw_();
			}
		}

		void ShowPage(int index) {
			if (index < 0 || index >= PageCount()) {
				return;
			}
			const size_t page = static_cast<size_t>(index);
			// 页面内容只构建一次；之后切页 = 显隐切换。
			// 以前是 ClearPage() + 重新 AddPage()，等于每次切页都把整页控件删了重建，
			// 缓存全部作废、所有控件各录一遍命令列表（读数 34/37），切回来还得重录。
			if (!pageBuilt_[page]) {
				BuildPageContents(index);
				pageBuilt_[page] = true;
			}
			if (currentPage_ == index) {
				pageIds_ = pageIdsByPage_[page];
				return;
			}
			if (currentPage_ >= 0) {
				for (const auto& id : pageIdsByPage_[static_cast<size_t>(currentPage_)]) {
					host_.SetSceneComponentVisible(id, false);
				}
			}
			currentPage_ = index;
			for (const auto& id : pageIdsByPage_[page]) {
				host_.SetSceneComponentVisible(id, true);
			}
			pageIds_ = pageIdsByPage_[page];
			// 切页要重置滚动进度：每页内容高度不同，沿用上一页的偏移会让新页
			// 整块滚出视区（用户视角就是"切过去什么都没有"）。
			host_.ResetRightCardScroll();
		}

		// 预热：第一帧呈现之前，把每一页都真画一遍，让各页控件都留下命令列表缓存。
		// 之后切页才是真的"只切显隐"——否则首次访问某页时那些控件还没画过，
		// 只能各录一次（读数 8/15 就是这么来的）。
		// 这些预热帧只录制、不呈现，用户看不到闪烁。
		// 由 platform::UiWindowHooks::warmupPending/Pass/Finish 调用（公有）。
		bool WarmupPending() const {
			return !warmupFinished_;
		}

		bool PrepareWarmupPass() {
			if (warmupPage_ >= PageCount()) {
				return false;
			}
			ShowPage(warmupPage_);
			++warmupPage_;
			return true;
		}

		void FinishWarmup() {
			// 预热把所有页都画了一遍、最后停在页 0；恢复注册表里的选中页。
			ShowPage(navInitialPage_);
			warmupPage_ = PageCount();
			warmupFinished_ = true;
		}

	private:
		// 页面构建需要的外部依赖：catalog 只拿引用 / 回调，不持有宿主。
		catalog::CatalogDeps MakeCatalogDeps() {
			catalog::CatalogDeps deps{
				[this](std::wstring_view text) { Note(text); },
				host_.ProgressAnimation(),
				[this](int index) {
					if (autoDriving_) {
						// R44 自动驱动：同一帧内直接切页（帧回调里跑，仍在布局/绘制之前）。
						ShowPage(index);
						return;
					}
					if (pageRequest_) {
						pageRequest_(index);
					}
					else {
						ShowPage(index);
					}
				},
			};
			// M2-b：页面里的 facade 控件用它建（字体/工厂/主题/唤醒）。
			deps.widgetContext = widgetContext_;
			return deps;
		}

		// 一个页面的控件：标题 / 摘要 / 分类内容 / 代码提示。
		// 页面数据与控件工厂都在 gallery/catalog.hpp；这里只按序落场景，几何假设不变。
		void BuildPageContents(int index) {
			buildingPage_ = index;
			pageIds_.clear();
			const catalog::PageSpec& spec = catalog::Pages()[static_cast<size_t>(index)];
			AddPage(L"title", std::make_unique<gd::TextBlock>(spec.label, dwriteFactory_, titleFormat_, textColor_), 40.0f, false);
			AddPage(L"summary", std::make_unique<gd::TextBlock>(spec.description, dwriteFactory_, captionFormat_, mutedTextColor_), 30.0f, false);
			catalog::CatalogDeps deps = MakeCatalogDeps();
			if (spec.make != nullptr) {
				auto first = spec.make(deps);
				aver::verify(first && deps.firstRowId, "catalog: 页面工厂必须建出首行并登记首行 id");
				AddPage(deps.firstRowId, std::move(first), spec.height, spec.focusable);
				for (auto& row : deps.rows) {
					AddPage(row.id, std::move(row.component), row.height, row.focusable);
				}
				deps.rows.clear();
			}
			else {
				// R45：未实现的控件页 = 统一占位（控件名 + planned Badge），条目仍可达、不报错。
				auto& badge = deps.Add<ui::Badge>({ .text = L"planned" });
				AddPage(L"planned-badge", badge.ReleaseComponent(), 26.0f, false);
				auto& note = deps.Add<ui::TextBlock>({ .text = std::wstring(L"「") + spec.label
					+ L"」尚未实现，先显示 planned 占位页；左栏条目仍然可达。",
					.fontSize = 13.0f, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
				deps.AddRow(L"planned-note", 34.0f, false, note);
				auto noteSink = deps.note;
				auto& action = deps.Add<ui::Button>({ .text = L"planned · 占位操作" });
				action.OnClick([noteSink]() { if (noteSink) { noteSink(L"planned page"); } });
				deps.AddRow(L"planned-action", 44.0f, true, action);
				for (auto& row : deps.rows) {
					AddPage(row.id, std::move(row.component), row.height, row.focusable);
				}
				deps.rows.clear();
			}
			// facade 控件本体由场景持有：组件已经通过 ReleaseComponent 交给宿主，
			// facade 只留裸指针转发属性 + 帧首 CommitFrame。
			for (auto& widget : deps.facades) {
				pageWidgets_.push_back(std::move(widget));
			}
			deps.facades.clear();
			AddPage(L"code", std::make_unique<gd::TextBlock>(catalog::Code(static_cast<size_t>(index)), dwriteFactory_, captionFormat_, mutedTextColor_), 54.0f, false);
			buildingPage_ = -1;
		}

		void BuildGallery() {
			auto leftCard = std::make_unique<gd::ScrollArea>(surfaceColor_, outlineColor_, accentColor_, accentSoftColor_);
			leftCard->bounds = D2D1::RectF(0.0f, 0.0f, gd::kCardWidth, 540.0f);
			leftCard->zIndex = 0;
			gd::ScrollArea* leftRaw = leftCard.get();
			host_.AddSceneComponent("gallery.nav.card", std::move(leftCard), SceneGraph::Lane::Floating, false);
			leftCard_ = leftRaw;

			auto rightCard = std::make_unique<gd::ScrollArea>(surfaceColor_, outlineColor_, accentColor_, accentSoftColor_);
			rightCard->bounds = D2D1::RectF(0.0f, 0.0f, gd::kCardWidth, 540.0f);
			rightCard->zIndex = 0;
			gd::ScrollArea* rightRaw = rightCard.get();
			host_.AddSceneComponent("gallery.page.card", std::move(rightCard), SceneGraph::Lane::Floating, false);
			rightCard_ = rightRaw;

			host_.SetCardSurfaces(leftRaw, rightRaw);
			// App 的内置 ShadowHost 默认是单栏内容模式（隐藏左卡）。画廊要的是
			// "左栏定宽 300 + 右栏铺满"的双栏，先把单栏模式关掉，否则左栏整块消失。
			host_.SetContentLayout(false, 0.0f);
			// 侧栏定宽 300，内容卡铺满右侧（不要留黑边）。
			host_.SetCardLayout(300.0f);
			host_.SetRootLayout(std::make_unique<fusion::ui::VerticalStackLayout>(20.0f, 8.0f));
			host_.SetCacheDiagnostics(true);

			// ---- 左栏：R45 分类树（ui::TreeView；R25 可组合 Row）+ 主题切换 ----
			AddNav(L"brand", std::make_unique<gd::TextBlock>(L"控件画廊", dwriteFactory_, titleFormat_, textColor_), 36.0f, false);
			AddNav(L"hint", std::make_unique<gd::TextBlock>(L"点分类只折叠，点控件才切页。", dwriteFactory_, captionFormat_, mutedTextColor_), 24.0f, false);

			catalog::CatalogDeps navDeps = MakeCatalogDeps();
			auto& tree = navDeps.Add<ui::TreeView>(ui::TreeView::Options{
				.tree = { .rowHeight = kNavRowHeight, .indent = 24.0f, .checkable = false, .multiSelect = false },
				.preferredHeight = kNavTreeHeight });
			navTreeFacade_ = &tree;
			tree.RowFactory([this](const fusion::ui::TreeNode& node) { return MakeNavRow(node); });
			tree.OnSelectionChanged([this](std::wstring_view id) { OnNavSelection(id); });
			for (const auto& category : catalog::kCategories) {
				tree.AddNode(L"", fusion::ui::TreeNode{ .id = category.id, .text = category.name, .hasChildren = true });
				for (int i = 0; i < category.leafCount; ++i) {
					const catalog::LeafSpec& leaf = catalog::kLeaves[static_cast<size_t>(category.firstLeaf + i)];
					tree.AddNode(category.id, fusion::ui::TreeNode{ .id = leaf.id, .text = leaf.name, .hasChildren = false });
				}
			}
			// 初始展开：有注册表记录就按记录（空列表 = 全部收起）；没有记录才默认展开"基础 / 反馈"。
			std::vector<std::wstring> expanded = navState_.expandedCategories;
			if (!navState_.fromRegistry && expanded.empty()) {
				expanded.emplace_back(catalog::kCategories[0].id);
			}
			for (const auto& id : expanded) {
				// 第一次 expand() 会先同步插入队列里的全部节点（构造期语义）。
				if (catalog::CategoryIndex(id) >= 0) {
					tree.expand(id);
				}
			}
			int initialPage = catalog::LeafIndex(navState_.selectedPage);
			if (initialPage < 0) {
				initialPage = catalog::LeafIndex(L"button");
			}
			if (initialPage < 0) {
				initialPage = 0;
			}
			navInitialPage_ = initialPage;
			selectedLeafId_ = catalog::kLeaves[static_cast<size_t>(initialPage)].id;
			tree.selectedId = selectedLeafId_;
			auto treeComponent = tree.ReleaseComponent();
			treeComponent->bounds = D2D1::RectF(0.0f, 0.0f, gd::kCardWidth - 48.0f, kNavTreeHeight);
			treeComponent->zIndex = 1;
			navTree_ = dynamic_cast<fusion::ui::detail::TreeView*>(treeComponent.get());
			aver::verify(navTree_ != nullptr, "gallery nav: TreeView facade 的组件必须是 detail::TreeView");
			host_.AddSceneComponent("gallery.nav.tree", std::move(treeComponent), SceneGraph::Lane::LeftCard, true);
			// facade 本体由场景持有（组件所有权已经交给宿主）。
			for (auto& widget : navDeps.facades) {
				pageWidgets_.push_back(std::move(widget));
			}
			navDeps.facades.clear();
			navDeps.rows.clear();

			// R19：主题切换（左栏树下方）。只改 app.theme/themeMode，帧边界生效。
			const auto themeButton = [this](const wchar_t* id, const wchar_t* label, int which) {
				auto button = std::make_unique<gd::Button>(label, dwriteFactory_, bodyFormat_, accentColor_,
					surfaceAltColor_, outlineColor_, textColor_, [this, which]() { if (themeCommand_) { themeCommand_(which); } }, false);
				AddNav(id, std::move(button), 30.0f, true);
			};
			themeButton(L"theme-light", L"主题：Light", 0);
			themeButton(L"theme-dark", L"主题：Dark", 1);
			themeButton(L"theme-system", L"主题：System", 2);
			themeButton(L"theme-brand", L"主题：Brand", 3);

			pageIdsByPage_.resize(static_cast<size_t>(PageCount()));
			pageBuilt_.assign(static_cast<size_t>(PageCount()), false);
			ShowPage(navInitialPage_);
		}
		void ClearPage() {
			// 所有已构建页面的控件都要还回场景再析构（退出时一次性清空）。
			for (auto& ids : pageIdsByPage_) {
				for (const auto& id : ids) {
					host_.RemoveSceneComponentById(id);
				}
				ids.clear();
			}
			pageIds_.clear();
			pageComponentById_.clear();
			pageBuilt_.assign(pageBuilt_.size(), false);
			currentPage_ = -1;
		}

		void AddNav(const wchar_t* id, std::unique_ptr<UIComponent> component, float height, bool focusable) {
			component->bounds = D2D1::RectF(0.0f, 0.0f, gd::kCardWidth - 48.0f, height);
			component->zIndex = 1;
			std::string key = "gallery.nav." + ToAscii(id);
			host_.AddSceneComponent(key, std::move(component), SceneGraph::Lane::LeftCard, focusable);
		}

		// ---- R45 分类树 ----
		fusion::ui::detail::TreeView* NavTree() {
			return navTree_;
		}
		const fusion::ui::detail::TreeView* NavTree() const {
			return navTree_;
		}

		static std::wstring ToWide(float value) {
			return std::to_wstring(static_cast<long long>(value));
		}

		// R25 可组合 Row：分类 = 图标 + 文本（无 Badge）；叶子 = 图标 + 文本 + Badge + 8DIP 预留。
		fusion::ui::RowSpec MakeNavRow(const fusion::ui::TreeNode& node) {
			fusion::ui::RowSpec spec;
			spec.gap = 8.0f;
			const int categoryIndex = catalog::CategoryIndex(node.id);
			if (categoryIndex >= 0) {
				spec.parts.push_back(fusion::ui::RowPart{ .kind = fusion::ui::RowPart::Kind::Icon,
					.text = catalog::kCategories[categoryIndex].icon, .width = 20.0f });
				spec.parts.push_back(fusion::ui::RowPart{ .kind = fusion::ui::RowPart::Kind::Text, .text = node.text });
				return spec;
			}
			const int leafIndex = catalog::LeafIndex(node.id);
			spec.parts.push_back(fusion::ui::RowPart{ .kind = fusion::ui::RowPart::Kind::Icon, .text = L"\uE7C3", .width = 20.0f });
			spec.parts.push_back(fusion::ui::RowPart{ .kind = fusion::ui::RowPart::Kind::Text, .text = node.text });
			const wchar_t* badge = leafIndex >= 0 ? catalog::kLeaves[static_cast<size_t>(leafIndex)].badge : L"";
			if (badge != nullptr && badge[0] != L'\0') {
				const std::wstring label = badge;
				const float badgeWidth = (std::max)(34.0f, static_cast<float>(label.size()) * 7.0f + 16.0f);
				const ::ui::ThemeTokens tokens = widgetContext_.tokens;
				IDWriteTextFormat* format = badgeFormat_.Get();
				fusion::ui::RowPart part{ .kind = fusion::ui::RowPart::Kind::Custom, .width = badgeWidth, .id = L"badge" };
				part.drawCustom = [label, format, tokens, badgeWidth](ID2D1DeviceContext* context, const D2D1_RECT_F& rect, bool) {
					if (context == nullptr || format == nullptr) {
						return;
					}
					const float height = 20.0f;
					const float centerY = (rect.top + rect.bottom) * 0.5f;
					const D2D1_RECT_F box = D2D1::RectF(rect.left, centerY - height * 0.5f,
						rect.left + badgeWidth, centerY + height * 0.5f);
					const D2D1_ROUNDED_RECT rounded = D2D1::RoundedRect(box, 4.0f, 4.0f);
					ComPtr<ID2D1SolidColorBrush> fill;
					if (SUCCEEDED(context->CreateSolidColorBrush(tokens.secondary, &fill)) && fill) {
						context->FillRoundedRectangle(rounded, fill.Get());
					}
					ComPtr<ID2D1SolidColorBrush> stroke;
					if (SUCCEEDED(context->CreateSolidColorBrush(tokens.ring, &stroke)) && stroke) {
						context->DrawRoundedRectangle(rounded, stroke.Get(), 1.0f);
					}
					ComPtr<ID2D1SolidColorBrush> text;
					if (SUCCEEDED(context->CreateSolidColorBrush(tokens.mutedForeground, &text)) && text) {
						context->DrawTextW(label.c_str(), static_cast<UINT32>(label.size()), format, box, text.Get(),
							D2D1_DRAW_TEXT_OPTIONS_CLIP);
					}
				};
				spec.parts.push_back(std::move(part));
			}
			// R35/R45：滚动条 8DIP 预留带，条不压行文本。
			spec.parts.push_back(fusion::ui::RowPart{ .kind = fusion::ui::RowPart::Kind::Custom, .width = 8.0f, .id = L"reserve" });
			return spec;
		}

		void OnNavSelection(std::wstring_view id) {
			const int categoryIndex = catalog::CategoryIndex(id);
			if (categoryIndex >= 0) {
				// 分类行点击 = 只展开/折叠，右页保持不变。
				if (!NavSelectionFromMouse()) {
					return;   // 键盘移动/Enter：TreeView 已经处理展开
				}
				if (!NavPointerOnArrow()) {
					if (auto* tree = NavTree()) {
						tree->toggleExpand(id);
					}
				}
				// 不把选中项拨回叶子：ApplySelectedIdFromProperty 会自动展开父分类，
				// 会把刚折叠的分类又弹开；右页本来就保持不动，这里只展开/折叠。
				return;
			}
			const int leafIndex = catalog::LeafIndex(id);
			if (leafIndex < 0) {
				return;
			}
			// 叶子行点击才切页（同一时刻只有一页）。
			selectedLeafId_ = catalog::kLeaves[static_cast<size_t>(leafIndex)].id;
			if (autoDriving_) {
				ShowPage(leafIndex);
			}
			else if (pageRequest_) {
				pageRequest_(leafIndex);
			}
			else {
				ShowPage(leafIndex);
			}
		}

		// 这次选中变化是否由指针点击触发（物理左键按下 / 自动模式内部合成点击）。
		bool NavSelectionFromMouse() const {
			if (syntheticNavClick_) {
				return true;
			}
			return (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
		}

		// 指针是否点在 chevron 槽里（TreeView 已 toggle 过，避免二次反转）。
		bool NavPointerOnArrow() {
			auto* tree = NavTree();
			if (tree == nullptr) {
				return false;
			}
			D2D1_POINT_2F point{};
			if (syntheticNavClick_) {
				point = syntheticNavPoint_;
			}
			else {
				POINT cursor{};
				if (hwnd_ == nullptr || !GetCursorPos(&cursor)) {
					return false;
				}
				ScreenToClient(hwnd_, &cursor);
				const float scale = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
				point = D2D1::Point2F(static_cast<float>(cursor.x) / scale, static_cast<float>(cursor.y) / scale);
			}
			const size_t row = tree->RowFromClientPoint(point);
			if (row == fusion::ui::detail::kNoVirtualRow) {
				return false;
			}
			const auto probe = tree->ProbeRowLayout(row);
			return probe.hasArrow && point.x >= probe.arrow.left - 2.0f && point.x <= probe.arrow.right + 2.0f;
		}

		// 展开状态/选中项一变就写 HKCU\Software\FusionWindow\Gallery（不是每帧写）。
		void PersistNavIfChanged() {
			auto* tree = NavTree();
			if (tree == nullptr || !persistNav_) {
				return;
			}
			NavPersistState state;
			for (const auto& category : catalog::kCategories) {
				if (tree->IsExpanded(category.id)) {
					state.expandedCategories.emplace_back(category.id);
				}
			}
			state.selectedPage = selectedLeafId_;
			state.fromRegistry = true;
			if (state.selectedPage == lastPersisted_.selectedPage
				&& state.expandedCategories == lastPersisted_.expandedCategories) {
				return;
			}
			lastPersisted_ = state;
			persistNav_(state);
		}

		void AddPage(const wchar_t* id, std::unique_ptr<UIComponent> component, float height, bool focusable) {
			component->bounds = D2D1::RectF(0.0f, 0.0f, gd::kCardWidth - 48.0f, height);
			component->zIndex = 1;
			// 先隐藏，由 ShowPage 决定谁可见：构建中途不会闪出半页控件。
			// 用 SetOwnerHidden 而不是 visible 属性——布局每帧都会把卡片里的控件
			// 强行设为可见，属性层面藏不住。
			component->SetOwnerHidden(true);
			UIComponent* raw = component.get();
			std::string key = "gallery.page." + std::to_string(pageSeq_++) + "." + ToAscii(id);
			host_.AddSceneComponent(key, std::move(component), SceneGraph::Lane::RightCard, focusable);
			if (buildingPage_ >= 0) {
				const size_t page = static_cast<size_t>(buildingPage_);
				pageIdsByPage_[page].push_back(key);
				// 探针查找表：页内短 id 唯一（同一页不会出现重复 id）。
				pageComponentById_[std::to_string(buildingPage_) + "." + ToAscii(id)] = raw;
			}
			pageIds_.push_back(std::move(key));
		}

		// 场景 id 只用于查找，中文一律映射成 'x' 保证 id 稳定。
		static std::string ToAscii(const wchar_t* text) {
			std::string out;
			for (const wchar_t* p = text; p && *p; ++p) {
				out.push_back(*p < 128 ? static_cast<char>(*p) : 'x');
			}
			return out;
		}

		void CreateFormats() {
			auto make = [this](float size, DWRITE_FONT_WEIGHT weight, ComPtr<IDWriteTextFormat>& out) {
				if (FAILED(dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
					DWRITE_FONT_STRETCH_NORMAL, size, L"zh-cn", &out)) || !out) {
					return;
				}
				out->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
				out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
				out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
			};
			make(24.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, titleFormat_);
			make(13.0f, DWRITE_FONT_WEIGHT_NORMAL, bodyFormat_);
			make(11.5f, DWRITE_FONT_WEIGHT_NORMAL, captionFormat_);
			// R45：叶子 Badge 文本 12px。
			make(12.0f, DWRITE_FONT_WEIGHT_NORMAL, badgeFormat_);
			if (badgeFormat_) {
				badgeFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
				badgeFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
			}
			// 输入框单独一份：段落必须顶部对齐。make() 里统一设的是 CENTER，
			// 这里覆盖掉，等价于 demo 的 fieldFormat_->SetParagraphAlignment(NEAR)。
			make(13.0f, DWRITE_FONT_WEIGHT_NORMAL, fieldFormat_);
			if (fieldFormat_) {
				fieldFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
			}
		}

		void Note(std::wstring_view text) {
			lastInteraction_.assign(text);
		}

		// M2-b：facade 的构造上下文。主题取画廊自己的调色板（与旧实现逐项对齐）：
		// 主按钮的 primaryColor 在基线里就是 accent（不是主题默认的近黑），
		// caption 是 11.5pt（主题默认 12），字体是 Microsoft YaHei UI。
		void BuildWidgetContext() {
			// R19：facade 控件颜色统一从 tokens 取（light 默认）；字体/字号保留画廊基线。
			ui::Theme theme = ui::Theme::Light();
			theme.bodyFontSize = 13.0f;
			theme.captionFontSize = 11.5f;
			theme.fontFamily = L"Microsoft YaHei UI";
			// 画廊遗留组件（gd::*）仍用自有调色板：登记"颜色 → token 角色"，
			// 这样运行期切 Light/Dark/brand 时它们也跟着换色。
			using ::ui::detail::ThemeColorRole;
			::ui::detail::RegisterThemeColorSource(surfaceColor_, ThemeColorRole::Background);
			::ui::detail::RegisterThemeColorSource(surfaceAltColor_, ThemeColorRole::Muted);
			::ui::detail::RegisterThemeColorSource(outlineColor_, ThemeColorRole::Border);
			::ui::detail::RegisterThemeColorSource(accentColor_, ThemeColorRole::Primary);
			::ui::detail::RegisterThemeColorSource(accentSoftColor_, ThemeColorRole::Primary);
			::ui::detail::RegisterThemeColorSource(textColor_, ThemeColorRole::Foreground);
			::ui::detail::RegisterThemeColorSource(mutedTextColor_, ThemeColorRole::MutedForeground);
			// R16：gallery 也走 FontRegistry；默认链与主题字体一致。
			fusion::ui::FontSpec defaultFont;
			defaultFont.families = { theme.fontFamily, L"Microsoft YaHei", L"Segoe UI Emoji" };
			defaultFont.size = theme.bodyFontSize;
			fonts_.Initialize(dwriteFactory_, std::move(defaultFont));
			widgetContext_.fonts = &fonts_;
			widgetContext_.dwriteFactory = dwriteFactory_;
			widgetContext_.d2dFactory = d2dFactory_;
			widgetContext_.theme = std::move(theme);
			widgetContext_.tokens = widgetContext_.theme.tokens;
			widgetContext_.requestRedraw = requestRedraw_;
		}

		UiHost& host_;
		std::function<void()> requestRedraw_;
		// M2-b：页面里 facade 控件（组件所有权在宿主，facade 由本场景持有）。
		std::vector<std::unique_ptr<ui::WidgetFacade>> pageWidgets_;
		ui::detail::WidgetContext widgetContext_;
		fusion::ui::FontRegistry fonts_;
		std::vector<std::string> pageIds_;
		// 每页的控件 id（构建一次，之后只切显隐）。pageIds_ 只放当前页的，供自检统计。
		std::vector<std::vector<std::string>> pageIdsByPage_;
		// "页号.短id" -> 控件，供 FUSION_ANIM_PROBE 查找。
		std::unordered_map<std::string, UIComponent*> pageComponentById_;
		std::vector<bool> pageBuilt_;
		int buildingPage_ = -1;
		ComPtr<IDWriteFactory> dwriteFactory_;
		ComPtr<ID2D1Factory1> d2dFactory_;
		ComPtr<IDWriteTextFormat> titleFormat_;
		ComPtr<IDWriteTextFormat> bodyFormat_;
		// 输入框专用格式：段落顶部对齐（NEAR），与 demo 的 fieldFormat_ 一致
		// （ui/core/host.hpp:1214）。caret 与选区按行顶定位，若沿用 bodyFormat_ 的
		// PARAGRAPH_ALIGNMENT_CENTER，glyph 会被下推而 caret 留在行顶，看上去就是
		// "光标和选区没对齐文字"。
		ComPtr<IDWriteTextFormat> fieldFormat_;
		ComPtr<IDWriteTextFormat> captionFormat_;
		ComPtr<IDWriteTextFormat> badgeFormat_;
		// R45 分类树（左栏导航）
		static constexpr float kNavRowHeight = 40.0f;
		// 482 = 2px 内缩 + 12 行整行（40DIP），底部不出现半行。
		static constexpr float kNavTreeHeight = 482.0f;
		ui::TreeView* navTreeFacade_ = nullptr;
		fusion::ui::detail::TreeView* navTree_ = nullptr;
		NavPersistState navState_;
		std::function<void(const NavPersistState&)> persistNav_;
		NavPersistState lastPersisted_;
		std::wstring selectedLeafId_;
		int navInitialPage_ = 0;
		bool autoDriving_ = false;
		bool syntheticNavClick_ = false;
		D2D1_POINT_2F syntheticNavPoint_{};
		size_t navScrollRow_ = fusion::ui::detail::kNoVirtualRow;
		HWND hwnd_ = nullptr;
		int currentPage_ = -1;
		// 预热进度：把所有页面提前画一遍，切页才不会第一次就重录。
		int warmupPage_ = 0;
		bool warmupFinished_ = false;
		int pageSeq_ = 0;
		std::wstring lastInteraction_;
		std::function<void(int)> pageRequest_;
		std::function<void(int)> themeCommand_;
		gd::ScrollArea* leftCard_ = nullptr;
		gd::ScrollArea* rightCard_ = nullptr;

		const D2D1_COLOR_F surfaceColor_ = gd::MakeColor(1.0f, 1.0f, 1.0f, 1.0f);
		const D2D1_COLOR_F surfaceAltColor_ = gd::MakeColor(0.964f, 0.965f, 0.973f, 1.0f);
		const D2D1_COLOR_F outlineColor_ = gd::MakeColor(0.89f, 0.89f, 0.91f, 1.0f);
		const D2D1_COLOR_F accentColor_ = gd::MakeColor(0.106f, 0.165f, 0.325f, 1.0f);
		const D2D1_COLOR_F accentSoftColor_ = gd::MakeColor(0.106f, 0.165f, 0.325f, 0.14f);
		const D2D1_COLOR_F textColor_ = gd::MakeColor(0.09f, 0.09f, 0.11f, 1.0f);
		const D2D1_COLOR_F mutedTextColor_ = gd::MakeColor(0.45f, 0.45f, 0.50f, 1.0f);
	};

}