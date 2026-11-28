#ifndef FUSION_UI_COMPONENTS_OVERLAYS_MENU_BAR_HPP
#define FUSION_UI_COMPONENTS_OVERLAYS_MENU_BAR_HPP

// MenuBar：数据驱动的菜单条 + 下拉（f-2）。
//
// 分层（R31）：菜单条和下拉都是普通控件，不新增 Layer 类型。下拉画在自身
// bounds 之外（band 之下），宿主通过 HasOpenPopup/PopupHitTest 把它当弹层处理；
// 控件本身放进 ui::Overlay 容器，靠层内 z 序（最高 z）压在内容上。
//
// 数据：MenuEntry{ text / shortcut / enabled / separator / checked /
//                 accelerator / command / children }；子项在下拉里缩进显示。
//
// 交互：点击顶级项打开；已展开时移到别的顶级项直接切换；↑↓ 选项、←→ 切顶级。
// Enter 触发、Esc 关闭，禁用项与分隔线跳过；Alt+字母 加速键。
//
// 线程契约（R27）：items 属性走 Property（任意线程写，下一帧生效）；交互状态
// 只在场景线程读写；回调在触发线程执行，不持任何 GUI 锁。

#include "fusion/ui/components/data/text_layout_cache.hpp"


namespace fusion::ui {
	namespace detail {


		struct MenuEntry {
			std::wstring text;
			std::wstring shortcut;
			bool enabled = true;
			bool separator = false;
			bool checked = false;
			wchar_t accelerator = 0;
			int command = 0;
			std::vector<MenuEntry> children;

			// Property<Entry> 的脏判定需要可比较（阶段 4）。
			bool operator==(const MenuEntry&) const = default;
		};

		class MenuBar final : public UIComponent, public MenuBarHost {
		public:
			using Entry = MenuEntry;
			using OpenedCallback = std::function<void(int, std::wstring_view)>;
			using ClosedCallback = std::function<void(int)>;
			using TriggeredCallback = std::function<void(int, std::wstring_view)>;

			// ---- 三件套（R62 / 阶段 4）----
			//  items 与 bandActive 运行期可写（外壳两个视图都可写）；persistent / 尺寸是构造期。
			//  顺序 = 调用点惯用顺序（.items → .persistent → .width → .height）。
			struct Options {
				Property<std::vector<Entry>> items{};
				bool persistent = false;
				Size width{};
				Size height{};
				Property<bool> bandActive{ true };
			};

			struct Slots {};
			struct Events {
				::ui::Signal<int> opened;
				::ui::Signal<int> closed;
				::ui::Signal<int> triggered;
			};

			static constexpr bool kAcceptsChildren = false;

			template <class Context>
			MenuBar(Options& options, Slots&, Events& events, const Context& context)
				: storage_(std::in_place),
				  options_(storage_->options),
				  events_(events),
				  items_(options.items.Get()),
				  dwriteFactory_(context.dwriteFactory),
				  onOpened_([this](int index, std::wstring_view) { events_.opened.Emit(index); }),
				  onClosed_([this](int index) { events_.closed.Emit(index); }),
				  onTriggered_([this](int command, std::wstring_view) { events_.triggered.Emit(command); }) {
				// Options 含 Property，**不能整体赋值**：只搬按值字段 + 同步两个属性。
				options_.persistent = options.persistent;
				options_.width = options.width;
				options_.height = options.height;
				if (!options.bandActive.Get()) {
					options_.bandActive.StoreSilently(false);
				}
				WireProperties();
			}

			// 框架引导：两个 format 与四个主题色由 facade 注入。
			void InitializeLook(ComPtr<IDWriteTextFormat> topFormat,
				ComPtr<IDWriteTextFormat> shortcutFormat, const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& outlineColor, const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& mutedTextColor) {
				topFormat_ = std::move(topFormat);
				shortcutFormat_ = std::move(shortcutFormat);
				surfaceColor_ = surfaceColor;
				outlineColor_ = outlineColor;
				textColor_ = textColor;
				mutedTextColor_ = mutedTextColor;
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			MenuBar(std::vector<Entry> items,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> topFormat,
				ComPtr<IDWriteTextFormat> shortcutFormat,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& mutedTextColor,
				OpenedCallback onOpened,
				ClosedCallback onClosed,
				TriggeredCallback onTriggered)
				: storage_(std::in_place),
				  options_(storage_->options),
				  events_(storage_->events),
				  items_(std::move(items)),
				  dwriteFactory_(std::move(dwriteFactory)),
				  topFormat_(std::move(topFormat)),
				  shortcutFormat_(std::move(shortcutFormat)),
				  surfaceColor_(surfaceColor),
				  outlineColor_(outlineColor),
				  textColor_(textColor),
				  mutedTextColor_(mutedTextColor),
				  onOpened_(std::move(onOpened)),
				  onClosed_(std::move(onClosed)),
				  onTriggered_(std::move(onTriggered)) {
				options_.items.StoreSilently(items_);
			}

			bool IsDynamic() const override { return true; }

			// R47：band 激活/抑制的公开入口（Property，不是 SetXxx）。
			//   menu.bandActive = pointerInsideBand;
			// false = 不画菜单标签、不参与命中、WantsFrameTick=false；
			// true  = 菜单标签淡入（150ms，动画中途反向从当前进度）。
			// 默认 true 保持 demo/gallery 的“指针进带内才激活”旧语义：
			// 初值 true 只表示“允许激活”，还没有激活时 menuAlpha 仍是 0。
			Property<bool> bandActive{ true, [this]() { SyncBandActive(); } };
			[[nodiscard]] bool BandActive() const { return bandActiveValue_; }

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"menuAlpha", 0.0f);
				// R48/R47：flyout 初值必须是 0（关闭态）。初值 1.0 会让
				// WantsFrameTick 恒真，MenuBar 一存在就每帧空转（实测 219ms/3s）。
				RegisterAnimationSlot(L"flyoutAlpha", 0.0f);
				RegisterAnimationSlot(L"hoverAlpha", 0.0f);
				RegisterAnimationSlot(L"popupAlpha", 0.0f);
			}

