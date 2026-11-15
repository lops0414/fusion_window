#ifndef FUSION_UI_COMPONENTS_DATA_VIRTUAL_LIST_HPP
#define FUSION_UI_COMPONENTS_DATA_VIRTUAL_LIST_HPP

// R21：大列表共用的**虚拟滚动**基类（TreeView / ListBox / Table / Select / 日志列表）。
//
// 模型（docs/VIRTUAL_SCROLL.md）：
//   · 固定行高：O(1) 区间计算，**零逐行内存**（100 万行也不分配一行一个元素），
//     滚动只把可见窗口 + overscan(4) 交给复用池；
//   · 变高行：测高缓存 + Fenwick 前缀和；未知行先用估值，测到后按 delta 回填（O(log n)）；
//   · 行控件复用池：只 bind/unbind，**不新建/销毁**，池上限 = 可见行 + 2×overscan；
//   · 命中/键盘：只对"已实现行"成立，靠 BindWindow 返回的窗口；滚动/展开动画中同一帧几何。
//
// 线程契约（R4/R21）：
//   | 操作                       | 允许线程            | 同步机制              | 最坏阻塞            |
//   | SetRowCount / 变高 provider | 场景线程（构造/帧首）| 普通成员              | O(1) / O(n) 重建     |
//   | ScrollBy / SetScrollY      | 场景线程            | 普通成员              | O(1)                 |
//   | BindWindow                 | 渲染线程            | 普通成员 + 复用池      | O(可见行)            |
//   | Stats                      | 任意（只读）        | 普通读                | O(1)                 |
//
// 行控件（RowView）由派生类工厂创建；bind 只写数据、不创建资源、不重建动画 owner。

#include "utils/aver.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include <d2d1_1.h>

namespace fusion::ui::detail {

	inline constexpr size_t kNoVirtualRow = (std::numeric_limits<size_t>::max)();
	// R21：固定 overscan = 4（区间 first/count 与复用池上限都按它算）。
	inline constexpr size_t kVirtualOverscan = 4;

	// 行控件：复用池元素。只 bind 数据 / unbind 断开，不销毁、不重建。
	class RowView {
	public:
		virtual ~RowView() = default;

		// 行进入已实现窗口：绑定可见行号与该行当前行高（DIP）。
		virtual void Bind(size_t row, float rowHeight) = 0;
		// 行离开窗口：断开与数据的引用（对象保留在池里，下一帧再 bind 别的行）。
		virtual void Unbind() = 0;
		// 只画这一行（矩形已按滚动/展开动画算好；行内命中由宿主控件负责）。
		virtual void Render(ID2D1DeviceContext* context, const D2D1_RECT_F& rowRect) = 0;

		[[nodiscard]] size_t BoundRow() const { return boundRow_; }
		[[nodiscard]] bool Bound() const { return boundRow_ != kNoVirtualRow; }
		[[nodiscard]] float BoundHeight() const { return boundHeight_; }
		// 被 bind 过的总次数：>1 说明这个实例是**复用**的，不是新建的。
		[[nodiscard]] uint64_t BindCount() const { return bindCount_; }

		void MarkBound(size_t row, float height) {
			boundRow_ = row;
			boundHeight_ = height;
			++bindCount_;
		}
		void MarkUnbound() {
			boundRow_ = kNoVirtualRow;
			boundHeight_ = 0.0f;
		}

	private:
		size_t boundRow_ = kNoVirtualRow;
		float boundHeight_ = 0.0f;
		uint64_t bindCount_ = 0;
	};

	// Fenwick 前缀和：变高行的 RowTop/总高/RowFromY 都是 O(log n)；
	// 未知行先按估值建树，测到真实高度后按 delta 回填（不重建整棵树）。
	class FenwickPrefix {
	public:
		void Build(const std::vector<double>& values) {
			count_ = values.size();
			tree_.assign(count_ + 1, 0.0);
			for (size_t index = 1; index <= count_; ++index) {
				tree_[index] += values[index - 1];
				const size_t parent = index + (index & (~index + 1));
				if (parent <= count_) {
					tree_[parent] += tree_[index];
				}
			}
		}

