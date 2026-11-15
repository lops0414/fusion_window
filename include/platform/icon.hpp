#ifndef FUSION_PLATFORM_ICON_HPP
#define FUSION_PLATFORM_ICON_HPP

// 窗口图标的平台侧唯一入口（R13.4）。
//
// 这里只做两件平台专属的事：
//   1) 从 HWND 取窗口图标（WM_GETICON → GetClassLongPtr(GCLP_HICONSM) 兜底），
//      并给出按系统度量算出来的图标尺寸/左边距/三键宽度（SM_CXSMICON /
//      SM_CXPADDEDBORDER / SM_CXSIZE，全部按窗口 DPI 取）；
//   2) 把 HICON 转成 D2D 位图（GetIconInfo + CreateDIBSection + DrawIconEx）。
//
// 为什么必须在平台层做：HICON 是 Win32 句柄、DIB 是 GDI 对象，ui 层不许直接
// 摆弄 GDI；TitleBar 只拿最终位图去 DrawBitmap。
//
// 线程契约（R27）：
//   | 操作                    | 允许线程       | 同步机制       | 最坏阻塞 |
//   | WindowIcon              | 窗口线程       | SendMessage    | 一次消息 |
//   | SmallIconSize/...       | 任意           | 无（只读度量） | 0 |
//   | CreateIconBitmap        | 渲染线程       | 无（调用方缓存）| 一次 DIB 转换 |

#include <d2d1_1.h>
#include <windows.h>
#include <wrl.h>

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace fusion::platform::icon {

	using Microsoft::WRL::ComPtr;

	// 窗口图标：ICON_SMALL → ICON_BIG → 类小图标 → 类大图标 → 系统默认。
	// 返回的 HICON 归窗口/系统所有，调用方**不得** DestroyIcon。
	[[nodiscard]] inline HICON WindowIcon(HWND hwnd) {
		if (hwnd == nullptr) {
			return LoadIconW(nullptr, IDI_APPLICATION);
		}
		if (HICON icon = reinterpret_cast<HICON>(SendMessageW(hwnd, WM_GETICON, ICON_SMALL, 0))) {
			return icon;
		}
		if (HICON icon = reinterpret_cast<HICON>(SendMessageW(hwnd, WM_GETICON, ICON_BIG, 0))) {
			return icon;
		}
		if (HICON icon = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICONSM))) {
			return icon;
		}
		if (HICON icon = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICON))) {
			return icon;
		}
		return LoadIconW(nullptr, IDI_APPLICATION);
	}

	[[nodiscard]] inline UINT DpiOf(HWND hwnd) {
		const UINT dpi = hwnd != nullptr ? GetDpiForWindow(hwnd) : USER_DEFAULT_SCREEN_DPI;
		return dpi == 0 ? USER_DEFAULT_SCREEN_DPI : dpi;
	}

	// 系统小图标边长的物理像素（Win11 100% = 16）。
	[[nodiscard]] inline int SmallIconPixels(HWND hwnd) {
		return GetSystemMetricsForDpi(SM_CXSMICON, DpiOf(hwnd));
	}

	// 左边距：SM_CXPADDEDBORDER + 2（按 DPI 缩放）。返回值是**物理像素**。
	[[nodiscard]] inline int IconLeftMarginPixels(HWND hwnd) {
		const UINT dpi = DpiOf(hwnd);
		return GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi) + MulDiv(2, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
	}

	// 标题栏单键宽度：SM_CXSIZE（Win11 100% 常为 46）。返回物理像素。
	[[nodiscard]] inline int CaptionButtonPixels(HWND hwnd) {
		return GetSystemMetricsForDpi(SM_CXSIZE, DpiOf(hwnd));
	}

	// HICON → D2D 位图。pixelSize 是位图边长（物理像素）。
	// DrawIconEx 写出的是 BGRA + 直通 alpha；D2D 的 PREMULTIPLIED 要求 RGB 预乘，
	// 所以这里逐像素预乘一次（否则图标边缘会发亮/发白）。
	[[nodiscard]] inline ComPtr<ID2D1Bitmap1> CreateIconBitmap(
		ID2D1DeviceContext* context, HICON icon, int pixelSize) {
		if (context == nullptr || icon == nullptr || pixelSize <= 0) {
			return nullptr;
		}
		BITMAPINFO info{};
		info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
		info.bmiHeader.biWidth = pixelSize;
		info.bmiHeader.biHeight = -pixelSize;   // top-down
		info.bmiHeader.biPlanes = 1;
		info.bmiHeader.biBitCount = 32;
		info.bmiHeader.biCompression = BI_RGB;

		void* bits = nullptr;
		HBITMAP dib = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
		if (dib == nullptr || bits == nullptr) {
			if (dib != nullptr) {
				DeleteObject(dib);
			}
			return nullptr;
		}
		std::memset(bits, 0, static_cast<size_t>(pixelSize) * static_cast<size_t>(pixelSize) * 4u);

		HDC memoryDc = CreateCompatibleDC(nullptr);
		HGDIOBJ previous = SelectObject(memoryDc, dib);
		const BOOL drawn = DrawIconEx(memoryDc, 0, 0, icon, pixelSize, pixelSize, 0, nullptr, DI_NORMAL);
		SelectObject(memoryDc, previous);
		DeleteDC(memoryDc);

		ComPtr<ID2D1Bitmap1> bitmap;
		if (drawn) {
			auto* pixels = static_cast<std::uint8_t*>(bits);
			for (int index = 0; index < pixelSize * pixelSize; ++index) {
				std::uint8_t* pixel = pixels + static_cast<size_t>(index) * 4u;
				const std::uint32_t alpha = pixel[3];
				pixel[0] = static_cast<std::uint8_t>((pixel[0] * alpha + 127u) / 255u);
				pixel[1] = static_cast<std::uint8_t>((pixel[1] * alpha + 127u) / 255u);
				pixel[2] = static_cast<std::uint8_t>((pixel[2] * alpha + 127u) / 255u);
			}
			const D2D1_BITMAP_PROPERTIES1 properties = D2D1::BitmapProperties1(
				D2D1_BITMAP_OPTIONS_NONE,
				D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
				96.0f, 96.0f);
			(void)context->CreateBitmap(
				D2D1::SizeU(static_cast<UINT32>(pixelSize), static_cast<UINT32>(pixelSize)),
				bits, static_cast<UINT32>(pixelSize) * 4u, &properties, &bitmap);
		}
		DeleteObject(dib);
		return bitmap;
	}

} // namespace fusion::platform::icon

#endif  // FUSION_PLATFORM_ICON_HPP