			// R42⑤：离开“父行 ∪ flyout”后延时收起；只在这段时间里要帧 tick。
			// R46/R47：menuAlpha 的淡出也要帧驱动，否则动画最后停在 0.01 上，
			// 收起后顶部标签会留下一层 2/255 的残影（diff 不为 0）。
			// R48：只有真有动画（或真的还在等 120ms 收起）时才返回 true；
			// 停稳后必须为 false，否则窗口静止时空转。
			bool WantsFrameTick() const override {
				if (!bandActiveValue_) {
					// band 抑制：弹层已关闭，只剩 menuAlpha 淡出还在跑；停稳立即 false。
					return IsAnimating() || flyoutCloseAtMs_.load(std::memory_order_relaxed) != 0;
				}
				return flyoutCloseAtMs_.load(std::memory_order_relaxed) != 0
					|| IsAnimating()
					|| AnimationSlotValue(L"menuAlpha", 0.0f) > 0.001f
					|| AnimationSlotValue(L"popupAlpha", 0.0f) > 0.01f
					|| AnimationSlotValue(L"flyoutAlpha", 0.0f) > 0.01f;
			}

			[[nodiscard]] float MenuAlpha() const {
				return AnimationSlotValue(L"menuAlpha", active_ || open_ >= 0 ? 1.0f : 0.0f);
			}
			CursorKind Cursor() const override { return CursorKind::Arrow; }

			void SetItems(std::vector<Entry> items) {
				items_ = std::move(items);
				metricsValid_ = false;
				if (open_ >= static_cast<int>(items_.size())) {
					Close();
				}
				BuildRows();
				MarkContentChanged();
			}

			[[nodiscard]] const std::vector<Entry>& Items() const { return items_; }

			bool HasOpenPopup() const override { return open_ >= 0; }

			// 5f-2b（R35）：菜单默认不画（v1 的 caption 带静止时只显示标题），
			// 悬停 / 展开时才出现；标题层读这个值淡出标题。
			[[nodiscard]] bool IsActive() const { return active_ || open_ >= 0; }
			bool CapturePointerOutsidePopup() const override { return true; }

			[[nodiscard]] D2D1_POINT_2F HostLogicalSize() const {
				RECT client{};
				HWND foreground = GetForegroundWindow();
				if (foreground != nullptr && GetClientRect(foreground, &client)) {
					const float scale = GetDpiForWindow(foreground) / 96.0f;
					return D2D1::Point2F(static_cast<float>(client.right) / scale,
						static_cast<float>(client.bottom) / scale);
				}
				return D2D1::Point2F(4096.0f, 4096.0f);
			}

			[[nodiscard]] D2D1_RECT_F FlyoutRect() const {
				if (openChild_ < 0 || openChild_ >= static_cast<int>(rows_.size())) {
					return D2D1::RectF();
				}
				const Row& parent = rows_[static_cast<size_t>(openChild_)];
				if (!parent.hasChildren) {
					return D2D1::RectF();
				}
				const D2D1_RECT_F popup = PopupRect();
				float rowTop = popup.top + kPopupPadding;
				for (int index = 0; index < openChild_; ++index) {
					rowTop += rows_[static_cast<size_t>(index)].separator ? kSeparatorHeight : kRowHeight;
				}
				float flyWidth = 200.0f;
				float flyHeight = kPopupPadding * 2.0f;
				for (const Entry& child : parent.children) {
					flyWidth = (std::max)(flyWidth, MeasureTextWidth(dwriteFactory_.Get(), topFormat_.Get(), child.text) + 48.0f);
					flyHeight += child.separator ? kSeparatorHeight : kRowHeight;
				}
				// 6c：按窗口可视区判断——右侧不足翻左，底部溢出上移。
				const D2D1_POINT_2F host = HostLogicalSize();
				float left = popup.right - 2.0f;
				if (left + flyWidth > host.x) {
					left = popup.left - flyWidth + 2.0f;
				}
				float top = rowTop;
				if (top + flyHeight > host.y) {
					top = (std::max)(8.0f, host.y - flyHeight - 8.0f);
				}
				return D2D1::RectF(left, top, left + flyWidth, top + flyHeight);
			}

			[[nodiscard]] int FlyoutIndexAt(D2D1_POINT_2F point) const {
				if (openChild_ < 0 || openChild_ >= static_cast<int>(rows_.size())) {
					return -1;
				}
				const D2D1_RECT_F fly = FlyoutRect();
				if (fly.right <= fly.left || !PointInRect(fly, point)) {
					return -1;
				}
				float y = fly.top + kPopupPadding;
				const auto& children = rows_[static_cast<size_t>(openChild_)].children;
				for (size_t index = 0; index < children.size(); ++index) {
					const float height = children[index].separator ? kSeparatorHeight : kRowHeight;
					if (!children[index].separator && point.y >= y && point.y < y + height) {
						return static_cast<int>(index);
					}
					y += height;
				}
				return -1;
			}

			bool PopupHitTest(D2D1_POINT_2F point) const override {
				if (open_ < 0 || !bandActiveValue_) {
					return false;
				}
				if (TopItemIndexAt(point) >= 0) {
					return true;
				}
				return RowIndexAt(point) >= 0 || PointInRect(FlyoutRect(), point);
			}

