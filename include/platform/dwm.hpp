#pragma once

// DWM 的唯一入口（AGENTS.md R30）：扩展帧 / 深色模式 / 标题栏与边框颜色 /
// 标题栏按钮矩形 / DwmDefWindowProc 的命中结果，全部集中在这里。
// 只允许 platform 与 ui::App 调用；src/demo.cpp、src/gallery.cpp 禁止再出现 Dwm*。
//
// 线程契约（R27）：
//   | 操作                     | 允许线程 | 同步机制                  | 最坏阻塞 |
//   | Apply（本文件内部）      | 窗口线程 | 无（DWM 调用必须同线程）  | 一次 DWM 调用 |
//   | RequestApply             | 任意     | seqlock 发布 + 投递消息   | 一次原子写 + PostMessage |
//   | TakePending（窗口线程）  | 窗口线程 | seqlock 读（单写者）      | ≤2 次重试 |
//
// “运行期改 app.frame 也生效”的实现：属性 setter 只做 seqlock 发布 + 投递
// kApplyFrameMessage；真正的 DwmSetWindowAttribute/DwmExtendFrameIntoClientArea
// 在窗口线程的消息里执行，绝不在属性路径上。

#include <d2d1.h>

#include <string>
#include <dwmapi.h>
#include <uxtheme.h>
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <vector>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")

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

		if (spec.extendIntoClientArea) {
			MARGINS margins{};
			margins.cyTopHeight = static_cast<int>(spec.captionHeightLogical * scale);
			DwmExtendFrameIntoClientArea(hwnd, &margins);
		}
		else if (entry.spec.extendIntoClientArea) {
			// 从扩展帧切回 System：必须显式清零，否则老的负边距会留在 DWM 里。
			MARGINS margins{};
			DwmExtendFrameIntoClientArea(hwnd, &margins);
		}

		const BOOL dark = spec.darkMode ? TRUE : FALSE;
		DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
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

	// 窗口线程：让 DWM 先回答 NCHITTEST（HTCLOSE/HTMAXBUTTON/…）。
	// 返回 true 表示 result 有效。
	inline bool DefWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, LRESULT& result) {
		return DwmDefWindowProc(hwnd, msg, wParam, lParam, &result) != FALSE;
	}

} // namespace fusion::platform::dwm