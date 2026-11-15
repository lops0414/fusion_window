#ifndef FUSION_PLATFORM_DWM_HPP
#define FUSION_PLATFORM_DWM_HPP

// DWM 的唯一入口（AGENTS.md R30）：扩展帧 / 深色模式 / 标题栏与边框颜色 /
// 标题栏按钮矩形 / DwmDefWindowProc 的命中结果，全部集中在这里。
// 只允许 platform 与 ui::App 调用；src/demo.cpp、src/gallery.cpp 禁止再出现 Dwm*。
//
// 线程契约（R27）：
//   | 操作                     | 允许线程 | 同步机制                  | 最坏阻塞 |
//   | Apply（本文件内部）      | 窗口线程 | 无（DWM 调用必须同线程）  | 一次 DWM 调用 |
//   | RequestApply             | 任意     | seqlock 发布 + 投递消息   | 一次原子写 + PostMessage |
//   | TakePending（窗口线程）  | 窗口线程 | seqlock 读（单写者）      | ≤2 次重试 |
//   | ExtendedFrameBounds      | 任意     | 无（只读 DWM 查询）       | 一次 DWM 调用 |
//   | StandardCaptionHeight    | 窗口线程 | 无（只读系统度量）        | 一次 AdjustWindowRectExForDpi |
//   | EnsureCaptionLayout      | 窗口线程（Run 之前） | 无（只追加一次）| 一次 push_back |
//   | PublishCaptionLayout     | 渲染线程 | seqlock 写（单写者）      | 0 |
//   | PublishedCaptionLayout / HitTest | 窗口线程 | seqlock 读        | ≤2 次重试 |
//
// “运行期改 app.frame 也生效”的实现：属性 setter 只做 seqlock 发布 + 投递
// kApplyFrameMessage；真正的 DwmSetWindowAttribute/DwmExtendFrameIntoClientArea
// 在窗口线程的消息里执行，绝不在属性路径上。

#include <d2d1.h>

#include <string>
#include <dwmapi.h>
#include <uxtheme.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <format>
#include <fstream>
#include <memory>
#include <vector>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")

#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif

namespace fusion::platform::dwm {

	struct FrameSpec {
		bool frameless = false;
		bool extendIntoClientArea = false;
		bool customCaption = false;
		// 5f-3：Frameless 下标题栏三键由 ui::TitleBar 的 ImageButton 承担，
		// 平台把 caption 带右侧 captionButtonsWidth 区域返回 HTCLIENT（而不是
		// HTMIN/MAX/CLOSE），其余 caption 带仍返回 HTCAPTION 供拖动。
		bool uiCaptionButtons = false;
		// R35：System + extend 下 caption 带里属于控件的区域（客户区逻辑坐标）。
		// 客户区左上角 = 窗口左上角；命中该矩形返回 HTCLIENT，其余 caption 带
		// 仍是 HTCAPTION（拖动/双击最大化）。空矩形（right<=left）= 不启用。
		D2D1_RECT_F captionContentRect{ 0.0f, 0.0f, 0.0f, 0.0f };
		bool darkMode = false;
		float captionHeightLogical = 36.0f;
		// 约定：alpha == 0 表示“不设置”，保持系统默认颜色。
		D2D1_COLOR_F captionColor{ 0.0f, 0.0f, 0.0f, 0.0f };
		D2D1_COLOR_F borderColor{ 0.0f, 0.0f, 0.0f, 0.0f };
	};

	// 5f-2d（R35）：caption 字体度量。随 DPI/系统主题变化，调用方必须在窗口创建
	// 与 WM_DPICHANGED 时重新取，不要把结果缓存成常量。
	struct CaptionFontMetrics {
		std::wstring face = L"Segoe UI";
		float fontSize = 12.0f;   // DIP（96dpi 基准）
		int weight = 400;
		bool italic = false;
	};