			bool HitTest(ID2D1Factory1*, D2D1_POINT_2F point) const override {
				if (!Visible() || !bandActiveValue_) {
					return false;
				}
				// 整条菜单带都可命中：静止时标签不可见，但鼠标进入任意位置都激活菜单
				//（v1 的行为）；具体点击仍由 TopItemIndexAt/RowIndexAt 决定。
				return ContainsPoint(point) || RowIndexAt(point) >= 0
					|| PointInRect(FlyoutRect(), point);
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				if (!bandActiveValue_) {
					return;
				}
				const int top = TopItemIndexAt(point);
				if (top >= 0) {
					if (open_ == top) {
						Close();
					}
					else {
						Open(top);
					}
					return;
				}
				if (open_ >= 0) {
					const int flyRow = FlyoutIndexAt(point);
					if (flyRow >= 0) {
						pressedFlyoutRow_ = flyRow;
						return;
					}
					pressedRow_ = RowIndexAt(point);
					if (pressedRow_ >= 0 && rows_[static_cast<size_t>(pressedRow_)].hasChildren) {
						// R43：点击有子项的父行什么都不做（展开/折叠只由 hover 决定）。
						pressedRow_ = -1;
						return;
					}
					if (pressedRow_ < 0) {
						// 指针在弹层里（不在 band 内）→ 关闭并回标题态。
						Close();
						DeactivateBand();
					}
				}
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				if (!bandActiveValue_) {
					return;
				}
				if (open_ >= 0 && pressedFlyoutRow_ >= 0) {
					const int flyRow = FlyoutIndexAt(point);
					if (flyRow == pressedFlyoutRow_ && openChild_ >= 0) {
						const auto& children = rows_[static_cast<size_t>(openChild_)].children;
						if (flyRow < static_cast<int>(children.size()) && children[static_cast<size_t>(flyRow)].enabled) {
							const int command = children[static_cast<size_t>(flyRow)].command;
							const std::wstring text = children[static_cast<size_t>(flyRow)].text;
							Close();
							DeactivateBand();
							if (command != 0 && onTriggered_) {
								onTriggered_(command, text);
							}
						}
					}
					pressedFlyoutRow_ = -1;
					return;
				}
				if (open_ >= 0 && pressedRow_ >= 0) {
					const int row = RowIndexAt(point);
					if (row == pressedRow_) {
						ActivateRow(row);
					}
					pressedRow_ = -1;
					return;
				}
				pressedRow_ = -1;
			}

			void OnPointerHover(D2D1_POINT_2F point) override {
				if (!bandActiveValue_) {
					return;
				}
				if (!ContainsPoint(point) && RowIndexAt(point) < 0 && FlyoutIndexAt(point) < 0) {
					// R42⑤：指针在“父行 ∪ flyout”之外 → 120ms 后依次收起。
					if (open_ >= 0) {
						flyoutCloseAtMs_.store(GetTickCount64() + 120, std::memory_order_relaxed);
					}
					if (open_ < 0 && active_) {
						active_ = false;
						hoverTop_ = -1;
						AnimateSlot(L"menuAlpha", 0.0f, 0.18);
						MarkDirty();
					}
					return;
				}
				flyoutCloseAtMs_.store(0, std::memory_order_relaxed);
				if (open_ < 0 && !active_) {
					active_ = true;
					AnimateSlot(L"menuAlpha", 1.0f, 0.18);
					MarkDirty();
				}
				const int top = TopItemIndexAt(point);
				const int row = RowIndexAt(point);
				bool dirty = false;
				if (top >= 0) {
					if (hoverTop_ != top) {
						hoverTop_ = top;
						dirty = true;
					}
					if (open_ >= 0 && top != open_) {
						Open(top);
						dirty = true;
					}
				}
				else if (open_ < 0 && hoverTop_ != -1) {
					hoverTop_ = -1;
					dirty = true;
				}
				if (row >= 0 && rows_[static_cast<size_t>(row)].hasChildren) {
					if (openChild_ != row) {
						openChild_ = row;
						AnimateSlot(L"flyoutAlpha", 1.0f, 0.17);
						dirty = true;
					}
				}
				else if (row >= 0 && openChild_ >= 0) {
					openChild_ = -1;
					AnimateSlot(L"flyoutAlpha", 0.0f, 0.17);
					dirty = true;
				}
				int flyRow = FlyoutIndexAt(point);
				if (flyRow >= 0 && openChild_ >= 0) {
					const auto& children = rows_[static_cast<size_t>(openChild_)].children;
					// R43.2: a disabled row is visible but must never show the hover fill.
					if (flyRow >= static_cast<int>(children.size()) || !children[static_cast<size_t>(flyRow)].enabled) {
						flyRow = -1;
					}
				}
				if (flyRow >= 0 && flyRow != flyoutHover_) {
					flyoutHover_ = flyRow;
					dirty = true;
				}
				else if (flyRow < 0 && flyoutHover_ >= 0) {
					flyoutHover_ = -1;
					dirty = true;
				}
				if (row != hoverRow_) {
					hoverRow_ = row;
					if (row >= 0) {
						keyboardRow_ = row;
					}
					dirty = true;
				}
				if (dirty) {
					AnimateSlot(L"hoverAlpha", (hoverRow_ >= 0 || flyoutHover_ >= 0) ? 1.0f : 0.0f, 0.10);
					MarkDirty();
				}
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				if (!hovered) {
					// R47：弹层关闭后宿主可能因命中索引重建误报一次 hover=false。
					// 以真实光标位置复核：指针仍在 band 内就保持菜单态（弹层关闭 ≠ band 失活）。
					if (PointerInsideBandNow()) {
						return;
					}
				}
				if (!hovered && open_ >= 0) {
					flyoutCloseAtMs_.store(GetTickCount64() + 120, std::memory_order_relaxed);
				}
				else if (hovered) {
					flyoutCloseAtMs_.store(0, std::memory_order_relaxed);
				}
				if (!hovered && open_ < 0 && (hoverTop_ != -1 || active_)) {
					hoverTop_ = -1;
					active_ = false;
					AnimateSlot(L"menuAlpha", 0.0f, 0.18);
					MarkDirty();
				}
			}

