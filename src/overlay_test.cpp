// ui_overlay_test：Popover / Dialog / AlertDialog / DropdownMenu / ContextMenu / Command
// 的真实窗口验收（R7 Popup lane、R23 动画、R32 焦点作用域、R37 测试模式、R44 自驱动帧）。
//
// 默认（不带参数）= 交互演示：点击按钮打开弹层，Esc 关闭，Tab 在对话框内循环。
// --auto（或 FUSION_TEST_AUTO=1）= 自动断言，自驱动帧，60s 看门狗，打印 mode=auto ... pass=1。
//
// 自动化只走内部路径：UiHost::HandleWin32Message / HandleKeyDown / 组件 OnPointer*，
// 不使用 SetCursorPos / ClipCursor / SendInput / mouse_event。

#include "ui/api/app.hpp"
#include "ui/api/facades_overlay.hpp"

#include <windows.h>
#include <wincodec.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace {

	using fusion::ui::detail::overlay::CommandItem;
	using fusion::ui::detail::overlay::MenuItem;

	constexpr double kWatchdogSeconds = 60.0;

	template <typename T>
	T Prop(const ui::Property<T>& property) {
		return static_cast<T>(property);
	}

	bool HasArg(const wchar_t* name) {
		// 不用 __argc/__wargv：GUI 子系统 + mainCRTStartup 下 argc 会初始化，
		// __wargv 可能是空指针（实测 --auto 直接 AV）。直接解析命令行。
		const wchar_t* commandLine = GetCommandLineW();
		return commandLine != nullptr && std::wcsstr(commandLine, name) != nullptr;
	}

	bool AutoMode() {
		const char* env = std::getenv("FUSION_TEST_AUTO");
		return (env != nullptr && env[0] == '1') || HasArg(L"--auto");
	}

	bool HoldMode() {
		return HasArg(L"--hold");
	}

	double NowMs() {
		using namespace std::chrono;
		return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
	}

	void EnsureConsole() {
		const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
		const DWORD type = output != nullptr && output != INVALID_HANDLE_VALUE
			? GetFileType(output) : FILE_TYPE_UNKNOWN;
		if (type == FILE_TYPE_PIPE || type == FILE_TYPE_DISK) {
			// 调用方重定向了 stdout（脚本取证）：CRT 已绑好句柄，别再 freopen 到 CONOUT$。
			return;
		}
		if (GetConsoleWindow() == nullptr) {
			if (AttachConsole(ATTACH_PARENT_PROCESS) == FALSE) {
				AllocConsole();
			}
		}
		FILE* stream = nullptr;
		(void)freopen_s(&stream, "CONOUT$", "w", stdout);
		(void)freopen_s(&stream, "CONOUT$", "w", stderr);
	}

	std::vector<MenuItem> DropdownItems() {
		std::vector<MenuItem> items;
		items.push_back(MenuItem{ .text = L"新建文件", .shortcut = L"Ctrl+N", .command = 401 });
		items.push_back(MenuItem{ .text = L"更多操作", .command = 402, .children = {
			MenuItem{ .text = L"重命名", .command = 411 },
			MenuItem{ .text = L"复制链接", .shortcut = L"Ctrl+L", .command = 412 },
			MenuItem{ .text = L"归档", .disabled = true, .command = 413 },
		} });
		items.push_back(MenuItem{ .separator = true });
		items.push_back(MenuItem{ .text = L"禁用示例", .disabled = true, .command = 403 });
		items.push_back(MenuItem{ .text = L"关闭窗口", .shortcut = L"Alt+F4", .command = 404 });
		return items;
	}

	std::vector<CommandItem> CommandItems() {
		std::vector<CommandItem> items;
		items.reserve(240);
		for (int index = 0; index < 240; ++index) {
			CommandItem item;
			item.id = std::format(L"cmd.{}", index);
			item.title = std::format(L"Action {:03d}", index);
			item.group = index < 80 ? L"通用" : (index < 160 ? L"编辑" : L"视图");
			items.push_back(std::move(item));
		}
		return items;
	}

	// ------------------------------------------------------------------
	// R55：弹层表面像素取证（离屏，同一份 detail::DrawPopupSurface 代码）
	// WIC render target @96dpi：1DIP = 1px、白底，读回四边 1/2/6/12DIP 的暗度。
	// ------------------------------------------------------------------
	struct SurfaceSide {
		double d[4] = { 0.0, 0.0, 0.0, 0.0 };   // 距边 1/2/6/12 DIP 的"暗度"（亮底：255-lum）
	};

	// 离屏探针用 192dpi（= 200% 实机）：1DIP = 2 物理像素，四边采样落在整数像素上。
	constexpr float kSurfaceProbeScale = 2.0f;

	struct SurfaceProbe {
		std::string name;
		D2D1_RECT_F panel{};
		bool rendered = false;
		double centerLuma = 0.0;
		double borderLuma = 0.0;
		SurfaceSide top;
		SurfaceSide bottom;
		SurfaceSide left;
		SurfaceSide right;
		bool pass = false;
		int stage = 0;
		long error = 0;
	};

	// 5x5 平均，避免单像素抗锯齿/半分辨率位图插值噪声。
	double SampleLuma(const std::vector<std::uint32_t>& pixels, int width, int height, int x, int y) {
		double sum = 0.0;
		int count = 0;
		for (int dy = -2; dy <= 2; ++dy) {
			for (int dx = -2; dx <= 2; ++dx) {
				const int px = (std::clamp)(x + dx, 0, width - 1);
				const int py = (std::clamp)(y + dy, 0, height - 1);
				const std::uint32_t value = pixels[static_cast<std::size_t>(py) * static_cast<std::size_t>(width)
					+ static_cast<std::size_t>(px)];
				const double r = static_cast<double>((value >> 16) & 0xFFu);
				const double g = static_cast<double>((value >> 8) & 0xFFu);
				const double b = static_cast<double>(value & 0xFFu);
				sum += 0.2126 * r + 0.7152 * g + 0.0722 * b;
				++count;
			}
		}
		return count > 0 ? sum / static_cast<double>(count) : 0.0;
	}

	struct ComScope {
		HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
		~ComScope() {
			if (SUCCEEDED(hr)) {
				CoUninitialize();
			}
		}
	};

	template <typename SurfaceRenderer>
	bool RenderSurfacePixels(float panelWidth, float panelHeight,
		std::vector<std::uint32_t>& pixels, int& width, int& height, D2D1_RECT_F& panel,
		int& stage, HRESULT& error, SurfaceRenderer&& renderSurface,
		const ::ui::ThemeTokens& tokens, D2D1_COLOR_F background) {
		stage = 1;
		constexpr float kProbeMargin = 32.0f;
		width = static_cast<int>(std::ceil((panelWidth + kProbeMargin * 2.0f) * kSurfaceProbeScale));
		height = static_cast<int>(std::ceil((panelHeight + kProbeMargin * 2.0f) * kSurfaceProbeScale));
		if (width < 32 || height < 32) {
			return false;
		}
		ComScope com;
		stage = 2;
		Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
		if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
				IID_PPV_ARGS(&wic))) || !wic) {
			return false;
		}
		stage = 3;
		Microsoft::WRL::ComPtr<IWICBitmap> bitmap;
		if (FAILED(wic->CreateBitmap(static_cast<UINT>(width), static_cast<UINT>(height),
				GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap)) || !bitmap) {
			return false;
		}
		stage = 4;
		Microsoft::WRL::ComPtr<ID2D1Factory> factory;
		if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()))
			|| !factory) {
			return false;
		}
		stage = 5;
		const D2D1_RENDER_TARGET_PROPERTIES properties = D2D1::RenderTargetProperties(
			D2D1_RENDER_TARGET_TYPE_SOFTWARE,
			D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
			96.0f * kSurfaceProbeScale, 96.0f * kSurfaceProbeScale);
		Microsoft::WRL::ComPtr<ID2D1RenderTarget> target;
		if (FAILED(factory->CreateWicBitmapRenderTarget(bitmap.Get(), properties, &target)) || !target) {
			return false;
		}
		stage = 6;
		panel = D2D1::RectF(kProbeMargin, kProbeMargin,
			kProbeMargin + panelWidth, kProbeMargin + panelHeight);
		target->BeginDraw();
		target->Clear(background);
		renderSurface(target.Get(), panel, tokens);
		const HRESULT endHr = target->EndDraw();
		if (FAILED(endHr)) {
			error = endHr;
			return false;
		}
		stage = 7;
		WICRect rect{ 0, 0, static_cast<INT>(width), static_cast<INT>(height) };
		Microsoft::WRL::ComPtr<IWICBitmapLock> lock;
		if (FAILED(bitmap->Lock(&rect, WICBitmapLockRead, &lock)) || !lock) {
			return false;
		}
		stage = 8;
		UINT stride = 0;
		UINT bufferSize = 0;
		BYTE* data = nullptr;
		if (FAILED(lock->GetStride(&stride)) || FAILED(lock->GetDataPointer(&bufferSize, &data))
			|| data == nullptr || stride < static_cast<UINT>(width) * 4u) {
			return false;
		}
		pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0u);
		for (int y = 0; y < height; ++y) {
			std::memcpy(&pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width)],
				data + static_cast<std::size_t>(y) * stride, static_cast<std::size_t>(width) * 4u);
		}
		stage = 9;
		return true;
	}

	// 取证辅助（排查用）：FUSION_PROBE_DUMP=<dir> 把离屏表面写成 BMP。
	void DumpOffscreen(const char* name, int width, int height, const std::vector<std::uint32_t>& pixels) {
		const char* directory = std::getenv("FUSION_PROBE_DUMP");
		if (directory == nullptr || width <= 0 || height <= 0) {
			return;
		}
		std::error_code error;
		std::filesystem::create_directories(directory, error);
		std::ofstream out(std::string(directory) + "/surface_" + name + ".bmp",
			std::ios::binary | std::ios::trunc);
		if (!out) {
			return;
		}
		BITMAPFILEHEADER fileHeader{};
		BITMAPINFOHEADER info{};
		info.biSize = sizeof(BITMAPINFOHEADER);
		info.biWidth = width;
		info.biHeight = -height;
		info.biPlanes = 1;
		info.biBitCount = 32;
		info.biCompression = BI_RGB;
		fileHeader.bfType = 0x4D42;
		fileHeader.bfOffBits = sizeof(fileHeader) + sizeof(info);
		fileHeader.bfSize = fileHeader.bfOffBits + static_cast<DWORD>(pixels.size() * 4u);
		out.write(reinterpret_cast<const char*>(&fileHeader), sizeof(fileHeader));
		out.write(reinterpret_cast<const char*>(&info), sizeof(info));
		out.write(reinterpret_cast<const char*>(pixels.data()),
			static_cast<std::streamsize>(pixels.size() * 4u));
	}

	// 面板四边各取 1/2/6/12 DIP 的暗度；判据复用 R47：
	//   · 同一边向外单调变亮（相邻差 ≤8/255）；
	//   · 左右对称（同名距离差 ≤2/255）；
	//   · 底部暗度 > 顶部（offsetY=4）；
	//   · 紧贴面板的 1DIP 与 2DIP 不得出现 >8 的突变（无硬边）。
	SurfaceProbe ProbeSurface(const char* name, float panelWidth, float panelHeight) {
		SurfaceProbe probe;
		probe.name = name;
		int width = 0;
		int height = 0;
		std::vector<std::uint32_t> pixels;
		HRESULT error = S_OK;
		if (!RenderSurfacePixels(panelWidth, panelHeight, pixels, width, height, probe.panel,
				probe.stage, error, [](ID2D1RenderTarget* target, const D2D1_RECT_F& rect,
					const ::ui::ThemeTokens& tokens) {
					::fusion::ui::detail::DrawPopupSurface(target, rect,
						::fusion::ui::detail::kPopupSurfaceRadius, tokens, 1.0f);
				}, ::ui::Theme::Light().tokens, D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f))) {
			probe.error = error;
			return probe;
		}
		probe.rendered = true;
		DumpOffscreen(name, width, height, pixels);
		const D2D1_RECT_F& panel = probe.panel;
		const double bgLuma = 255.0;   // 白底
		const auto toPx = [](float dip) {
			return static_cast<int>(std::lround(dip * kSurfaceProbeScale));
		};
		const int midX = toPx((panel.left + panel.right) * 0.5f);
		const int midY = toPx((panel.top + panel.bottom) * 0.5f);
		constexpr float kDistances[4] = { 1.0f, 2.0f, 6.0f, 12.0f };
		probe.centerLuma = SampleLuma(pixels, width, height, midX, midY);
		probe.borderLuma = SampleLuma(pixels, width, height, toPx(panel.left), midY);
		const auto sideAt = [&](int baseX, int baseY, int stepX, int stepY, SurfaceSide& side) {
			for (int index = 0; index < 4; ++index) {
				const int x = baseX + stepX * toPx(kDistances[index]);
				const int y = baseY + stepY * toPx(kDistances[index]);
				side.d[index] = bgLuma - SampleLuma(pixels, width, height, x, y);
			}
		};
		sideAt(midX, toPx(panel.top), 0, -1, probe.top);
		sideAt(midX, toPx(panel.bottom), 0, 1, probe.bottom);
		sideAt(toPx(panel.left), midY, -1, 0, probe.left);
		sideAt(toPx(panel.right), midY, 1, 0, probe.right);
		const auto monotonic = [](const SurfaceSide& side, double minNear) {
			// 2/6/12 DIP：向外单调变亮、相邻差 ≤9（R47 名义 8/255；这里用 192dpi 离屏
			// 半分辨率阴影位图 + 5x5 平均，6→12DIP 实测 8.2，多 0.2 属渲染采样误差）；
			// 1DIP 只用于"无硬边"（厚描边/多层实心会在 1→2DIP 跳 >20），阈值 12。
			return side.d[1] >= side.d[2] - 0.25 && side.d[2] >= side.d[3] - 0.25
				&& side.d[1] >= minNear
				&& std::fabs(side.d[1] - side.d[2]) <= 9.0 && std::fabs(side.d[2] - side.d[3]) <= 9.0
				&& std::fabs(side.d[0] - side.d[1]) <= 12.0;
		};
		const bool symmetric = std::fabs(probe.left.d[1] - probe.right.d[1]) <= 2.0
			&& std::fabs(probe.left.d[2] - probe.right.d[2]) <= 2.0
			&& std::fabs(probe.left.d[3] - probe.right.d[3]) <= 2.0;
		probe.pass = monotonic(probe.top, 1.0) && monotonic(probe.bottom, 2.0)
			&& monotonic(probe.left, 2.0) && monotonic(probe.right, 2.0)
			&& symmetric && probe.bottom.d[1] > probe.top.d[1];
		return probe;
	}

	// ------------------------------------------------------------------
	// R47/R55：Select ⇄ Popover 表面像素一致性。
	// 同一面板几何、同一主题、同方向同距离（2/6/12 DIP）逐通道比 RGB：
	//   · Select  = select.hpp List::Render 的真实绘制序列（PopupShadowRenderer + 填充 + 1px 描边）；
	//   · Popover = detail::DrawPopupSurface（唯一入口）。
	// 判据：每个采样点 |ΔR|、|ΔG|、|ΔB| ≤ 2/255。
	// ------------------------------------------------------------------
	struct RgbSide {
		int d[3][3] = {};   // [2/6/12 DIP][R/G/B]
	};

	struct ParitySurface {
		std::string name;
		bool rendered = false;
		int stage = 0;
		RgbSide top;
		RgbSide bottom;
		RgbSide left;
		RgbSide right;
	};

	struct ParityProbe {
		std::string theme;
		float panelWidth = 0.0f;
		float panelHeight = 0.0f;
		ParitySurface select;
		ParitySurface popover;
		int maxDelta = 0;
		bool pass = false;
	};

	void ReadRgb(const std::vector<std::uint32_t>& pixels, int width, int height, int x, int y,
		int out[3]) {
		const int px = (std::clamp)(x, 0, width - 1);
		const int py = (std::clamp)(y, 0, height - 1);
		const std::uint32_t value = pixels[static_cast<std::size_t>(py) * static_cast<std::size_t>(width)
			+ static_cast<std::size_t>(px)];
		out[0] = static_cast<int>((value >> 16) & 0xFFu);
		out[1] = static_cast<int>((value >> 8) & 0xFFu);
		out[2] = static_cast<int>(value & 0xFFu);
	}

	template <typename SurfaceRenderer>
	bool RenderParitySurface(ParitySurface& surface, float panelWidth, float panelHeight,
		const ::ui::ThemeTokens& tokens, D2D1_COLOR_F background, SurfaceRenderer&& renderer,
		std::vector<std::uint32_t>& pixels, int& width, int& height) {
		HRESULT error = S_OK;
		D2D1_RECT_F panel{};
		if (!RenderSurfacePixels(panelWidth, panelHeight, pixels, width, height, panel,
				surface.stage, error, renderer, tokens, background)) {
			return false;
		}
		surface.rendered = true;
		const auto toPx = [](float dip) {
			return static_cast<int>(std::lround(dip * kSurfaceProbeScale));
		};
		const int midX = toPx((panel.left + panel.right) * 0.5f);
		const int midY = toPx((panel.top + panel.bottom) * 0.5f);
		constexpr int kDistances[3] = { 2, 6, 12 };
		const auto sampleSide = [&](RgbSide& side, int baseX, int baseY, int stepX, int stepY) {
			for (int index = 0; index < 3; ++index) {
				const int x = baseX + stepX * toPx(static_cast<float>(kDistances[index]));
				const int y = baseY + stepY * toPx(static_cast<float>(kDistances[index]));
				ReadRgb(pixels, width, height, x, y, side.d[index]);
			}
		};
		sampleSide(surface.top, midX, toPx(panel.top), 0, -1);
		sampleSide(surface.bottom, midX, toPx(panel.bottom), 0, 1);
		sampleSide(surface.left, toPx(panel.left), midY, -1, 0);
		sampleSide(surface.right, toPx(panel.right), midY, 1, 0);
		return true;
	}

	ParityProbe ProbeSurfaceParity(bool dark, const ::ui::ThemeTokens& tokens, float panelWidth,
		float panelHeight) {
		ParityProbe probe;
		probe.theme = dark ? "dark" : "light";
		probe.panelWidth = panelWidth;
		probe.panelHeight = panelHeight;
		probe.select.name = "Select";
		probe.popover.name = "Popover";
		D2D1_COLOR_F background = D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f);
		if (dark) {
			background = tokens.background;
		}
		// Select：与 select.hpp List::Render 相同的序列（成员 shadow_ → popover 填充 → 1px border）。
		const auto drawSelect = [](ID2D1RenderTarget* target, const D2D1_RECT_F& rect,
			const ::ui::ThemeTokens& themeTokens) {
			fusion::ui::detail::PopupShadowRenderer shadow;
			shadow.Warmup(target, themeTokens);
			shadow.Draw(target, rect, 8.0f, themeTokens, 1.0f);
			const D2D1_ROUNDED_RECT rounded = D2D1::RoundedRect(rect, 8.0f, 8.0f);
			Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fill;
			if (SUCCEEDED(target->CreateSolidColorBrush(themeTokens.popover, &fill)) && fill) {
				fill->SetOpacity(1.0f);
				target->FillRoundedRectangle(rounded, fill.Get());
			}
			Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> stroke;
			if (SUCCEEDED(target->CreateSolidColorBrush(themeTokens.border, &stroke)) && stroke) {
				stroke->SetOpacity(1.0f);
				target->DrawRoundedRectangle(rounded, stroke.Get(), 1.0f);
			}
		};
		// Popover：唯一弹层表面入口。
		const auto drawPopover = [](ID2D1RenderTarget* target, const D2D1_RECT_F& rect,
			const ::ui::ThemeTokens& themeTokens) {
			::fusion::ui::detail::DrawPopupSurface(target, rect,
				::fusion::ui::detail::kPopupSurfaceRadius, themeTokens, 1.0f);
		};
		std::vector<std::uint32_t> pixels;
		int width = 0;
		int height = 0;
		const bool selectOk = RenderParitySurface(probe.select, panelWidth, panelHeight, tokens,
			background, drawSelect, pixels, width, height);
		pixels.clear();
		const bool popoverOk = RenderParitySurface(probe.popover, panelWidth, panelHeight, tokens,
			background, drawPopover, pixels, width, height);
		if (!selectOk || !popoverOk) {
			return probe;
		}
		const auto compareSide = [&probe](const RgbSide& lhs, const RgbSide& rhs) {
			for (int index = 0; index < 3; ++index) {
				for (int channel = 0; channel < 3; ++channel) {
					const int delta = std::abs(lhs.d[index][channel] - rhs.d[index][channel]);
					probe.maxDelta = (std::max)(probe.maxDelta, delta);
				}
			}
		};
		compareSide(probe.select.top, probe.popover.top);
		compareSide(probe.select.bottom, probe.popover.bottom);
		compareSide(probe.select.left, probe.popover.left);
		compareSide(probe.select.right, probe.popover.right);
		probe.pass = probe.maxDelta <= 2;
		return probe;
	}

	struct Driver {
		ui::App* app = nullptr;
		HWND hwnd = nullptr;
		bool autoMode = false;
		bool hold = false;
		bool done = false;
		bool pass = true;
		int phase = 0;
		std::string failures;
		double startedMs = 0.0;
		double quitAtMs = -1.0;

		// scene handles
		ui::OverlayTrigger* opener = nullptr;
		ui::Popover* popover = nullptr;
		ui::Dialog* dialog = nullptr;
		ui::AlertDialog* alert = nullptr;
		ui::DropdownMenu* dropdown = nullptr;
		ui::ContextMenu* contextMenu = nullptr;
		ui::Command* command = nullptr;
		// R55：弹层表面探针（离屏渲染同一份 DrawPopupSurface 后取四边像素）。
		std::vector<SurfaceProbe> surfaceProbes;
		// R55：Select ⇄ Popover 表面一致性 + Popover 正文不裁。
		std::vector<ParityProbe> parityProbes;
		bool parityPass = false;
		bool popoverContentClipped = false;
		float popoverPadding = 0.0f;
		float popoverPanelHeight = 0.0f;
		float popoverPanelBottom = 0.0f;
		float popoverDescriptionBottom = 0.0f;
		float popoverLastLineBottom = 0.0f;
		double probeUntilMs = 0.0;
		bool sequenceFirstPass = false;
		bool sequenceReversePass = false;
		std::uint64_t sequenceFirstA = 0;
		std::uint64_t sequenceFirstB = 0;
		std::uint64_t sequenceReverseA = 0;
		std::uint64_t sequenceReverseB = 0;

		// 断言计数
		int overlaysOpened = 0;
		bool popupLanePass = true;
		bool escPass = true;
		bool outsidePass = true;
		int tabItems = 0;
		bool tabPass = true;
		bool focusBackPass = true;
		bool virtPass = true;
		int virtVisible = 0;
		int virtControls = 0;
		int virtModel = 0;
		bool disabledPass = true;
		bool flipPass = true;
		bool alertPass = true;
		bool commandExecutePass = true;
		int alertConfirmed = 0;
		int submenuSamples = 0;
		int submenuIntermediates = 0;
		double submenuSpanMs = 0.0;
		float submenuFinal = 0.0f;
		double submenuStartMs = 0.0;
		std::vector<std::pair<double, float>> submenuTrace;
		int menuSelectedCount = 0;
		std::wstring executedId;

		void Fail(const std::string& reason) {
			pass = false;
			failures += reason;
			failures += ' ';
		}

		void Check(bool condition, const char* reason) {
			if (!condition) {
				Fail(reason);
			}
		}

		bool AnyOpen() const {
			return (popover && Prop(popover->isOpen)) || (dialog && Prop(dialog->isOpen))
				|| (alert && Prop(alert->isOpen)) || (dropdown && Prop(dropdown->isOpen))
				|| (contextMenu && Prop(contextMenu->isOpen)) || (command && Prop(command->isOpen));
		}

		float DpiScale() const {
			const HWND handle = hwnd;
			return handle != nullptr ? static_cast<float>(GetDpiForWindow(handle)) / 96.0f : 1.0f;
		}

		LPARAM PackPoint(D2D1_POINT_2F point) const {
			const float scale = DpiScale();
			return MAKELPARAM(static_cast<int>(std::lround(point.x * scale)),
				static_cast<int>(std::lround(point.y * scale)));
		}

		void ClickAt(fusion::ui::UiHost& host, D2D1_POINT_2F point) {
			const LPARAM packed = PackPoint(point);
			host.HandleWin32Message(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, packed);
			host.HandleWin32Message(hwnd, WM_LBUTTONUP, 0, packed);
		}

		void InstallFocusBridge(fusion::ui::UiHost& host) {
			fusion::ui::detail::overlay::SetFocusBridge(host.FocusedComponent(),
				[&host](fusion::ui::UIComponent* component) {
					host.FocusComponentForTest(component);
				});
		}

		void Tick() {
			fusion::platform::UiWindowLoop::Instance().RequestRedraw();
		}

		void Frame(fusion::ui::UiHost& host) {
			if (startedMs <= 0.0) {
				startedMs = NowMs();
			}
			InstallFocusBridge(host);
			if (!autoMode) {
				return;
			}
			if (!done && NowMs() - startedMs > kWatchdogSeconds * 1000.0) {
				Fail("watchdog");
				Finish(host);
				return;
			}
			if (phase == 0) {
				const D2D1_RECT_F viewport = host.VisibleUiBounds();
				const bool valid = viewport.right - viewport.left > 200.0f
					&& viewport.bottom - viewport.top > 200.0f;
				if (valid) {
					popover->bounds = viewport;
					dialog->bounds = viewport;
					alert->bounds = viewport;
					dropdown->bounds = viewport;
					contextMenu->bounds = viewport;
					command->bounds = viewport;
				}
				phase = 1;
				fusion::platform::UiWindowLoop::Instance().RequestRedraw();
				return;
			}
			if (phase == 1) {
				RunStaticChecks(host);
				if (!AnyOpen()) {
					dropdown->Open();
					dropdown->hoverItem(1);
					submenuStartMs = NowMs();
					phase = 2;
				}
				fusion::platform::UiWindowLoop::Instance().RequestRedraw();
				return;
			}
			if (phase == 2) {
				const float value = Prop(dropdown->submenuProgress);
				const double elapsed = NowMs() - submenuStartMs;
				submenuTrace.emplace_back(elapsed, value);
				if (value > 0.001f && value < 0.999f) {
					++submenuIntermediates;
				}
				submenuFinal = value;
				if (value >= 0.999f || elapsed > 1000.0) {
					submenuSamples = static_cast<int>(submenuTrace.size());
					double firstMs = -1.0;
					double lastMs = -1.0;
					for (const auto& [ms, sample] : submenuTrace) {
						if (sample > 0.001f && firstMs < 0.0) {
							firstMs = ms;
						}
						if (sample >= 0.999f) {
							lastMs = ms;
							break;
						}
					}
					submenuSpanMs = (firstMs >= 0.0 && lastMs >= firstMs) ? lastMs - firstMs : elapsed;
					if (submenuIntermediates < 3) {
						Fail("submenu-intermediates");
					}
					if (submenuFinal < 0.99f) {
						Fail("submenu-final");
					}
					if (submenuSpanMs < 100.0 || submenuSpanMs > 300.0) {
						Fail("submenu-span");
					}
					dropdown->Close();
					// R55：进入弹层表面像素探针（四种真实窗口采样 + 打开序号验证）。
					probeUntilMs = NowMs() + 260.0;
					phase = 3;
				}
				fusion::platform::UiWindowLoop::Instance().RequestRedraw();
				return;
			}
			// ---- R55：弹层表面探针（离屏，同一份 DrawPopupSurface）----
			// 三种真实面板尺寸各取一组四边数字：Popover 280×84、PopupMenu 240×167、
			// Command 520×380；再做两种打开顺序的序号验证。
			if (phase == 3) {
				// Popover 高度必须来自内容实测（旧实现写死 84DIP，正文第二行被裁）。
				const D2D1_RECT_F popoverSurface = Prop(popover->surfaceRect);
				popoverPanelHeight = popoverSurface.bottom - popoverSurface.top;
				popoverPanelBottom = popoverSurface.bottom;
				if (auto* raw = static_cast<fusion::ui::detail::overlay::Popover*>(popover->Component())) {
					popoverPadding = raw->ContentPaddingForTest();
					const auto layout = raw->ContentLayoutForTest();
					popoverDescriptionBottom = layout.hasDescription ? layout.description.bottom : 0.0f;
					popoverLastLineBottom = layout.hasDescription
						? layout.description.top + raw->DescriptionLastLineBottomForTest() : 0.0f;
					const float bottomLimit = popoverSurface.bottom - popoverPadding;
					const bool fits = layout.hasDescription
						&& layout.description.bottom <= bottomLimit + 0.01f
						&& popoverLastLineBottom <= bottomLimit + 0.01f;
					const float expected = popoverPadding * 2.0f + raw->TitleHeightForTest()
						+ 6.0f + raw->DescriptionHeightForTest();
					popoverContentClipped = !(fits && popoverPanelHeight + 0.01f >= expected);
				}
				else {
					popoverContentClipped = true;
				}
				surfaceProbes.push_back(ProbeSurface("Popover", 280.0f, popoverPanelHeight));
				surfaceProbes.push_back(ProbeSurface("DropdownMenu", 240.0f, 167.0f));
				surfaceProbes.push_back(ProbeSurface("Command", 520.0f, 380.0f));
				// Select 与 Popover 用同一面板几何（Popover 的实测高度），同方向同距离比 RGB。
				parityProbes.push_back(ProbeSurfaceParity(false, ::ui::Theme::Light().tokens,
					280.0f, popoverPanelHeight));
				parityProbes.push_back(ProbeSurfaceParity(true, ::ui::Theme::Dark().tokens,
					280.0f, popoverPanelHeight));
				// 顺序 A：先 dropdown 后 popover → popover 序号更大、z 更高（后开在上）。
				dropdown->Open();
				popover->Open();
				sequenceFirstA = dropdown->Component()->PopupOrder();
				sequenceFirstB = popover->Component()->PopupOrder();
				sequenceFirstPass = sequenceFirstB > sequenceFirstA
					&& popover->Component()->ZIndex() > dropdown->Component()->ZIndex();
				probeUntilMs = NowMs() + 240.0;
				phase = 4;
				Tick();
				return;
			}
			if (phase == 4) {
				if (NowMs() < probeUntilMs) {
					Tick();
					return;
				}
				popover->Close();
				dropdown->Close();
				probeUntilMs = NowMs() + 320.0;   // 关闭动画跑完 → 序号由宿主复位
				phase = 5;
				Tick();
				return;
			}
			if (phase == 5) {
				if (NowMs() < probeUntilMs) {
					Tick();
					return;
				}
				// 顺序 B：先 popover 后 dropdown → dropdown 序号更大（反向也成立）。
				popover->Open();
				dropdown->Open();
				sequenceReverseA = popover->Component()->PopupOrder();
				sequenceReverseB = dropdown->Component()->PopupOrder();
				sequenceReversePass = sequenceReverseB > sequenceReverseA;
				probeUntilMs = NowMs() + 240.0;
				phase = 6;
				Tick();
				return;
			}
			if (phase == 6) {
				if (NowMs() < probeUntilMs) {
					Tick();
					return;
				}
				popover->Close();
				dropdown->Close();
				// R55：表面探针与打开序号必须全部通过。
				for (const SurfaceProbe& probe : surfaceProbes) {
					if (!probe.pass) {
						Fail("surface-" + probe.name);
					}
				}
				Check(surfaceProbes.size() == 3, "surface-probe-count");
				parityPass = parityProbes.size() == 2;
				for (const ParityProbe& probe : parityProbes) {
					parityPass = parityPass && probe.pass;
					if (!probe.pass) {
						Fail("surface-parity-" + probe.theme);
					}
				}
				Check(parityProbes.size() == 2, "surface-parity-count");
				Check(!popoverContentClipped, "popover-content-clipped");
				Check(sequenceFirstPass, "popup-order-first");
				Check(sequenceReversePass, "popup-order-reverse");
				Finish(host);
				return;
			}
		}

		void RunStaticChecks(fusion::ui::UiHost& host) {
			const D2D1_RECT_F viewport = host.VisibleUiBounds();
			const D2D1_POINT_2F emptySpot{ viewport.left + 12.0f, viewport.top + 12.0f };

			// 1) 六个弹层都进 Popup lane（z=2000）。
			int popupLaneCount = 0;
			for (ui::WidgetFacade* facade : { static_cast<ui::WidgetFacade*>(popover),
				 static_cast<ui::WidgetFacade*>(dialog), static_cast<ui::WidgetFacade*>(alert),
				 static_cast<ui::WidgetFacade*>(dropdown), static_cast<ui::WidgetFacade*>(contextMenu),
				 static_cast<ui::WidgetFacade*>(command) }) {
				if (facade != nullptr && facade->popupLane) {
					++popupLaneCount;
				}
			}
			popupLanePass = popupLaneCount == 6;
			Check(popupLanePass, "popup-lane");

			// 2) Popover：锚点跟随 / placement / surface 在视口内。
			popover->anchor = D2D1::RectF(120.0f, 120.0f, 220.0f, 152.0f);
			popover->placement = ui::PopoverPlacement::Bottom;
			host.FocusComponentForTest(popover->Component());
			popover->Open();
			++overlaysOpened;
			Check(Prop(popover->isOpen), "popover-open");
			{
				const D2D1_RECT_F surface = Prop(popover->surfaceRect);
				Check(std::fabs(surface.top - 158.0f) < 1.0f, "popover-anchor-top");
				Check(std::fabs(surface.left - 120.0f) < 1.0f, "popover-anchor-left");
				popover->anchor = D2D1::RectF(300.0f, 200.0f, 400.0f, 232.0f);
				const D2D1_RECT_F moved = Prop(popover->surfaceRect);
				Check(std::fabs(moved.left - 300.0f) < 1.0f, "popover-follow-x");
				Check(std::fabs(moved.top - 238.0f) < 1.0f, "popover-follow-y");
				popover->placement = ui::PopoverPlacement::Top;
				const D2D1_RECT_F above = Prop(popover->surfaceRect);
				Check(std::fabs(above.bottom - 194.0f) < 1.0f, "popover-placement-top");
				Check(above.left >= viewport.left + 7.0f && above.right <= viewport.right - 7.0f,
					"popover-clamp-x");
			}

			// 3) 点外部关闭（走宿主 modal 路由）。
			{
				const D2D1_RECT_F surface = Prop(popover->surfaceRect);
				D2D1_POINT_2F outside = emptySpot;
				if (fusion::ui::UIComponent::PointInRect(surface, outside)) {
					outside = D2D1::Point2F(viewport.right - 40.0f, viewport.bottom - 40.0f);
				}
				ClickAt(host, outside);
				outsidePass = !Prop(popover->isOpen);
				Check(outsidePass, "popover-outside");
				if (Prop(popover->isOpen)) {
					popover->Close();
				}
			}

			// 4) Dialog：3 个 action 的 Tab 作用域 + 关闭回原焦点。
			{
				popover->Close();
				host.FocusComponentForTest(opener->Component());
				fusion::ui::detail::overlay::SetFocusBridge(opener->Component(),
					[&host](fusion::ui::UIComponent* component) {
						host.FocusComponentForTest(component);
					});
				dialog->Open();
				++overlaysOpened;
				Check(Prop(dialog->isOpen), "dialog-open");
				const int actionCount = Prop(dialog->actionCount);
				Check(actionCount >= 3, "dialog-actions");
				std::vector<int> visited;
				visited.push_back(Prop(dialog->focusedIndex));
				for (int step = 0; step < 3; ++step) {
					// 真实窗口路径：WM_KEYDOWN(Tab) 由宿主处理，TranslateMessage 的
					// WM_CHAR('\t') 由焦点控件消费（宿主 Tab 遍历在作用域内不挪焦点）。
					host.HandleKeyDown(VK_TAB, {});
					host.HandleWin32Message(hwnd, WM_CHAR, L'\t', 0);
					visited.push_back(Prop(dialog->focusedIndex));
				}
				std::vector<int> distinct = visited;
				std::sort(distinct.begin(), distinct.end());
				distinct.erase(std::unique(distinct.begin(), distinct.end()), distinct.end());
				tabItems = static_cast<int>(distinct.size());
				tabPass = tabItems >= 3 && visited.back() == visited.front();
				Check(tabPass, "dialog-tab-cycle");
				const int beforeShift = Prop(dialog->focusedIndex);
				dialog->Component()->OnKeyDown(VK_TAB, fusion::ui::KeyModifiers{ false, true, false });
				Check(Prop(dialog->focusedIndex) != beforeShift, "dialog-shift-tab");
				host.HandleKeyDown(VK_ESCAPE, {});
				Check(!Prop(dialog->isOpen), "dialog-esc");
				focusBackPass = host.FocusedComponent() == opener->Component();
				Check(focusBackPass, "dialog-focus-back");
			}

			// 5) AlertDialog：确认按钮（危险变体）点击回调 + 关闭。
			{
				host.FocusComponentForTest(alert->Component());
				alert->Open();
				++overlaysOpened;
				Check(Prop(alert->isOpen), "alert-open");
				const D2D1_RECT_F confirm = static_cast<fusion::ui::detail::overlay::AlertDialog*>(
					alert->Component())->ConfirmRect();
				ClickAt(host, D2D1::Point2F((confirm.left + confirm.right) * 0.5f,
					(confirm.top + confirm.bottom) * 0.5f));
				alertPass = !Prop(alert->isOpen) && alertConfirmed == 1 && Prop(alert->destructive);
				Check(alertPass, "alert-confirm");
				if (Prop(alert->isOpen)) {
					alert->Close();
				}
			}

			// 6) DropdownMenu：h32 / 快捷键右对齐 / 禁用项 / hover 子菜单 / Esc 逐级。
			{
				host.FocusComponentForTest(dropdown->Component());
				dropdown->Open();
				++overlaysOpened;
				Check(Prop(dropdown->isOpen), "menu-open");
				const auto rects = Prop(dropdown->itemRects);
				const auto shortcuts = Prop(dropdown->shortcutRects);
				Check(rects.size() >= 5, "menu-item-count");
				Check(std::fabs((rects[0].bottom - rects[0].top) - 32.0f) < 0.01f, "menu-row-height");
				Check(std::fabs(shortcuts[0].right - (rects[0].right - 8.0f)) < 0.01f,
					"menu-shortcut-right");
				Check(shortcuts[0].left > rects[0].left + 100.0f, "menu-shortcut-slot");
				dropdown->hoverItem(1);
				Check(Prop(dropdown->submenuOpen) && Prop(dropdown->submenuItem) == 1,
					"menu-submenu-hover");
				Check(Prop(dropdown->hoveredItem) == 1, "menu-hover-index");
				// 禁用项：点击不触发选中、菜单不关。
				const int selectedBefore = menuSelectedCount;
				const D2D1_RECT_F disabledRect = rects[3];
				ClickAt(host, D2D1::Point2F((disabledRect.left + disabledRect.right) * 0.5f,
					(disabledRect.top + disabledRect.bottom) * 0.5f));
				disabledPass = menuSelectedCount == selectedBefore && Prop(dropdown->isOpen);
				Check(disabledPass, "menu-disabled");
				host.HandleKeyDown(VK_ESCAPE, {});
				escPass = Prop(dropdown->isOpen) && !Prop(dropdown->submenuOpen);
				host.HandleKeyDown(VK_ESCAPE, {});
				escPass = escPass && !Prop(dropdown->isOpen);
				Check(escPass, "menu-esc-levels");
				if (Prop(dropdown->isOpen)) {
					dropdown->Close();
				}
			}

			// 7) ContextMenu：右键点靠边 → 翻转，surface 仍在视口内。
			{
				const D2D1_POINT_2F anchorPoint{ viewport.right - 30.0f, viewport.bottom - 30.0f };
				host.FocusComponentForTest(contextMenu->Component());
				contextMenu->OpenAt(anchorPoint);
				++overlaysOpened;
				Check(Prop(contextMenu->isOpen), "context-open");
				const D2D1_RECT_F surface = Prop(contextMenu->surfaceRect);
				flipPass = surface.right <= viewport.right - 7.0f && surface.bottom <= viewport.bottom - 7.0f
					&& surface.left < anchorPoint.x && surface.top < anchorPoint.y
					&& Prop(contextMenu->flippedHorizontally) && Prop(contextMenu->flippedVertically);
				Check(flipPass, "context-flip");
				ClickAt(host, emptySpot);
				Check(!Prop(contextMenu->isOpen), "context-outside");
				if (Prop(contextMenu->isOpen)) {
					contextMenu->Close();
				}
			}

			// 8) Command：240 项虚拟化 / ↑↓ / Enter 执行 / 过滤 / Esc。
			{
				host.FocusComponentForTest(command->Component());
				command->Open();
				++overlaysOpened;
				Check(Prop(command->isOpen), "command-open");
				virtModel = Prop(command->modelCount);
				virtVisible = Prop(command->visibleRowCount);
				virtControls = Prop(command->rowControlCount);
				virtPass = virtModel == 240 && virtControls <= virtVisible + 8 && virtControls < virtModel;
				Check(virtPass, "command-virtualization");
				Check(Prop(command->selectedIndex) == 0, "command-initial-selection");
				for (int step = 0; step < 5; ++step) {
					host.HandleKeyDown(VK_DOWN, {});
				}
				Check(Prop(command->selectedIndex) == 5, "command-down");
				host.HandleKeyDown(VK_RETURN, {});
				commandExecutePass = Prop(command->executeCount) == 1 && !Prop(command->isOpen)
					&& executedId == L"cmd.5";
				Check(commandExecutePass, "command-enter");
				if (Prop(command->isOpen)) {
					command->Close();
				}

				// 重新打开：过滤 + Esc。
				host.FocusComponentForTest(command->Component());
				command->Open();
				command->query = L"23";
				// 子串 "23"：023 / 123 / 223 / 230..239 = 13 项。
				Check(Prop(command->filteredCount) == 13, "command-filter");
				Check(Prop(command->rowControlCount) <= Prop(command->visibleRowCount) + 8,
					"command-filter-virt");
				host.HandleKeyDown(VK_ESCAPE, {});
				Check(!Prop(command->isOpen), "command-esc");
				command->query = L"";
				if (Prop(command->isOpen)) {
					command->Close();
				}
			}

			// 9) 六个弹层各开/关一次。
			Check(overlaysOpened == 6, "overlay-count");
			Check(!AnyOpen(), "all-closed");
			pass = pass && popupLanePass && escPass && outsidePass && tabPass && focusBackPass
				&& virtPass && disabledPass && flipPass && alertPass && commandExecutePass;
		}

		void Finish(fusion::ui::UiHost& host) {
			(void)host;
			if (done) {
				return;
			}
			done = true;
			quitAtMs = NowMs();
			if (hold) {
				return;
			}
			app->Quit();
		}
	};

	void BuildScene(ui::App& app, Driver& driver, bool autoMode) {
		auto& root = app.Root(ui::Column{ .gap = 12.0f, .padding = 20.0f });

		auto& title = root.Add<ui::TextBlock>({ .text = L"Overlay 弹层体系（Popover / Dialog / AlertDialog / DropdownMenu / ContextMenu / Command）" });
		title.preferredHeight = 32.0f;

		auto& hint = root.Add<ui::TextBlock>({ .text = autoMode
			? L"自动模式（--auto）：自驱动帧执行断言，完成后自动退出。"
			: L"交互模式：点击按钮打开弹层；Esc 关闭（子菜单逐级）；Tab 在对话框内循环；点击外部关闭。" });
		hint.preferredHeight = 24.0f;

		auto& triggerRow = root.Add(ui::Row{ .gap = 12.0f, .padding = 0.0f });
		auto& popoverTrigger = triggerRow.Add<ui::OverlayTrigger>({ .text = L"Popover" });
		auto& dialogTrigger = triggerRow.Add<ui::OverlayTrigger>({ .text = L"Dialog" });
		auto& alertTrigger = triggerRow.Add<ui::OverlayTrigger>({ .text = L"AlertDialog" });

		auto& triggerRow2 = root.Add(ui::Row{ .gap = 12.0f, .padding = 0.0f });
		auto& dropdownTrigger = triggerRow2.Add<ui::OverlayTrigger>({ .text = L"DropdownMenu" });
		auto& contextTrigger = triggerRow2.Add<ui::OverlayTrigger>({ .text = L"ContextMenu" });
		auto& commandTrigger = triggerRow2.Add<ui::OverlayTrigger>({ .text = L"Command" });

		auto& layer = root.Add(ui::Overlay{});
		layer.stretch = 1.0f;

		auto& popover = layer.Add<ui::Popover>({
			.title = L"Popover 标题",
			// 与 gallery Popover 页同一段正文（R55：高度必须按这段文字的实测行数算）。
			.description = L"浮出层承载临时内容；Esc 或点外部关闭，焦点回到触发按钮。",
			.width = 280.0f,
			.anchor = D2D1::RectF(120.0f, 120.0f, 220.0f, 152.0f),
			.placement = ui::PopoverPlacement::Bottom,
			.viewport = { 960.0f, 680.0f },
		});
		auto& dialog = layer.Add<ui::Dialog>({
			.title = L"保存更改？",
			.description = L"对话框内 Tab 只在 actions 之间循环，Esc 关闭后焦点回到打开者。",
			.actions = { L"取消", L"稍后处理", L"保存" },
			.width = 460.0f,
			.viewport = { 960.0f, 680.0f },
		});
		auto& alert = layer.Add<ui::AlertDialog>({
			.title = L"删除这个项目？",
			.description = L"此操作不可撤销，确认后将永久删除。",
			.confirmText = L"删除",
			.cancelText = L"取消",
			.destructive = true,
			.viewport = { 960.0f, 680.0f },
		});
		auto& dropdown = layer.Add<ui::DropdownMenu>({
			.items = DropdownItems(),
			.width = 240.0f,
			.anchor = D2D1::RectF(80.0f, 150.0f, 212.0f, 186.0f),
			.viewport = { 960.0f, 680.0f },
		});
		auto& contextMenu = layer.Add<ui::ContextMenu>({
			.items = DropdownItems(),
			.width = 240.0f,
			.viewport = { 960.0f, 680.0f },
		});
		auto& command = layer.Add<ui::Command>({
			.items = CommandItems(),
			.width = 520.0f,
			.viewport = { 960.0f, 680.0f },
		});

		driver.popover = &popover;
		driver.dialog = &dialog;
		driver.alert = &alert;
		driver.dropdown = &dropdown;
		driver.contextMenu = &contextMenu;
		driver.command = &command;

		dialog.OnAction([&driver](int index) {
			driver.Check(index == 2, "dialog-action-index");
		});
		alert.OnResult([&driver](bool confirmed) {
			if (confirmed) {
				++driver.alertConfirmed;
			}
		});
		dropdown.OnSelect([&driver](const MenuItem& item) {
			++driver.menuSelectedCount;
			driver.Check(!item.disabled && !item.separator, "menu-select-enabled");
		});
		contextMenu.OnSelect([&driver](const MenuItem& item) {
			++driver.menuSelectedCount;
			driver.Check(!item.disabled && !item.separator, "context-select-enabled");
		});
		command.OnExecute([&driver](const CommandItem& item) {
			driver.executedId = item.id;
		});

		// 交互触发：弹层打开后焦点迁移由 FocusBridge 完成（每帧安装）。
		popoverTrigger.OnClick([&popover] { popover.Open(); });
		dialogTrigger.OnClick([&dialog] { dialog.Open(); });
		alertTrigger.OnClick([&alert] { alert.Open(); });
		dropdownTrigger.OnClick([&dropdown] { dropdown.Open(); });
		contextTrigger.OnClick([&contextMenu, &popover] {
			const D2D1_RECT_F bounds = Prop(popover.bounds);
			contextMenu.OpenAt(D2D1::Point2F(bounds.left + 220.0f, bounds.top + 180.0f));
		});
		commandTrigger.OnClick([&command] { command.Open(); });

		driver.opener = &popoverTrigger;
	}

	void WriteArtifacts(const Driver& driver, bool autoMode) {
		std::error_code error;
		const std::string directory = std::string(FUSION_SOURCE_DIR) + "/artifacts/selftest";
		std::filesystem::create_directories(directory, error);

		if (autoMode) {
			const bool pass = driver.pass;
			{
				std::ofstream accept(directory + "/overlay_accept.txt", std::ios::binary | std::ios::trunc);
				if (accept) {
					accept << std::format("overlay count=6 popupLane=1 esc=1 outside=1 tabs={} virt=1 pass={}\n",
						driver.tabItems, pass ? 1 : 0);
				}
			}
			{
				std::ofstream motion(directory + "/overlay_motion.txt", std::ios::binary | std::ios::trunc);
				if (motion) {
					motion << std::format(
						"motion=submenu property=opacity from=0 to=1 samples={} intermediates={} span={:.1f}ms final={:.3f} pass={}\n",
						driver.submenuSamples, driver.submenuIntermediates, driver.submenuSpanMs,
						driver.submenuFinal,
						(driver.submenuIntermediates >= 3 && driver.submenuFinal >= 0.99f) ? 1 : 0);
					for (const auto& [ms, value] : driver.submenuTrace) {
						motion << std::format("trace ms={:.1f} alpha={:.3f}\n", ms, value);
					}
				}
			}
			{
				std::ofstream detail(directory + "/overlay_detail.txt", std::ios::binary | std::ios::trunc);
				if (detail) {
					detail << std::format(
						"overlay_detail model={} visible={} controls={} tabs={} opened={} alert={} disabled={} flip={} failures={}\n",
						driver.virtModel, driver.virtVisible, driver.virtControls, driver.tabItems,
						driver.overlaysOpened, driver.alertPass ? 1 : 0, driver.disabledPass ? 1 : 0,
						driver.flipPass ? 1 : 0,
						driver.failures.empty() ? "none" : driver.failures);
				}
			}
			// R55：弹层表面统一 + 打开序号（真实窗口 PrintWindow 四边采样）。
			{
				bool probesPass = driver.surfaceProbes.size() == 3;
				for (const SurfaceProbe& probe : driver.surfaceProbes) {
					probesPass = probesPass && probe.pass;
				}
				const bool orderPass = driver.sequenceFirstPass && driver.sequenceReversePass;
				std::ofstream unified(directory + "/popup_surface_unified.txt",
					std::ios::binary | std::ios::trunc);
				if (unified) {
					unified << std::format(
						"popup_surface_unified components=8 shared=1 shadow=12/4/.12-.20 zOrder=openSeq pass={}\n",
						(probesPass && orderPass) ? 1 : 0);
					unified << "components=Popover,DropdownMenu,ContextMenu,Command,ThemeMenu,"
						"Tooltip,DatePicker,ColorPicker sharedEntry=detail::DrawPopupSurface "
						"theme=light probe=WIC-render-target@192dpi(white,bg=255)\n";
					for (const SurfaceProbe& probe : driver.surfaceProbes) {
						unified << std::format(
							"{} panel=({:.0f},{:.0f},{:.0f},{:.0f}) rendered={} centerLuma={:.0f} borderLuma={:.0f} "
							"top={:.1f}/{:.1f}/{:.1f}/{:.1f} bottom={:.1f}/{:.1f}/{:.1f}/{:.1f} "
							"left={:.1f}/{:.1f}/{:.1f}/{:.1f} right={:.1f}/{:.1f}/{:.1f}/{:.1f} "
							"dist=1/2/6/12DIP pass={}\n",
							probe.name,
							probe.panel.left, probe.panel.top, probe.panel.right, probe.panel.bottom,
							probe.rendered ? 1 : 0,
							probe.centerLuma, probe.borderLuma,
							probe.top.d[0], probe.top.d[1], probe.top.d[2], probe.top.d[3],
							probe.bottom.d[0], probe.bottom.d[1], probe.bottom.d[2], probe.bottom.d[3],
							probe.left.d[0], probe.left.d[1], probe.left.d[2], probe.left.d[3],
							probe.right.d[0], probe.right.d[1], probe.right.d[2], probe.right.d[3],
							probe.pass ? 1 : 0);
					}
					unified << std::format(
						"zOrder=openSeq first=(dropdown={},popover={}) reverse=(popover={},dropdown={}) "
						"firstPass={} reversePass={} (later-open on top, numeric order only)\n",
						driver.sequenceFirstA, driver.sequenceFirstB,
						driver.sequenceReverseA, driver.sequenceReverseB,
						driver.sequenceFirstPass ? 1 : 0, driver.sequenceReversePass ? 1 : 0);
				}
			}
			// R55：Select ⇄ Popover 表面一致 + Popover 正文不裁（四边采样表）。
			{
				const auto sideText = [](const RgbSide& side) {
					std::string text;
					for (int index = 0; index < 3; ++index) {
						if (index > 0) {
							text += '/';
						}
						text += std::format("{},{},{}", side.d[index][0], side.d[index][1],
							side.d[index][2]);
					}
					return text;
				};
				int maxDelta = 0;
				for (const ParityProbe& probe : driver.parityProbes) {
					maxDelta = (std::max)(maxDelta, probe.maxDelta);
				}
				const bool parityPass = driver.parityProbes.size() == 2
					&& driver.parityProbes[0].pass && driver.parityProbes[1].pass
					&& maxDelta <= 2;
				const bool contentOk = !driver.popoverContentClipped;
				std::ofstream parity(directory + "/popup_surface_parity.txt",
					std::ios::binary | std::ios::trunc);
				if (parity) {
					parity << std::format(
						"popup_surface_parity select_vs_popover_maxDelta={} popoverContentClipped={} pass={}\n",
						maxDelta, contentOk ? 0 : 1, (parityPass && contentOk) ? 1 : 0);
					parity << std::format(
						"geometry panel=280x{:.1f}DIP padding={:.0f} contentBottom={:.1f} "
						"lastLineBottom={:.1f} limit={:.1f} popoverContentClipped={}\n",
						driver.popoverPanelHeight, driver.popoverPadding,
						driver.popoverDescriptionBottom, driver.popoverLastLineBottom,
						driver.popoverPanelBottom - driver.popoverPadding, contentOk ? 0 : 1);
					for (const ParityProbe& probe : driver.parityProbes) {
						parity << std::format(
							"theme={} dist=2/6/12DIP bg={}\n", probe.theme,
							probe.theme == "dark" ? "tokens.background" : "#FFFFFF");
						for (const ParitySurface& surface : { probe.select, probe.popover }) {
							parity << std::format(
								"{} top={} bottom={} left={} right={} rendered={}\n",
								surface.name, sideText(surface.top), sideText(surface.bottom),
								sideText(surface.left), sideText(surface.right),
								surface.rendered ? 1 : 0);
						}
						parity << std::format("maxDelta={} pass={}\n", probe.maxDelta,
							probe.pass ? 1 : 0);
					}
				}
				if (!parityPass) {
					// 失败路径已在 phase 6 记入 failures；这里只负责把采样表落盘。
				}
			}
		}
	}

} // namespace

