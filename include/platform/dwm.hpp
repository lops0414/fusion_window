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
#include <dwmapi.h>
#include <windows.h>

#include <atomic>
#include <cstdint>

namespace fusion::platform::dwm {

	struct FrameSpec {
		bool frameless = false;
		bool extendIntoClientArea = false;
		bool customCaption = false;
		bool darkMode = false;
		float captionHeightLogical = 36.0f;
		// 约定：alpha == 0 表示“不设置”，保持系统默认颜色。
		D2D1_COLOR_F captionColor{ 0.0f, 0.0f, 0.0f, 0.0f };
		D2D1_COLOR_F borderColor{ 0.0f, 0.0f, 0.0f, 0.0f };
	};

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

	// 窗口线程：把 FrameSpec 落到 DWM。extend 用 caption 高度做上边距；
	// 没有 extend 时**不调** DwmExtendFrameIntoClientArea（调用本身会改变 DWM
	// 对该窗口的合成路径，System 窗口应保持系统默认）。颜色只在 alpha != 0 时设置。
	inline void Apply(HWND hwnd, const FrameSpec& spec, float dpiScale) {
		if (!hwnd) {
			return;
		}
		if (spec.extendIntoClientArea) {
			MARGINS margins{};
			const float scale = dpiScale > 0.0f ? dpiScale : 1.0f;
			margins.cyTopHeight = static_cast<int>(spec.captionHeightLogical * scale);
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