			bool PointerInsideBandNow() const {
				// 组件没有 HWND：以当前前台窗口（必须是本进程）作为坐标系。
				// 窗口失去前台时返回 false —— 那本来就该收起菜单（R39）。
				HWND foreground = GetForegroundWindow();
				if (foreground == nullptr) {
					return false;
				}
				DWORD pid = 0;
				GetWindowThreadProcessId(foreground, &pid);
				if (pid != GetCurrentProcessId()) {
					return false;
				}
				POINT cursor{};
				if (!GetCursorPos(&cursor) || !ScreenToClient(foreground, &cursor)) {
					return false;
				}
				const float scale = GetDpiForWindow(foreground) / 96.0f;
				if (scale <= 0.0f) {
					return false;
				}
				return ContainsPoint(D2D1::Point2F(cursor.x / scale, cursor.y / scale));
			}

			bool HandleMenuKey(WPARAM key, const KeyModifiers& modifiers) override {
				return HandleKey(key, modifiers);
			}
			bool HandleMenuAccelerator(WPARAM key, const KeyModifiers& modifiers) override {
				return HandleAccelerator(key, modifiers);
			}
			void CloseMenu() override {
				Close();
				DeactivateBand();
			}

			void OpenMenuAt(D2D1_POINT_2F point) override {
				if (!bandActiveValue_) {
					return;
				}
				EnsureMetrics();
				const int index = TopItemIndexAt(point);
				if (index < 0) {
					// R39⑤/R40e：点在 band 空白（弹层外）→ 收起已展开的菜单；没有展开则无动作。
					if (open_ >= 0) {
						Close();
						MarkDirty();
					}
					return;
				}
				// R40：点击是 toggle——点已展开的同一项就收起，点别的项才切换/展开。
				if (open_ == index) {
					Close();
				}
				else {
					Open(index);
				}
				MarkDirty();
			}

			bool HandleKey(WPARAM key, const KeyModifiers&) {
				if (!bandActiveValue_ || open_ < 0) {
					return false;
				}
				if (key == VK_RIGHT) {
					const int row = keyboardRow_ >= 0 ? keyboardRow_ : hoverRow_;
					if (row >= 0 && row < static_cast<int>(rows_.size()) && rows_[static_cast<size_t>(row)].hasChildren) {
						openChild_ = row;
						keyboardFlyoutRow_ = -1;
						const auto& children = rows_[static_cast<size_t>(row)].children;
						for (size_t childIndex = 0; childIndex < children.size(); ++childIndex) {
							if (!children[childIndex].separator && children[childIndex].enabled) {
								keyboardFlyoutRow_ = static_cast<int>(childIndex);
								break;
							}
						}
						AnimateSlot(L"flyoutAlpha", 1.0f, 0.10);
						MarkDirty();
						return true;
					}
				}
				if ((key == VK_ESCAPE || key == VK_LEFT) && openChild_ >= 0) {
					openChild_ = -1;   // R42：←/Esc 先逐级关 flyout
					keyboardFlyoutRow_ = -1;
					MarkDirty();
					return true;
				}
				// R43⑤：键盘焦点在 flyout 子项内时，↑↓ 只在子项间移动、Enter 触发、← 回父行。
				if (openChild_ >= 0 && keyboardFlyoutRow_ >= 0) {
					const auto& children = rows_[static_cast<size_t>(openChild_)].children;
					if (key == VK_DOWN || key == VK_UP) {
						int index = keyboardFlyoutRow_;
						for (size_t step = 0; step < children.size(); ++step) {
							index += key == VK_DOWN ? 1 : -1;
							if (index < 0) { index = static_cast<int>(children.size()) - 1; }
							if (index >= static_cast<int>(children.size())) { index = 0; }
							if (!children[static_cast<size_t>(index)].separator && children[static_cast<size_t>(index)].enabled) {
								keyboardFlyoutRow_ = index;
								MarkDirty();
								return true;
							}
						}
						return true;
					}
					if (key == VK_RETURN && keyboardFlyoutRow_ < static_cast<int>(children.size())) {
						const auto& child = children[static_cast<size_t>(keyboardFlyoutRow_)];
						if (child.enabled) {
							const int command = child.command;
							const std::wstring text = child.text;
							Close();
							DeactivateBand();
							if (command != 0 && onTriggered_) {
								onTriggered_(command, text);
							}
						}
						return true;
					}
				}
				switch (key) {
				case VK_ESCAPE:
					// R47：Esc 退出菜单态（指针可能还在 band 内，但键盘路径要求回标题）。
					Close();
					DeactivateBand();
					return true;
				case VK_LEFT:
					SwitchTop(-1);
					return true;
				case VK_RIGHT:
					SwitchTop(+1);
					return true;
				case VK_UP:
					MoveSelection(-1);
					return true;
				case VK_DOWN:
					MoveSelection(+1);
					return true;
				case VK_HOME:
					SelectFirstRow(1);
					return true;
				case VK_END:
					SelectFirstRow(-1);
					return true;
				case VK_RETURN:
				case VK_SPACE:
					ActivateRow(keyboardRow_ >= 0 ? keyboardRow_ : 0);
					return true;
				default:
					return false;
				}
			}