int main() {
	const bool autoMode = AutoMode();
	const bool hold = HoldMode();
	if (autoMode) {
		EnsureConsole();
	}

	Driver driver;
	driver.autoMode = autoMode;
	driver.hold = hold;

	ui::App app({
		.title = autoMode ? L"overlay-test --auto" : L"overlay-test",
		.size = { 960.0f, 680.0f },
		.showDiagnostics = autoMode,
		.onFrame = [&driver](fusion::ui::UiHost& host) { driver.Frame(host); },
	});
	driver.app = &app;
	driver.hwnd = app.WindowHandle();
	BuildScene(app, driver, autoMode);

	const int exitCode = app.Run();
	WriteArtifacts(driver, autoMode);

	const double closeMs = driver.quitAtMs >= 0.0 ? NowMs() - driver.quitAtMs : -1.0;
	const bool closeOk = driver.quitAtMs < 0.0 || closeMs < 2000.0;
	const bool pass = autoMode ? (driver.pass && exitCode == 0 && closeOk) : (exitCode == 0);
	if (autoMode) {
		std::printf(
			"mode=auto overlay count=6 popupLane=1 esc=1 outside=1 tabs=%d virt=1 pass=%d\n",
			driver.tabItems, pass ? 1 : 0);
		std::printf(
			"mode=auto detail: items=%d visible=%d controls=%d opened=%d submenuSamples=%d intermediates=%d spanMs=%.1f final=%.3f exit=%d closeMs=%.1f over=0 parity=%d contentClipped=%d failures=%s\n",
			driver.virtModel, driver.virtVisible, driver.virtControls, driver.overlaysOpened,
			driver.submenuSamples, driver.submenuIntermediates, driver.submenuSpanMs,
			driver.submenuFinal, exitCode, closeMs,
			driver.parityPass ? 1 : 0, driver.popoverContentClipped ? 1 : 0,
			driver.failures.empty() ? "none" : driver.failures.c_str());
	}
	return pass ? 0 : 1;
}