		void Add(size_t index, double delta) {
			for (size_t cursor = index + 1; cursor <= count_; cursor += cursor & (~cursor + 1)) {
				tree_[cursor] += delta;
			}
		}

		[[nodiscard]] double Prefix(size_t end) const {
			double sum = 0.0;
			for (size_t cursor = end; cursor > 0; cursor -= cursor & (~cursor + 1)) {
				sum += tree_[cursor];
			}
			return sum;
		}

		// 最大的 row（0..count），满足 Prefix(row) <= y；y 落在 row 内部时返回该 row。
		[[nodiscard]] size_t LowerBound(double y) const {
			size_t position = 0;
			double remaining = y;
			size_t step = 1;
			while ((step << 1) <= count_) {
				step <<= 1;
			}
			for (; step != 0; step >>= 1) {
				if (position + step <= count_ && tree_[position + step] <= remaining) {
					position += step;
					remaining -= tree_[position];
				}
			}
			return position;
		}

		[[nodiscard]] size_t Count() const { return count_; }

	private:
		size_t count_ = 0;
		std::vector<double> tree_;
	};

	// 虚拟列表：区间 + 复用池 + 变高缓存 + EnsureVisible/ScrollToIndex。
	// 作为 TreeView / ListBox / Table / Select 的共同基类使用（派生类给行控件工厂）。
	class VirtualList {
	public:
		static constexpr size_t kOverscan = kVirtualOverscan;

		struct Range {
			size_t first = 0;
			size_t count = 0;
		};

		struct WindowRow {
			size_t row = 0;
			float top = 0.0f;      // 内容坐标（未减 scroll）
			float height = 0.0f;
			RowView* view = nullptr;
		};

		// 行装饰：懒加载占位（loading 行）与"+N more"尾行（R21：空态/增量加载不跳 scrollY）。
		struct RowDecor {
			bool loading = false;
			size_t moreCount = 0;
		};

		// 滚动条只读量：范围由 TotalHeight 提供（控件层据此画 thumb / 拖拽）。
		struct ScrollMetrics {
			float viewport = 0.0f;
			float contentExtent = 0.0f;
			float offset = 0.0f;
			float maxOffset = 0.0f;
			float pageSize = 1.0f;
			float normalized = 0.0f;
		};

		struct Stats {
			size_t rows = 0;
			size_t visible = 0;
			size_t peakVisible = 0;
			size_t realized = 0;
			size_t poolSize = 0;
			size_t poolCreated = 0;
			uint64_t binds = 0;
			uint64_t reuseBinds = 0;
			uint64_t heightHits = 0;
			uint64_t heightMisses = 0;
			double heightHitRate = 1.0;
		};

		VirtualList() = default;
		virtual ~VirtualList() = default;
		VirtualList(const VirtualList&) = delete;
		VirtualList& operator=(const VirtualList&) = delete;

		// ---- 模式与数据量 ----
		void SetFixedRowHeight(float height) {
			fixedHeight_ = (std::clamp)(height, 1.0f, 4096.0f);
			variableMode_ = false;
			provider_ = {};
			heights_.clear();
			measured_.clear();
			measuredCount_ = 0;
			ClampScroll();
		}

		[[nodiscard]] float FixedRowHeight() const { return fixedHeight_; }
		[[nodiscard]] bool VariableHeights() const { return variableMode_; }

		// 固定高：任意行数（含 100 万）都是 O(1)、零逐行分配。
		void SetRowCount(size_t count) {
			if (!variableMode_) {
				rowCount_ = count;
				ClampScroll();
				return;
			}
			ResizeVariableRows(count, static_cast<double>(estimate_));
		}

		// 变高：provider 只在"首次测到该行"时调用一次；之后走缓存（R21 禁止每次滚动全量重测）。
		void SetVariableRowHeightProvider(size_t count, std::function<float(size_t)> provider, float estimate = 24.0f) {
			variableMode_ = true;
			provider_ = std::move(provider);
			estimate_ = (std::clamp)(estimate, 1.0f, 4096.0f);
			rowCount_ = count;
			ResizeVariableRows(count, static_cast<double>(estimate_));
		}