			bool HandleAccelerator(WPARAM key, const KeyModifiers& modifiers) {
				if (!bandActiveValue_) {
					return false;
				}
				if (!modifiers.alt || key < L'A' || key > L'Z') {
					return false;
				}
				const wchar_t letter = static_cast<wchar_t>(key);
				for (size_t index = 0; index < items_.size(); ++index) {
					const Entry& item = items_[index];
					const wchar_t accel = item.accelerator != 0 ? static_cast<wchar_t>(towupper(item.accelerator)) : 0;
					if (item.enabled && !item.separator && accel == letter) {
						Open(static_cast<int>(index));
						keyboardRow_ = FirstSelectableRow();
						MarkDirty();
						return true;
					}
				}
				return false;
			}

			void Render(ID2D1DeviceContext* context) override {
				if (!context || !Visible() || items_.empty()) {
					return;
				}
				// R42⑤：弹层打开期间每帧轮询光标（不依赖 hover 路由）；离开“父行 ∪ flyout”
				// 120ms 后收起。GetCursorPos 只在弹层打开时调用。
				if (open_ >= 0) {
					POINT cursor{};
					HWND foreground = GetForegroundWindow();
					if (foreground != nullptr && GetCursorPos(&cursor)) {
						ScreenToClient(foreground, &cursor);
						const float scale = GetDpiForWindow(foreground) / 96.0f;
						const D2D1_POINT_2F point{ static_cast<float>(cursor.x) / scale, static_cast<float>(cursor.y) / scale };
						const bool inside = ContainsPoint(point) || RowIndexAt(point) >= 0
							|| PointInRect(FlyoutRect(), point);
						const int64_t now = GetTickCount64();
						if (inside) {
							flyoutCloseAtMs_.store(0, std::memory_order_relaxed);
						}
						else if (flyoutCloseAtMs_.load(std::memory_order_relaxed) == 0) {
							flyoutCloseAtMs_.store(now + 120, std::memory_order_relaxed);
						}
						else if (now >= flyoutCloseAtMs_.load(std::memory_order_relaxed)) {
							flyoutCloseAtMs_.store(0, std::memory_order_relaxed);
							Close();
							DeactivateBand();
						}
					}
				}
				EnsureMetrics();
				const float menuAlpha = MenuAlpha();
				const float popupAlpha = AnimationSlotValue(L"popupAlpha", open_ >= 0 ? 1.0f : 0.0f);
				const float flyoutAlpha = AnimationSlotValue(L"flyoutAlpha", openChild_ >= 0 ? 1.0f : 0.0f);
				if (menuAlpha <= 0.01f && open_ < 0) {
					return;  // 静止：只显示标题（v1 的 caption 带），菜单不占像素
				}
				for (size_t index = 0; index < items_.size(); ++index) {
					const float left = bounds_.left + topLefts_[index];
					const float right = left + topWidths_[index];
					const bool active = open_ == static_cast<int>(index) || hoverTop_ == static_cast<int>(index);
					if (active) {
						context->FillRoundedRectangle(
							D2D1::RoundedRect(D2D1::RectF(left, bounds_.top, right, bounds_.bottom), 4.0f, 4.0f),
							PrepareSharedBrush(context, SharedBrushSlot::Primary, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.10f)));
					}
					const auto color = ApplyBrushOpacity(items_[index].enabled ? textColor_ : ApplyBrushOpacity(textColor_, 0.45f), menuAlpha);
					DrawText(context, items_[index].text, topFormat_.Get(),
						D2D1::RectF(left + kTopPadding, bounds_.top, right - kTopPadding, bounds_.bottom), color);
				}
				if (open_ >= 0) {
					RenderPopup(context, menuAlpha * popupAlpha, (1.0f - popupAlpha) * 4.0f);
					RenderFlyout(context, menuAlpha * flyoutAlpha, (1.0f - flyoutAlpha) * 4.0f);
				}
			}

		private:
			static constexpr float kTopPadding = 10.0f;
			static constexpr float kPopupPadding = 6.0f;
			static constexpr float kRowHeight = 30.0f;
			static constexpr float kSeparatorHeight = 9.0f;
			static constexpr float kPopupTextLeft = 20.0f;
			static constexpr float kPopupTextRight = 16.0f;

			struct Row {
				std::wstring text;
				std::wstring shortcut;
				bool separator = false;
				bool enabled = true;
				bool checked = false;
				int command = 0;
				bool child = false;
				bool hasChildren = false;
				std::vector<Entry> children;
			};

			void EnsureMetrics() const {
				if (metricsValid_) {
					return;
				}
				topLefts_.assign(items_.size(), 0.0f);
				topWidths_.assign(items_.size(), 0.0f);
				float x = 0.0f;
				for (size_t index = 0; index < items_.size(); ++index) {
					const float textWidth = MeasureTextWidth(dwriteFactory_.Get(), topFormat_.Get(), items_[index].text);
					topLefts_[index] = x;
					topWidths_[index] = textWidth + kTopPadding * 2.0f;
					x += topWidths_[index];
				}
				metricsValid_ = true;
			}

			void BuildRows() {
				rows_.clear();
				popupWidth_ = 160.0f;
				if (open_ < 0 || open_ >= static_cast<int>(items_.size())) {
					return;
				}
				float widest = 0.0f;
				for (const Entry& child : items_[static_cast<size_t>(open_)].children) {
					if (child.separator) {
						Row row;
						row.separator = true;
						rows_.push_back(row);
						continue;
					}
					Row row;
					row.text = child.text;
					row.shortcut = child.shortcut;
					row.enabled = child.enabled;
					row.checked = child.checked;
					row.command = child.command;
					widest = (std::max)(widest, RowWidth(row));
					row.hasChildren = !child.children.empty();
					row.children = child.children;
					rows_.push_back(row);
				}
				popupWidth_ = (std::max)(160.0f, widest + kPopupTextLeft + kPopupTextRight);
			}