	inline CaptionFontMetrics QueryCaptionFontMetrics(HWND hwnd) {
		CaptionFontMetrics metrics;
		if (hwnd == nullptr) {
			return metrics;
		}
		const UINT dpi = GetDpiForWindow(hwnd);
		NONCLIENTMETRICSW ncm{ sizeof(ncm) };
		if (!SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, dpi)) {
			return metrics;
		}
		metrics.face = ncm.lfCaptionFont.lfFaceName;
		metrics.weight = ncm.lfCaptionFont.lfWeight;
		metrics.italic = ncm.lfCaptionFont.lfItalic != FALSE;
		metrics.fontSize = static_cast<float>(std::abs(ncm.lfCaptionFont.lfHeight)) * 96.0f / static_cast<float>(dpi);
		if (metrics.fontSize < 8.0f) {
			metrics.fontSize = 12.0f;
		}
		return metrics;
	}

	// App 的属性 setter 用：任意线程发布一帧 FrameSpec 并要求窗口线程应用。
	inline constexpr UINT kApplyFrameMessage = WM_APP + 0x7C;

	namespace detail {
		// 单写者（属性 setter，可能换线程但串行）/ 单读者（窗口线程）seqlock。
		// FrameSpec 超过 8 字节，按 R27 用双槽 + 奇偶序号，不用 atomic<shared_ptr>。
		class FrameSlot {
		public:
			void Store(const FrameSpec& value) {
				std::uint64_t seq = seq_.load(std::memory_order_relaxed);
				while (true) {
					if ((seq & 1u) == 0) {
						if (seq_.compare_exchange_weak(seq, seq + 1, std::memory_order_acquire, std::memory_order_relaxed)) {
							break;
						}
					}
					else {
						seq = seq_.load(std::memory_order_relaxed);
					}
				}
				slots_[((seq >> 1) + 1) & 1u] = value;
				seq_.store(seq + 2, std::memory_order_release);
			}

			[[nodiscard]] FrameSpec Load() const {
				for (int attempt = 0; attempt < 3; ++attempt) {
					const std::uint64_t before = seq_.load(std::memory_order_acquire);
					if ((before & 1u) != 0) {
						continue;
					}
					const FrameSpec copy = slots_[(before >> 1) & 1u];
					if (seq_.load(std::memory_order_acquire) == before) {
						return copy;
					}
				}
				// 写者被抢占：返回上一次可能不完整但结构合法的值（不无界自旋）。
				return slots_[(seq_.load(std::memory_order_acquire) >> 1) & 1u];
			}

		private:
			std::atomic<std::uint64_t> seq_{ 0 };
			FrameSpec slots_[2]{};
		};

		inline FrameSlot& Pending() {
			static FrameSlot slot;
			return slot;
		}
	} // namespace detail

	inline void RequestApply(HWND hwnd, const FrameSpec& spec) {
		detail::Pending().Store(spec);
		if (hwnd) {
			PostMessageW(hwnd, kApplyFrameMessage, 0, 0);
		}
	}

	[[nodiscard]] inline FrameSpec TakePending() {
		return detail::Pending().Load();
	}

	inline COLORREF ToColorRef(const D2D1_COLOR_F& color) {
		const auto channel = [](float value) {
			const int scaled = static_cast<int>(value * 255.0f + 0.5f);
			return static_cast<BYTE>(scaled < 0 ? 0 : (scaled > 255 ? 255 : scaled));
		};
		return RGB(channel(color.r), channel(color.g), channel(color.b));
	}

	namespace detail {
		// 每窗口一次性的黑色 hack 状态：类背景刷黑 + 关掉非客户区主题绘制。
		// 只允许窗口线程访问（ApplyFrameStyle 的线程契约见文件头）。
		struct FrameCacheEntry {
			HWND hwnd = nullptr;
			FrameSpec spec{};
			float dpiScale = 0.0f;
			bool blackHackInstalled = false;
		};

		inline std::vector<FrameCacheEntry>& FrameCache() {
			static std::vector<FrameCacheEntry> entries;
			return entries;
		}

		inline bool SameSpec(const FrameSpec& a, const FrameSpec& b) {
			return a.frameless == b.frameless
				&& a.extendIntoClientArea == b.extendIntoClientArea
				&& a.customCaption == b.customCaption
				&& a.darkMode == b.darkMode
				&& a.captionHeightLogical == b.captionHeightLogical
				&& a.captionColor.r == b.captionColor.r
				&& a.captionColor.g == b.captionColor.g
				&& a.captionColor.b == b.captionColor.b
				&& a.captionColor.a == b.captionColor.a
				&& a.borderColor.r == b.borderColor.r
				&& a.borderColor.g == b.borderColor.g
				&& a.borderColor.b == b.borderColor.b
				&& a.borderColor.a == b.borderColor.a;
		}

		inline FrameCacheEntry& CacheFor(HWND hwnd) {
			auto& entries = FrameCache();
			for (FrameCacheEntry& entry : entries) {
				if (entry.hwnd == hwnd) {
					return entry;
				}
			}
			entries.push_back(FrameCacheEntry{ .hwnd = hwnd });
			return entries.back();
		}

		// 黑色 hack 的三条腿之一：类背景刷黑。DWM 的三键是透明合成，
		// caption 带下面必须有不透明黑底；平台不再靠 demo 的首帧 WM_PAINT。
		inline void InstallBlackHack(HWND hwnd, FrameCacheEntry& entry, const FrameSpec& spec) {
			if (entry.blackHackInstalled) {
				return;
			}
			// R13.6：Frameless 下整窗都是客户区，没有需要"垫黑"的 nc band；
			// 而且 SetWindowTheme(hwnd, L"", L"") 会关掉 DWM 的非客户区渲染
			// （实测 DWMWA_NCRENDERING_ENABLED=0，连阴影都没了）。Frameless 跳过。
			if (spec.frameless) {
				entry.blackHackInstalled = true;
				return;
			}
			SetClassLongPtrW(hwnd, GCLP_HBRBACKGROUND,
				reinterpret_cast<LONG_PTR>(GetStockObject(BLACK_BRUSH)));
			// 关掉非客户区主题绘制（Win10/11 的浅色主题会在扩展帧上刷白雾）。
			// 只在自绘标题栏（customCaption）时关；System + 扩展帧还要靠 DWM
			// 画三键，关掉主题会让经典标题栏整条露出来。
			if (spec.customCaption) {
				SetWindowTheme(hwnd, L"", L"");
			}
			entry.blackHackInstalled = true;
		}
	} // namespace detail

	// 窗口线程：把 FrameSpec 落到窗口 + DWM。这是黑色 hack 的唯一入口（R30）：
	//   - 每窗口一次：类背景 BLACK_BRUSH、SetWindowTheme(hwnd, L"", L"")；
	//   - 每次 spec 变化：DwmExtendFrameIntoClientArea / 深色 / 标题栏 / 边框色；
	//   - **幂等**：目标 FrameSpec + dpi 没变就直接返回，不重复调 DWM。
	// System（frameless=false）的 WM_NCCALCSIZE/WM_NCACTIVATE 由平台透传；
	// NCHITTEST 由平台先用 DwmDefWindowProc 兜底（见 ui_window.hpp）。
	inline void ApplyFrameStyle(HWND hwnd, const FrameSpec& spec, float dpiScale) {
		if (!hwnd) {
			return;
		}
		const float scale = dpiScale > 0.0f ? dpiScale : 1.0f;
		detail::FrameCacheEntry& entry = detail::CacheFor(hwnd);
		if (entry.blackHackInstalled && entry.dpiScale == scale && detail::SameSpec(entry.spec, spec)) {
			return;
		}
		detail::InstallBlackHack(hwnd, entry, spec);

		if (spec.extendIntoClientArea || spec.frameless) {
			MARGINS margins{};
			if (spec.frameless) {
				// R13.7：Frameless 下用 1px 扩展帧把 DWM 的阴影/圆角/缩放动画留在
				// 窗口边缘（不是整条 caption 并进客户区）。
				margins = MARGINS{ 1, 1, 1, 1 };
			}
			else {
				margins.cyTopHeight = static_cast<int>(spec.captionHeightLogical * scale);
			}
			DwmExtendFrameIntoClientArea(hwnd, &margins);
		}
		else if (entry.spec.extendIntoClientArea || entry.spec.frameless) {
			// 从扩展帧切回 System：必须显式清零，否则老的负边距会留在 DWM 里。
			MARGINS margins{};
			DwmExtendFrameIntoClientArea(hwnd, &margins);
		}

		const BOOL dark = spec.darkMode ? TRUE : FALSE;
		DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
		if (spec.frameless) {
			// Win11 圆角；Win10 上该属性不存在，失败即忽略。
			const int corner = DWMWCP_ROUND;
			DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
		}

		// 窗口创建时的第一条 WM_NCCALCSIZE 早于 state.frame 落地（那时还是 System），
		// 系统按默认 WS_CAPTION 算出了 caption 高的非客户区。这里强制重算一次，
		// 否则 Frameless 的客户区顶部会残留一条 58px 的"空标题栏"。
		if (spec.customCaption || entry.spec.customCaption || spec.frameless != entry.spec.frameless) {
			SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
				SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
		}
		if (spec.captionColor.a > 0.0f) {
			const COLORREF color = ToColorRef(spec.captionColor);
			DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &color, sizeof(color));
		}
		if (spec.borderColor.a > 0.0f) {
			const COLORREF color = ToColorRef(spec.borderColor);
			DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &color, sizeof(color));
		}

		entry.spec = spec;
		entry.dpiScale = scale;
	}

	// 窗口线程：WM_ERASEBKGND 的唯一实现。黑色 hack 的"填黑"就在这里，
	// 不再散落在 demo 的 WM_PAINT/ERASEBKGND 里。返回 1 表示已擦除。
	inline LRESULT EraseBackground(HWND hwnd, WPARAM wParam) {
		HDC dc = reinterpret_cast<HDC>(wParam);
		if (!hwnd || !dc) {
			return 1;
		}
		RECT client{};
		GetClientRect(hwnd, &client);
		FillRect(dc, &client, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
		return 1;
	}

	// 窗口线程：DWM 自己维护的系统标题栏按钮矩形（client 坐标）。
	[[nodiscard]] inline RECT CaptionButtonBounds(HWND hwnd) {
		RECT bounds{ 0, 0, 0, 0 };
		if (hwnd) {
			DwmGetWindowAttribute(hwnd, DWMWA_CAPTION_BUTTON_BOUNDS, &bounds, sizeof(bounds));
		}
		return bounds;
	}

	// R13：Win11 标准标题栏高度（**物理像素**）。公式就是系统自己的非客户区算法：
//   AdjustWindowRectExForDpi(WS_OVERLAPPEDWINDOW) 的 rc.top 反过来加边框，
//   再减掉 accounting_for_borders = 2 的两条 1px 边框。
// 100% DPI 下 Win11 得到 28px；200% 下 56px（=28 DIP）。这不是我们拍的常量，
// 换 DPI/换系统主题都会跟着系统度量走。
[[nodiscard]] inline int StandardCaptionHeight(HWND hwnd) {
	const UINT dpi = hwnd != nullptr ? GetDpiForWindow(hwnd) : USER_DEFAULT_SCREEN_DPI;
	RECT frameRect{ 0, 0, 0, 0 };
	AdjustWindowRectExForDpi(&frameRect, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi == 0 ? USER_DEFAULT_SCREEN_DPI : dpi);
	constexpr int kAccountingForBorders = 2;
	return -static_cast<int>(frameRect.top) - kAccountingForBorders;
}

// R13.7：取窗口的真实可见边界（屏幕物理像素，不含 DWM 阴影）。
	// 抓图/边界检查必须用它，不能再用 GetWindowRect（后者含阴影留白）。
	[[nodiscard]] inline RECT ExtendedFrameBounds(HWND hwnd) {
		RECT bounds{ 0, 0, 0, 0 };
		if (hwnd == nullptr) {
			return bounds;
		}
		if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds)))) {
			GetWindowRect(hwnd, &bounds);
		}
		return bounds;
	}

	// 窗口线程：让 DWM 先回答 NCHITTEST（HTCLOSE/HTMAXBUTTON/…）。
	// 返回 true 表示 result 有效。
	inline bool DefWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, LRESULT& result) {
		return DwmDefWindowProc(hwnd, msg, wParam, lParam, &result) != FALSE;
	}

	// ------------------------------------------------------------------
	// R13：TitleBar 把 icon/三键的**实际控件 bounds**发布到这里，NCHITTEST 只读它。
	// 单位是客户区逻辑坐标（DIP）；平台按窗口 DPI 换算成物理像素再判命中。
	// ------------------------------------------------------------------
	struct CaptionRect {
		float left = 0.0f;
		float top = 0.0f;
		float right = 0.0f;
		float bottom = 0.0f;

		[[nodiscard]] bool Valid() const { return right > left && bottom > top; }
		[[nodiscard]] bool Contains(float x, float y) const {
			return x >= left && x < right && y >= top && y < bottom;
		}
		[[nodiscard]] bool SameAs(const CaptionRect& other) const {
			return left == other.left && top == other.top && right == other.right && bottom == other.bottom;
		}
	};

	struct CaptionLayout {
		CaptionRect icon{};
		CaptionRect minimize{};
		CaptionRect maximize{};
		CaptionRect close{};
		// 标题带高度（DIP）：来自 TitleBar 行的真实高度。
		float captionHeight = 0.0f;
		bool valid = false;

		[[nodiscard]] bool SameAs(const CaptionLayout& other) const {
			return valid == other.valid && captionHeight == other.captionHeight
				&& icon.SameAs(other.icon) && minimize.SameAs(other.minimize)
				&& maximize.SameAs(other.maximize) && close.SameAs(other.close);
		}
	};

	namespace detail {
		// 单写者（渲染线程：TitleBar 布局后）/ 单读者（窗口线程：NCHITTEST）seqlock。
		class CaptionLayoutSlot {
		public:
			void Store(const CaptionLayout& value) {
				std::uint64_t seq = seq_.load(std::memory_order_relaxed);
				while (true) {
					if ((seq & 1u) == 0) {
						if (seq_.compare_exchange_weak(seq, seq + 1, std::memory_order_acquire, std::memory_order_relaxed)) {
							break;
						}
					}
					else {
						seq = seq_.load(std::memory_order_relaxed);
					}
				}
				slots_[((seq >> 1) + 1) & 1u] = value;
				seq_.store(seq + 2, std::memory_order_release);
			}

			[[nodiscard]] CaptionLayout Load() const {
				for (int attempt = 0; attempt < 3; ++attempt) {
					const std::uint64_t before = seq_.load(std::memory_order_acquire);
					if ((before & 1u) != 0) {
						continue;
					}
					const CaptionLayout copy = slots_[(before >> 1) & 1u];
					if (seq_.load(std::memory_order_acquire) == before) {
						return copy;
					}
				}
				return slots_[(seq_.load(std::memory_order_acquire) >> 1) & 1u];
			}

		private:
			std::atomic<std::uint64_t> seq_{ 0 };
			CaptionLayout slots_[2]{};
		};

		struct CaptionLayoutEntry {
			HWND hwnd = nullptr;
			CaptionLayoutSlot slot;
			CaptionLayout last{};
			bool hasLast = false;
		};

		// 条目只在 TitleBar 构造（Run 之前）时追加；之后 Publish/Load 只查找，不改容器。
		// 用 unique_ptr 是因为条目里有 atomic（seqlock），不可移动、不能直接进 vector。
		inline std::vector<std::unique_ptr<CaptionLayoutEntry>>& CaptionLayoutEntries() {
			static std::vector<std::unique_ptr<CaptionLayoutEntry>> entries;
			return entries;
		}

		inline CaptionLayoutEntry* FindCaptionEntry(HWND hwnd) {
			if (hwnd == nullptr) {
				return nullptr;
			}
			for (const std::unique_ptr<CaptionLayoutEntry>& entry : CaptionLayoutEntries()) {
				if (entry != nullptr && entry->hwnd == hwnd) {
					return entry.get();
				}
			}
			return nullptr;
		}

		// 几何 trace（R13 取证）：只有设了 FUSION_CAPTION_TRACE 才写文件。
		inline std::ofstream* CaptionTraceStream() {
			static std::ofstream stream = [] {
				std::ofstream file;
				if (const wchar_t* path = _wgetenv(L"FUSION_CAPTION_TRACE")) {
					if (path[0] != L'\0') {
						file.open(path, std::ios::binary | std::ios::out | std::ios::trunc);
					}
				}
				return file;
			}();
			return stream.is_open() ? &stream : nullptr;
		}

		inline void TraceCaptionLayout(HWND hwnd, const CaptionLayout& layout) {
			if (std::ofstream* stream = CaptionTraceStream()) {
				*stream << std::format(
					"layout hwnd={} caption={:.2f} icon=({:.2f},{:.2f},{:.2f},{:.2f}) "
					"min=({:.2f},{:.2f},{:.2f},{:.2f}) max=({:.2f},{:.2f},{:.2f},{:.2f}) "
					"close=({:.2f},{:.2f},{:.2f},{:.2f})\n",
					static_cast<const void*>(hwnd), layout.captionHeight,
					layout.icon.left, layout.icon.top, layout.icon.right, layout.icon.bottom,
					layout.minimize.left, layout.minimize.top, layout.minimize.right, layout.minimize.bottom,
					layout.maximize.left, layout.maximize.top, layout.maximize.right, layout.maximize.bottom,
					layout.close.left, layout.close.top, layout.close.right, layout.close.bottom);
				stream->flush();
			}
		}
	} // namespace detail

	// TitleBar 构造时（窗口线程，Run 之前）先登记条目：之后渲染线程只写、窗口线程只读。
	inline void EnsureCaptionLayout(HWND hwnd) {
		if (hwnd != nullptr && detail::FindCaptionEntry(hwnd) == nullptr) {
			auto entry = std::make_unique<detail::CaptionLayoutEntry>();
			entry->hwnd = hwnd;
			detail::CaptionLayoutEntries().push_back(std::move(entry));
		}
	}

	// 渲染线程：TitleBar 每帧布局后发布控件实际 bounds（幂等：没变就不写）。
	inline void PublishCaptionLayout(HWND hwnd, const CaptionLayout& layout) {
		detail::CaptionLayoutEntry* entry = detail::FindCaptionEntry(hwnd);
		if (entry == nullptr) {
			return;
		}
		if (entry->hasLast && entry->last.SameAs(layout)) {
			return;
		}
		entry->last = layout;
		entry->hasLast = true;
		entry->slot.Store(layout);
		detail::TraceCaptionLayout(hwnd, layout);
	}

	// 窗口线程：读 TitleBar 发布的几何（没发布过时 valid=false，调用方走兜底）。
	[[nodiscard]] inline CaptionLayout PublishedCaptionLayout(HWND hwnd) {
		if (const detail::CaptionLayoutEntry* entry = detail::FindCaptionEntry(hwnd)) {
			return entry->slot.Load();
		}
		return CaptionLayout{};
	}

	// ------------------------------------------------------------------
	// R13.5：NCHITTEST 分区的唯一实现（app 层不得自行判断这些命中）。
	//   App 图标 → HTSYSMENU；三键 → HTMINBUTTON/HTMAXBUTTON/HTCLOSE；
	//   其余标题带 → HTCAPTION；四边四角 → HTLEFT/HTTOP/…；其它 → HTCLIENT。
	// 返回 -1 表示"本层不回答"，调用方交给 DefWindowProc。
	// 所有矩形都来自控件实际 bounds（PublishedCaptionLayout），没有写死的 138px。
	// ------------------------------------------------------------------
	inline LRESULT HitTest(HWND hwnd, const FrameSpec& spec, POINT clientPointToTest, const RECT& client,
		float dpiScale, int fallbackCaptionHeightPx, int fallbackCaptionButtonsWidthPx,
		UINT msg, WPARAM wParam, LPARAM lParam) {
		if (!spec.customCaption && !spec.extendIntoClientArea) {
			return -1;
		}
		const float scale = dpiScale > 0.0f ? dpiScale : 1.0f;
		const float lx = static_cast<float>(clientPointToTest.x) / scale;
		const float ly = static_cast<float>(clientPointToTest.y) / scale;

		// R35：caption 带里属于其它控件的矩形（菜单条等）优先返回 HTCLIENT。
		const D2D1_RECT_F& content = spec.captionContentRect;
		if (spec.customCaption && spec.uiCaptionButtons && content.right > content.left
			&& lx >= content.left && lx < content.right && ly >= content.top && ly < content.bottom) {
			return HTCLIENT;
		}

		const bool maximized = hwnd != nullptr && IsZoomed(hwnd) != FALSE;

		// 四边四角：用与 WM_NCCALCSIZE 完全相同的系统度量，保证"看起来能拉"和
		// "实际能拉"是同一圈。最大化后没有缩放边（与原生一致）。
		if (!maximized) {
			const UINT dpi = hwnd != nullptr ? GetDpiForWindow(hwnd) : USER_DEFAULT_SCREEN_DPI;
			const int borderX = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi)
				+ GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
			const int borderY = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi)
				+ GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
			const bool left = clientPointToTest.x < borderX;
			const bool right = clientPointToTest.x >= client.right - borderX;
			const bool top = clientPointToTest.y < borderY;
			const bool bottom = clientPointToTest.y >= client.bottom - borderY;
			if (top && left) return HTTOPLEFT;
			if (top && right) return HTTOPRIGHT;
			if (bottom && left) return HTBOTTOMLEFT;
			if (bottom && right) return HTBOTTOMRIGHT;
			if (left) return HTLEFT;
			if (right) return HTRIGHT;
			if (top) return HTTOP;
			if (bottom) return HTBOTTOM;
		}

		if (spec.customCaption && spec.uiCaptionButtons) {
			const CaptionLayout layout = PublishedCaptionLayout(hwnd);
			if (layout.valid) {
				if (layout.icon.Contains(lx, ly)) return HTSYSMENU;
				if (layout.minimize.Contains(lx, ly)) return HTMINBUTTON;
				if (layout.maximize.Contains(lx, ly)) return HTMAXBUTTON;
				if (layout.close.Contains(lx, ly)) return HTCLOSE;
				if (layout.captionHeight > 0.0f && ly < layout.captionHeight) return HTCAPTION;
			}
			else {
				// 首帧前兜底：按配置的带高/三键总宽估算（三键贴着客户区右缘）。
				const int captionPx = fallbackCaptionHeightPx;
				if (captionPx > 0 && clientPointToTest.y < captionPx) {
					const int buttons = fallbackCaptionButtonsWidthPx;
					if (buttons > 0 && clientPointToTest.x >= client.right - buttons) {
						const int buttonWidth = (std::max)(buttons / 3, 1);
						const int index = (std::min)(2, (std::max)(0,
							static_cast<int>((clientPointToTest.x - (client.right - buttons)) / buttonWidth)));
						return index == 0 ? HTMINBUTTON : (index == 1 ? HTMAXBUTTON : HTCLOSE);
					}
					return HTCAPTION;
				}
			}
			return HTCLIENT;
		}

		// System + 扩展帧（R14）：三键由 DWM 自己画，但**命中由我们返回**——
		// 扩展帧把 caption 变成客户区后，DefWindowProc 对整条带都只给 HTCLIENT，
		// 若这里再返回 HTCAPTION，DWM 三键的点击就会被吃成拖拽。
		// 三键宽度用系统度量（SM_CXSIZE），从客户区右缘往左排：close/max/min。
		LRESULT dwmHit = 0;
		if (msg == WM_NCHITTEST && DefWindowProc(hwnd, msg, wParam, lParam, dwmHit)) {
			return dwmHit;
		}
		// R14：System 的三键位置以 **DWM 实际绘制矩形**为准（DWMWA_CAPTION_BUTTON_BOUNDS），
		// 不再用 SM_CXSIZE 估：估出来的按钮宽/起点和 DWM 不一致时，鼠标明明悬在关闭键上，
		// 命中却落到最大化区（表现为"悬停无高亮、点击没反应"）。
		// DWM 返回的是"窗口左上角为原点的物理像素"，这里换算到客户区坐标再三等分。
		{
			RECT buttons{};
			if (hwnd != nullptr
				&& SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CAPTION_BUTTON_BOUNDS, &buttons, sizeof(buttons)))
				&& buttons.right > buttons.left && buttons.bottom > buttons.top) {
				POINT clientOrigin{ 0, 0 };
				ClientToScreen(hwnd, &clientOrigin);
				RECT windowRect{};
				GetWindowRect(hwnd, &windowRect);
				const LONG dx = clientOrigin.x - windowRect.left;
				const LONG dy = clientOrigin.y - windowRect.top;
				const LONG bx0 = buttons.left - dx;
				const LONG bx1 = buttons.right - dx;
				const LONG by0 = buttons.top - dy;
				const LONG by1 = buttons.bottom - dy;
				if (clientPointToTest.y >= by0 && clientPointToTest.y < by1
					&& clientPointToTest.x >= bx0 && clientPointToTest.x < bx1) {
					const LONG width = (std::max)(bx1 - bx0, 1L);
					LONG index = (clientPointToTest.x - bx0) * 3 / width;
					if (index < 0) index = 0;
					if (index > 2) index = 2;
					return index == 0 ? HTMINBUTTON : (index == 1 ? HTMAXBUTTON : HTCLOSE);
				}
			}
		}
		const int captionPx = fallbackCaptionHeightPx;
		if (captionPx > 0 && clientPointToTest.y < captionPx) {
			return HTCAPTION;
		}
		return HTCLIENT;
	}

} // namespace fusion::platform::dwm

#endif  // FUSION_PLATFORM_DWM_HPP