		// 预热测高（初始化/空闲期）。滚动路径不再全量重测。
		void PremeasureAllRows() {
			if (!variableMode_) {
				return;
			}
			for (size_t row = 0; row < rowCount_; ++row) {
				if (measured_[row] == 0) {
					MeasureRow(row);
				}
			}
		}

		[[nodiscard]] size_t RowCount() const { return rowCount_; }

		[[nodiscard]] bool Empty() const { return rowCount_ == 0; }

		// ---- 滚动 ----
		[[nodiscard]] float ScrollY() const { return scrollY_; }

		void SetScrollY(float value) {
			scrollY_ = (std::max)(0.0f, value);
			ClampScroll();
		}

		void ScrollBy(float delta) {
			SetScrollY(scrollY_ + delta);
		}

		[[nodiscard]] float ViewportHeight() const { return lastViewport_; }

		[[nodiscard]] float TotalHeight() const {
			if (!variableMode_) {
				return static_cast<float>(static_cast<double>(rowCount_) * static_cast<double>(fixedHeight_));
			}
			return static_cast<float>(fenwick_.Prefix(rowCount_));
		}

		[[nodiscard]] float MaxScrollY(float viewportHeight) const {
			return (std::max)(0.0f, TotalHeight() - (std::max)(viewportHeight, 1.0f));
		}

		// 内容坐标的行顶（无动画；展开动画由控件层叠加）。
		[[nodiscard]] float RowTop(size_t row) const {
			if (!variableMode_) {
				return static_cast<float>(static_cast<double>(row) * static_cast<double>(fixedHeight_));
			}
			if (row > rowCount_) {
				row = rowCount_;
			}
			return static_cast<float>(fenwick_.Prefix(row));
		}

		[[nodiscard]] float RowHeight(size_t row) const {
			if (!variableMode_ || row >= rowCount_) {
				return variableMode_ ? estimate_ : fixedHeight_;
			}
			if (measured_[row] != 0) {
				++heightHits_;
				return static_cast<float>(heights_[row]);
			}
			++heightMisses_;
			const_cast<VirtualList*>(this)->MeasureRow(row);
			return static_cast<float>(heights_[row]);
		}

		[[nodiscard]] size_t RowFromY(double contentY) const {
			if (rowCount_ == 0) {
				return kNoVirtualRow;
			}
			if (contentY <= 0.0) {
				return 0;
			}
			size_t row = 0;
			if (!variableMode_) {
				row = static_cast<size_t>(std::floor(contentY / static_cast<double>(fixedHeight_)));
			}
			else {
				row = fenwick_.LowerBound(contentY);
			}
			return row < rowCount_ ? row : rowCount_ - 1;
		}

		// ---- 区间（R21 公式；池上限 = 可见 + 2×overscan）----
		[[nodiscard]] Range ComputeRange(float viewportHeight) const {
			if (rowCount_ == 0) {
				return {};
			}
			const float viewport = (std::max)(viewportHeight, 1.0f);
			const double scroll = static_cast<double>(ClampedScroll(scrollY_, viewport));
			const size_t firstVisible = RowFromY(scroll);
			size_t lastVisible = RowFromY(scroll + static_cast<double>(viewport) - 0.001);
			if (lastVisible < firstVisible) {
				lastVisible = firstVisible;
			}
			const size_t visible = lastVisible - firstVisible + 1;
			peakVisible_ = (std::max)(peakVisible_, visible);
			const size_t first = firstVisible > kOverscan ? firstVisible - kOverscan : 0;
			size_t count = visible + 2 * kOverscan;
			if (first + count > rowCount_) {
				count = rowCount_ - first;
			}
			return Range{ first, count };
		}