			[[nodiscard]] float RowWidth(const Row& row) const {
				if (row.separator) {
					return 0.0f;
				}
				const float textWidth = MeasureTextWidth(dwriteFactory_.Get(), topFormat_.Get(), row.text);
				const float shortcutWidth = row.shortcut.empty() ? 0.0f
					: MeasureTextWidth(dwriteFactory_.Get(), shortcutFormat_.Get(), row.shortcut) + 24.0f;
				return textWidth + shortcutWidth;
			}

			[[nodiscard]] float PopupHeight() const {
				float height = kPopupPadding * 2.0f;
				for (const Row& row : rows_) {
					height += row.separator ? kSeparatorHeight : kRowHeight;
				}
				return height;
			}

			[[nodiscard]] D2D1_RECT_F PopupRect() const {
				if (open_ < 0 || open_ >= static_cast<int>(topLefts_.size())) {
					return D2D1::RectF();
				}
				float left = bounds_.left + topLefts_[static_cast<size_t>(open_)];
				float top = bounds_.bottom;
				const float height = PopupHeight();
				// 6c: keep the popup inside the host viewport. A menu bar placed at the
				// bottom of the window (ui_menu_test) must open upwards; a menu near the
				// right edge must not run off-screen horizontally.
				const D2D1_POINT_2F host = HostLogicalSize();
				constexpr float kEdge = 8.0f;
				if (top + height > host.y - kEdge) {
					// Prefer opening directly above the bar, so the popup never covers
					// its own menu items; only clamp to the viewport when even that
					// would leave the screen.
					top = (std::max)(kEdge, (std::min)(bounds_.top, host.y - kEdge) - height);
				}
				if (left + popupWidth_ > host.x - kEdge) {
					left = (std::max)(kEdge, host.x - kEdge - popupWidth_);
				}
				return D2D1::RectF(left, top, left + popupWidth_, top + height);
			}

			[[nodiscard]] int TopItemIndexAt(D2D1_POINT_2F point) const {
				EnsureMetrics();
				if (point.y < bounds_.top || point.y > bounds_.bottom) {
					return -1;
				}
				const float x = point.x - bounds_.left;
				for (size_t index = 0; index < topLefts_.size(); ++index) {
					if (x >= topLefts_[index] && x < topLefts_[index] + topWidths_[index]) {
						return static_cast<int>(index);
					}
				}
				return -1;
			}

			[[nodiscard]] int RowIndexAt(D2D1_POINT_2F point) const {
				EnsureMetrics();
				if (open_ < 0) {
					return -1;
				}
				const D2D1_RECT_F popup = PopupRect();
				if (!PointInRect(popup, point)) {
					return -1;
				}
				float y = popup.top + kPopupPadding;
				for (size_t index = 0; index < rows_.size(); ++index) {
					const float height = rows_[index].separator ? kSeparatorHeight : kRowHeight;
					if (point.y >= y && point.y < y + height) {
						return rows_[index].separator ? -1 : static_cast<int>(index);
					}
					y += height;
				}
				return -1;
			}