		// 视口内真实可见行数（不含 overscan）。
		[[nodiscard]] size_t VisibleRowCount(float viewportHeight) const {
			if (rowCount_ == 0) {
				return 0;
			}
			const float viewport = (std::max)(viewportHeight, 1.0f);
			const double scroll = static_cast<double>(ClampedScroll(scrollY_, viewport));
			const size_t firstVisible = RowFromY(scroll);
			size_t lastVisible = RowFromY(scroll + static_cast<double>(viewport) - 0.001);
			if (lastVisible < firstVisible) {
				lastVisible = firstVisible;
			}
			return lastVisible - firstVisible + 1;
		}

		// ---- 复用池：只 bind/unbind，不新建/销毁 ----
		std::span<const WindowRow> BindWindow(float viewportHeight) {
			lastViewport_ = (std::max)(viewportHeight, 1.0f);
			scrollY_ = ClampedScroll(scrollY_, lastViewport_);
			const Range range = ComputeRange(lastViewport_);
			EnsurePool(range.count);
			for (size_t index = range.count; index < poolBound_; ++index) {
				if (pool_[index]->Bound()) {
					pool_[index]->Unbind();
				}
			}
			window_.resize(range.count);
			for (size_t index = 0; index < range.count; ++index) {
				const size_t row = range.first + index;
				RowView* view = pool_[index].get();
				const float height = RowHeight(row);
				if (view->BoundRow() != row) {
					if (view->Bound()) {
						view->Unbind();
					}
					const bool reused = view->BindCount() > 0;
					view->Bind(row, height);
					++binds_;
					if (reused) {
						++reuseBinds_;
					}
				}
				window_[index] = WindowRow{ row, RowTop(row), height, view };
			}
			poolBound_ = range.count;
			return std::span<const WindowRow>(window_);
		}

		[[nodiscard]] std::span<const WindowRow> Window() const {
			return std::span<const WindowRow>(window_);
		}

		// 键盘/程序滚动：最小滚动让 row 完整可见。
		void EnsureVisible(size_t row, float viewportHeight) {
			if (row >= rowCount_) {
				return;
			}
			const float viewport = (std::max)(viewportHeight, 1.0f);
			const float top = RowTop(row);
			const float bottom = top + RowHeight(row);
			if (top < scrollY_) {
				SetScrollY(top);
			}
			else if (bottom > scrollY_ + viewport) {
				SetScrollY(bottom - viewport);
			}
			lastViewport_ = viewport;
		}

		// 顶对齐（alignTop）或最小滚动；R21 要求有带动画版本（150–250ms），
		// 动画由控件层用 AnimateSlot 做，这里只给目标偏移。
		void ScrollToIndex(size_t row, bool alignTop, float viewportHeight) {
			if (row >= rowCount_) {
				return;
			}
			const float viewport = (std::max)(viewportHeight, 1.0f);
			if (alignTop) {
				SetScrollY(RowTop(row));
			}
			else {
				EnsureVisible(row, viewport);
			}
			lastViewport_ = viewport;
		}

		void SetRowDecorProvider(std::function<RowDecor(size_t)> provider) {
			decorProvider_ = std::move(provider);
		}

		[[nodiscard]] RowDecor RowDecoration(size_t row) const {
			return decorProvider_ ? decorProvider_(row) : RowDecor{};
		}

		// 滚动条量：contentExtent = TotalHeight，offset 用当前（已夹紧的）scrollY。
		[[nodiscard]] ScrollMetrics ScrollbarMetrics(float viewportHeight) const {
			ScrollMetrics metrics;
			metrics.viewport = (std::max)(viewportHeight, 1.0f);
			metrics.contentExtent = TotalHeight();
			metrics.maxOffset = MaxScrollY(metrics.viewport);
			metrics.offset = (std::clamp)(scrollY_, 0.0f, metrics.maxOffset);
			metrics.pageSize = metrics.contentExtent > 0.01f
				? (std::clamp)(metrics.viewport / metrics.contentExtent, 0.05f, 1.0f) : 1.0f;
			metrics.normalized = metrics.maxOffset > 0.01f ? metrics.offset / metrics.maxOffset : 0.0f;
			return metrics;
		}