			void RenderPopup(ID2D1DeviceContext* context, float alpha, float dy) {
				// R46 #3：背景/描边/分隔线/高亮/文字/快捷键全部乘同一个 alpha，
				// 否则动画期间会出现"文字先出现、背景后出现"。
				D2D1_RECT_F popup = PopupRect();
				popup.top += dy;
				popup.bottom += dy;
				context->FillRoundedRectangle(D2D1::RoundedRect(popup, 8.0f, 8.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_, alpha));
				context->DrawRoundedRectangle(D2D1::RoundedRect(popup, 8.0f, 8.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, alpha), 1.0f);

				float y = popup.top + kPopupPadding;
				for (size_t index = 0; index < rows_.size(); ++index) {
					const Row& row = rows_[index];
					const float height = row.separator ? kSeparatorHeight : kRowHeight;
					if (row.separator) {
						const float lineY = y + height * 0.5f;
						context->DrawLine(D2D1::Point2F(popup.left + 10.0f, lineY),
							D2D1::Point2F(popup.right - 10.0f, lineY),
							PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.7f * alpha), 1.0f);
						y += height;
						continue;
					}
					if (row.enabled && (static_cast<int>(index) == keyboardRow_ || static_cast<int>(index) == hoverRow_)) {
						context->FillRoundedRectangle(
							D2D1::RoundedRect(D2D1::RectF(popup.left + 4.0f, y + 2.0f, popup.right - 4.0f, y + height - 2.0f), 5.0f, 5.0f),
							PrepareSharedBrush(context, SharedBrushSlot::Primary, textColor_,
								0.10f * AnimationSlotValue(L"hoverAlpha", 1.0f) * alpha));
					}
					if (row.checked) {
						DrawText(context, L"\u2713", topFormat_.Get(),
							D2D1::RectF(popup.left + 6.0f, y, popup.left + kPopupTextLeft, y + height),
							ApplyBrushOpacity(textColor_, alpha));
					}
					const D2D1_COLOR_F color = ApplyBrushOpacity(
						row.enabled ? textColor_ : ApplyBrushOpacity(textColor_, 0.45f), alpha);
					DrawText(context, row.text, topFormat_.Get(),
						D2D1::RectF(popup.left + kPopupTextLeft, y, popup.right - kPopupTextRight, y + height), color);
					if (row.hasChildren) {
						DrawText(context, L"\u203A", topFormat_.Get(),
							D2D1::RectF(popup.right - 20.0f, y, popup.right - 4.0f, y + height), color);
					}
					if (!row.shortcut.empty()) {
						DrawText(context, row.shortcut, shortcutFormat_.Get(),
							D2D1::RectF(popup.left + kPopupTextLeft, y, popup.right - kPopupTextRight, y + height),
							ApplyBrushOpacity(row.enabled ? mutedTextColor_ : ApplyBrushOpacity(mutedTextColor_, 0.45f), alpha));
					}
					y += height;
				}
			}

			void RenderFlyout(ID2D1DeviceContext* context, float alpha, float dx) {
				if (openChild_ < 0 || openChild_ >= static_cast<int>(rows_.size())) {
					return;
				}
				const Row& parent = rows_[static_cast<size_t>(openChild_)];
				if (!parent.hasChildren) {
					return;
				}
				D2D1_RECT_F fly = FlyoutRect();
				fly.left += dx;
				fly.right += dx;
				if (fly.right <= fly.left || fly.bottom <= fly.top) {
					return;
				}
				context->FillRoundedRectangle(D2D1::RoundedRect(fly, 8.0f, 8.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_, alpha));
				context->DrawRoundedRectangle(D2D1::RoundedRect(fly, 8.0f, 8.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, alpha), 1.0f);
				float y = fly.top + kPopupPadding;
				for (const Entry& child : parent.children) {
					const float height = child.separator ? kSeparatorHeight : kRowHeight;
					if (child.separator) {
						context->DrawLine(D2D1::Point2F(fly.left + 10.0f, y + height * 0.5f),
							D2D1::Point2F(fly.right - 10.0f, y + height * 0.5f),
							PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.7f * alpha), 1.0f);
					}
					else {
						const int childIndex = static_cast<int>(&child - parent.children.data());
						if (child.enabled && (childIndex == flyoutHover_ || childIndex == keyboardFlyoutRow_)) {
							context->FillRoundedRectangle(
								D2D1::RoundedRect(D2D1::RectF(fly.left + 4.0f, y + 2.0f, fly.right - 4.0f, y + height - 2.0f), 5.0f, 5.0f),
								PrepareSharedBrush(context, SharedBrushSlot::Primary, textColor_,
									0.10f * AnimationSlotValue(L"hoverAlpha", 1.0f) * alpha));
						}
						const D2D1_COLOR_F color = ApplyBrushOpacity(
							child.enabled ? textColor_ : ApplyBrushOpacity(textColor_, 0.45f), alpha);
						DrawText(context, child.text, topFormat_.Get(),
							D2D1::RectF(fly.left + kPopupTextLeft, y, fly.right - kPopupTextRight, y + height), color);
						if (!child.shortcut.empty()) {
							DrawText(context, child.shortcut, shortcutFormat_.Get(),
								D2D1::RectF(fly.left + kPopupTextLeft, y, fly.right - kPopupTextRight, y + height),
								ApplyBrushOpacity(child.enabled ? mutedTextColor_ : ApplyBrushOpacity(mutedTextColor_, 0.45f), alpha));
						}
					}
					y += height;
				}
			}

			void DrawText(ID2D1DeviceContext* context, std::wstring_view text, IDWriteTextFormat* format,
				const D2D1_RECT_F& rect, const D2D1_COLOR_F& color) {
				if (!context || !format || text.empty()) {
					return;
				}
				auto* layout = layoutCache_.GetOrCreate(dwriteFactory_.Get(), format, text,
					rect.right - rect.left, rect.bottom - rect.top, nullptr, {}, DWRITE_WORD_WRAPPING_NO_WRAP);
				auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, color);
				if (layout && brush) {
					context->DrawTextLayout(D2D1::Point2F(rect.left, rect.top), layout, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
			}

			void Open(int index) {
				if (index < 0 || index >= static_cast<int>(items_.size()) || !items_[static_cast<size_t>(index)].enabled) {
					return;
				}
				const int previous = open_;
				open_ = index;
				active_ = true;
				AnimateSlot(L"menuAlpha", 1.0f, 0.18);
				AnimateSlot(L"popupAlpha", 1.0f, 0.17);
				hoverTop_ = index;
				hoverRow_ = -1;
				keyboardRow_ = -1;
				BuildRows();
				openChild_ = -1;
				keyboardFlyoutRow_ = -1;
				if (previous >= 0 && previous != index && onClosed_) {
					onClosed_(previous);
				}
				if (onOpened_) {
					onOpened_(index, items_[static_cast<size_t>(index)].text);
				}
				MarkContentChanged();
			}

			void Close() {
				if (open_ < 0) {
					return;
				}
				const int previous = open_;
				AnimateSlot(L"popupAlpha", 0.0f, 0.17);
				open_ = -1;
				openChild_ = -1;
				keyboardFlyoutRow_ = -1;
				// R47：Close() 只收弹层，**不**改 active_/menuAlpha。band 是标题态还是
				// 菜单态由“指针是否在 band 内”决定；指针还停在菜单项上时再点一次关闭，
				// 必须保持菜单态（否则弹层消失的同时标题闪回来）。
				hoverRow_ = -1;
				keyboardRow_ = -1;
				pressedRow_ = -1;
				rows_.clear();
				if (onClosed_) {
					onClosed_(previous);
				}
				MarkContentChanged();
			}

			// R47：指针真的离开 band / 键盘失焦 / 选中命令后才回标题态。
			void DeactivateBand() {
				active_ = false;
				hoverTop_ = -1;
				hoverRow_ = -1;
				openChild_ = -1;
				keyboardRow_ = -1;
				keyboardFlyoutRow_ = -1;
				pressedRow_ = -1;
				pressedFlyoutRow_ = -1;
				flyoutHover_ = -1;
				AnimateSlot(L"menuAlpha", 0.0f, 0.18);
				MarkDirty();
			}

			// R47：bandActive 的唯一落点。true → 标签 150ms 淡入（反向从当前进度）；
			// false → 先收弹层，再淡出标签；之后不命中、不参与键盘、不要帧。
			void SyncBandActive() {
				const bool wanted = bandActive.Get();
				if (wanted == bandActiveValue_) {
					return;
				}
				bandActiveValue_ = wanted;
				if (wanted) {
					active_ = true;
					AnimateSlot(L"menuAlpha", 1.0f, 0.15);
					MarkDirty();
					return;
				}
				flyoutCloseAtMs_.store(0, std::memory_order_relaxed);
				if (open_ >= 0) {
					Close();
				}
				active_ = false;
				hoverTop_ = -1;
				hoverRow_ = -1;
				openChild_ = -1;
				keyboardRow_ = -1;
				keyboardFlyoutRow_ = -1;
				pressedRow_ = -1;
				pressedFlyoutRow_ = -1;
				flyoutHover_ = -1;
				AnimateSlot(L"menuAlpha", 0.0f, 0.15);
				MarkDirty();
			}

			void SwitchTop(int direction) {
				if (items_.empty()) {
					return;
				}
				int index = open_;
				for (size_t step = 0; step < items_.size(); ++step) {
					index = (index + direction + static_cast<int>(items_.size())) % static_cast<int>(items_.size());
					if (items_[static_cast<size_t>(index)].enabled) {
						Open(index);
						keyboardRow_ = FirstSelectableRow();
						return;
					}
				}
			}

			[[nodiscard]] int FirstSelectableRow() const {
				for (size_t index = 0; index < rows_.size(); ++index) {
					if (!rows_[index].separator && rows_[index].enabled) {
						return static_cast<int>(index);
					}
				}
				return -1;
			}

			void MoveSelection(int direction) {
				if (rows_.empty()) {
					return;
				}
				int index = keyboardRow_ >= 0 ? keyboardRow_ : FirstSelectableRow();
				for (size_t step = 0; step < rows_.size(); ++step) {
					index += direction;
					if (index < 0) {
						index = static_cast<int>(rows_.size()) - 1;
					}
					else if (index >= static_cast<int>(rows_.size())) {
						index = 0;
					}
					if (!rows_[static_cast<size_t>(index)].separator && rows_[static_cast<size_t>(index)].enabled) {
						keyboardRow_ = index;
						hoverRow_ = index;
						MarkDirty();
						return;
					}
				}
			}

			void SelectFirstRow(int direction) {
				if (rows_.empty()) {
					return;
				}
				int index = direction > 0 ? 0 : static_cast<int>(rows_.size()) - 1;
				for (size_t step = 0; step < rows_.size(); ++step) {
					if (!rows_[static_cast<size_t>(index)].separator && rows_[static_cast<size_t>(index)].enabled) {
						keyboardRow_ = index;
						hoverRow_ = index;
						MarkDirty();
						return;
					}
					index += direction;
					if (index < 0 || index >= static_cast<int>(rows_.size())) {
						return;
					}
				}
			}

			void ActivateRow(int index) {
				if (index < 0 || index >= static_cast<int>(rows_.size())) {
					return;
				}
				const Row& row = rows_[static_cast<size_t>(index)];
				if (row.separator || !row.enabled) {
					return;
				}
				const int command = row.command;
				const std::wstring text = row.text;
				Close();
				DeactivateBand();
				if (command != 0 && onTriggered_) {
					onTriggered_(command, text);
				}
			}

			struct OwnedStorage {
				OwnedStorage() = default;
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			Events& events_;

			// items / bandActive 与 Options 双向同步（外壳两个视图都可写）。
			void WireProperties() {
				options_.items.AddOnDirty([this]() { SetItems(options_.items.Get()); });
				options_.bandActive.AddOnDirty([this]() { bandActive = options_.bandActive.Get(); });
				bandActive.AddOnDirty([this]() { options_.bandActive.StoreSilently(bandActive.Get()); });
			}

			std::vector<Entry> items_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> topFormat_;
			ComPtr<IDWriteTextFormat> shortcutFormat_;
			D2D1_COLOR_F surfaceColor_{};
			D2D1_COLOR_F outlineColor_{};
			D2D1_COLOR_F textColor_{};
			D2D1_COLOR_F mutedTextColor_{};
			OpenedCallback onOpened_;
			ClosedCallback onClosed_;
			TriggeredCallback onTriggered_;

			mutable bool metricsValid_ = false;
			mutable std::atomic<int64_t> flyoutCloseAtMs_{0};
			mutable std::vector<float> topLefts_;
			mutable std::vector<float> topWidths_;
			std::vector<Row> rows_;
			int openChild_ = -1;    // R38：当前展开的父行（rows_ 下标）
			int flyoutHover_ = -1;
			int pressedFlyoutRow_ = -1;
			int keyboardFlyoutRow_ = -1;   // R43⑤：键盘焦点在 flyout 子项时 >=0
			float popupWidth_ = 160.0f;

			bool active_ = false;
			// R47：app 写的 band 激活门；false 时标签不画、不命中、不要帧。
			// 初值 true 只表示“允许激活”，激活仍由指针/Alt 或 bandActive=true 触发。
			bool bandActiveValue_ = true;
			int open_ = -1;
			int hoverTop_ = -1;
			int hoverRow_ = -1;
			int keyboardRow_ = -1;
			int pressedRow_ = -1;
			mutable TextLayoutCache layoutCache_;
		};

	}
}

#endif  // FUSION_UI_COMPONENTS_OVERLAYS_MENU_BAR_HPP