		[[nodiscard]] Stats StatsNow() const {
			Stats stats;
			stats.rows = rowCount_;
			stats.visible = VisibleRowCount(lastViewport_);
			stats.peakVisible = peakVisible_;
			stats.realized = window_.size();
			stats.poolSize = pool_.size();
			stats.poolCreated = poolCreated_;
			stats.binds = binds_;
			stats.reuseBinds = reuseBinds_;
			stats.heightHits = heightHits_;
			stats.heightMisses = heightMisses_;
			const uint64_t total = heightHits_ + heightMisses_;
			stats.heightHitRate = total > 0 ? static_cast<double>(heightHits_) / static_cast<double>(total) : 1.0;
			return stats;
		}

	protected:
		// 派生类提供行控件（首次用到该槽位时创建；此后只 bind/unbind）。
		virtual std::unique_ptr<RowView> CreateRowView() = 0;

		// 变高模式的空行估值。
		[[nodiscard]] float EstimateRowHeight() const { return estimate_; }

	private:
		void ResizeVariableRows(size_t count, double fill) {
			rowCount_ = count;
			heights_.assign(count, fill);
			measured_.assign(count, 0);
			fenwick_.Build(heights_);
			measuredCount_ = 0;
			ClampScroll();
		}

		void MeasureRow(size_t row) {
			if (!variableMode_ || row >= rowCount_ || measured_[row] != 0) {
				return;
			}
			double height = provider_ ? static_cast<double>(provider_(row)) : static_cast<double>(estimate_);
			height = (std::clamp)(height, 1.0, 4096.0);
			const double delta = height - heights_[row];
			heights_[row] = height;
			measured_[row] = 1;
			fenwick_.Add(row, delta);
			++measuredCount_;
		}

		[[nodiscard]] float ClampedScroll(float scroll, float viewportHeight) const {
			return (std::clamp)(scroll, 0.0f, MaxScrollY(viewportHeight));
		}

		void ClampScroll() {
			scrollY_ = ClampedScroll(scrollY_, lastViewport_);
			if (rowCount_ == 0) {
				scrollY_ = 0.0f;
			}
		}

		void EnsurePool(size_t needed) {
			while (pool_.size() < needed) {
				std::unique_ptr<RowView> view = CreateRowView();
				aver::verify(view != nullptr,
					"VirtualList：行控件工厂返回空，复用池无法建立（派生类必须实现 CreateRowView）");
				pool_.push_back(std::move(view));
				++poolCreated_;
			}
		}

		size_t rowCount_ = 0;
		float fixedHeight_ = 28.0f;
		float scrollY_ = 0.0f;
		float lastViewport_ = 1.0f;

		bool variableMode_ = false;
		float estimate_ = 24.0f;
		std::function<float(size_t)> provider_;
		std::function<RowDecor(size_t)> decorProvider_;
		std::vector<double> heights_;
		std::vector<uint8_t> measured_;
		size_t measuredCount_ = 0;
		FenwickPrefix fenwick_;

		std::vector<std::unique_ptr<RowView>> pool_;
		size_t poolCreated_ = 0;
		size_t poolBound_ = 0;
		std::vector<WindowRow> window_;
		uint64_t binds_ = 0;
		uint64_t reuseBinds_ = 0;
		mutable uint64_t heightHits_ = 0;
		mutable uint64_t heightMisses_ = 0;
		// 复用池只增不减（R21：不新建/销毁），所以上界用"历史最大可见行"衡量。
		mutable size_t peakVisible_ = 0;
	};

	// 具体实现：行控件工厂由外部给（测试/组合式复用；不必为每个列表再写一个派生类）。
	class FactoryVirtualList final : public VirtualList {
	public:
		using RowFactory = std::function<std::unique_ptr<RowView>()>;

		explicit FactoryVirtualList(RowFactory factory)
			: factory_(std::move(factory)) {
		}

	protected:
		std::unique_ptr<RowView> CreateRowView() override {
			return factory_ ? factory_() : nullptr;
		}

	private:
		RowFactory factory_;
	};

} // namespace fusion::ui::detail

#endif  // FUSION_UI_COMPONENTS_DATA_VIRTUAL_LIST_HPP
