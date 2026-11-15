#ifndef FUSION_UI_THEME_THEME_SERVICE_HPP
#define FUSION_UI_THEME_THEME_SERVICE_HPP

// ThemeService —— 运行期主题切换管线（R19.3/R19.4）。
//
// 语义：
//   · `service.theme`（Property<Theme>）：任意线程赋值即"请求切换"；
//   · `service.mode`（Property<ThemeMode>）：Light / Dark / System；
//     System 跟随 OS（注册表 AppsUseLightTheme，WM_SETTINGCHANGE 时调
//     `OnSystemSettingChanged()`），可注入 fake reader 做无窗口测试；
//   · **帧边界生效**：写入只进 pending（WidgetCell inbox），渲染线程在帧首调
//     `ApplyPendingTheme()` 一次切换 —— 同一帧内所有控件看到同一主题，不会半帧混色；
//   · **帧尾派发**：`ApplyPendingTheme()` 只标脏，`DispatchThemeChanged()` 在
//     EndDraw 之后 Emit `OnThemeChanged`（R4：回调不持锁、帧尾统一派发）；
//   · 同一帧连续写 N 次只应用最后 1 次（`appliedCount` 只 +1）。
//
// 线程契约（R4）：
//   | 操作                          | 允许线程        | 同步机制                        | 最坏阻塞              |
//   | theme = …                     | 任意            | WidgetCell seqlock 写令牌       | 一次 CAS + 一次拷贝    |
//   | mode = …                      | 任意            | atomic store                    | 一次原子写            |
//   | ApplyPendingTheme             | 渲染线程帧首    | WidgetCell Commit + seqlock 读  | 3 次读重试            |
//   | DispatchThemeChanged          | 渲染线程帧尾    | Signal 原子快照 + 每回调复查令牌| 回调执行时间          |
//   | OnThemeChanged / 析构 Connection | 任意        | 原子槽 CAS / 原子 store         | 一次 CAS              |
//   | Register / Find               | 任意            | 不可变快照 CAS（见 theme.hpp）  | 一次 CAS + 一次拷贝    |
//   | Current / mode 读             | 任意            | seqlock 读 / atomic load        | 3 次读重试            |
//   | SetSystemThemeReader          | 初始化期（单写）| 普通 std::function 赋值         | 0                    |
//
// 典型接线（阶段 2 的 App 会照这个顺序调用）：
//   // 帧首：userOnFrame → ApplyPendingTheme → CommitFrame → 布局/绘制
//   if (themeService.ApplyPendingTheme()) { /* 纯颜色切换不请求 layout */ }
//   // 帧尾：EndDraw → DispatchThemeChanged
//   themeService.DispatchThemeChanged();
//
// 纯颜色 token 变化**不得**触发 layout；只有几何类 token（radius/height/spacing）
// 变化才允许重排 —— 这是阶段 2 的验收项（R19.4b），本文件只提供 `GeometryChanged`
// 判定用的工具：`ChangedTokensAreGeometryOnly(before, after)`。

#include "fusion/ui/core/events.hpp"
#include "fusion/ui/core/property.hpp"
#include "fusion/ui/theme/theme.hpp"
#include "fusion/ui/core/widget_cell.hpp"

#pragma comment(lib, "advapi32.lib")   // RegGetValueW（Applications use light theme）

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>

namespace ui {

	// 读 HKCU\...\Themes\Personalize\AppsUseLightTheme：
	//   1 = 应用用浅色主题；0 = 深色；读不到按浅色处理（Windows 默认）。
	[[nodiscard]] inline bool ReadAppsUseLightTheme() {
		DWORD value = 1;
		DWORD size = static_cast<DWORD>(sizeof(value));
		const LSTATUS status = ::RegGetValueW(
			HKEY_CURRENT_USER,
			L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
			L"AppsUseLightTheme",
			RRF_RT_REG_DWORD,
			nullptr,
			&value,
			&size);
		return status != ERROR_SUCCESS || value != 0;
	}

	// 主题切换是否只动了颜色（纯颜色切换不得触发 layout，R19.4）。
	[[nodiscard]] inline bool ChangedTokensAreGeometryOnly(const ThemeTokens& before, const ThemeTokens& after) {
		return before.radiusSm == after.radiusSm
			&& before.radiusMd == after.radiusMd
			&& before.radiusLg == after.radiusLg
			&& before.radiusXl == after.radiusXl
			&& before.controlHeight == after.controlHeight
			&& before.controlPaddingX == after.controlPaddingX
			&& before.cardPadding == after.cardPadding
			&& before.space1 == after.space1
			&& before.space2 == after.space2
			&& before.space3 == after.space3
			&& before.space4 == after.space4
			&& before.space6 == after.space6
			&& before.fontXs == after.fontXs
			&& before.fontSm == after.fontSm
			&& before.fontBase == after.fontBase
			&& before.fontLg == after.fontLg
			&& before.fontXl == after.fontXl
			&& before.font2xl == after.font2xl
			&& before.font3xl == after.font3xl
			&& before.shadowSmOpacity == after.shadowSmOpacity
			&& before.shadowMdOpacity == after.shadowMdOpacity;
	}

	class ThemeService {
	public:
		// true = 系统偏好浅色（对应 AppsUseLightTheme != 0）。测试可注入 fake。
		using SystemThemeReader = std::function<bool()>;

		ThemeService() = default;

		// App 拥有 ThemeRegistry（`app.themes`）时把外部注册表传进来；nullptr = 内部自建。
		explicit ThemeService(ThemeRegistry* registry)
			: externalRegistry_(registry) {
			currentFrame_ = Theme::Light();
			currentPublished_.Store(currentFrame_);
		}

		ThemeService(const ThemeService&) = delete;
		ThemeService& operator=(const ThemeService&) = delete;
		ThemeService(ThemeService&&) = delete;
		ThemeService& operator=(ThemeService&&) = delete;

		// 赋值即请求切换；帧首 ApplyPendingTheme() 才真正生效。
		Property<Theme> theme{
			[this] { return Current(); },
			[this](const Theme& value) { RequestTheme(value); }
		};

		// 写的是"请求值"（读回即时可见）；渲染帧读 `AppliedMode()`。
		Property<ThemeMode> mode{
			[this] { return pendingMode_.load(std::memory_order_acquire); },
			[this](const ThemeMode& value) { RequestMode(value); }
		};

		// ---- 帧边界 ----
		// 帧首：把 pending 合并成一次切换；返回是否真的换了主题（纯颜色切换）。
		// 多次调用无副作用（没有 pending 时返回 false）。
		bool ApplyPendingTheme();

		// 帧尾：若有切换则 Emit OnThemeChanged（同一帧多次切换只派发一次末值）。
		bool DispatchThemeChanged();

		// ---- 订阅（帧尾派发；回调参数是已生效主题）----
		Connection OnThemeChanged(std::function<void(const Theme&)> callback) {
			return themeChanged_.Connect(std::move(callback));
		}

		Connection OnThemeChanged(LifetimeToken& lifetime, std::function<void(const Theme&)> callback) {
			return themeChanged_.Connect(lifetime, std::move(callback));
		}

		// ---- 注册表（App 拥有；阶段 2 的 app.themes 直接转发到这里）----
		bool Register(std::wstring name, Theme theme) {
			return Registry().Register(std::move(name), std::move(theme));
		}

		[[nodiscard]] std::optional<Theme> Find(std::wstring_view name) const {
			return Registry().Find(name);
		}

		[[nodiscard]] ThemeRegistry& themes() {
			return Registry();
		}

		[[nodiscard]] const ThemeRegistry& themes() const {
			return Registry();
		}

		[[nodiscard]] ThemeRegistry& Registry() {
			return externalRegistry_ != nullptr ? *externalRegistry_ : ownedRegistry_;
		}

		[[nodiscard]] const ThemeRegistry& Registry() const {
			return externalRegistry_ != nullptr ? *externalRegistry_ : ownedRegistry_;
		}

		// ---- 观测（诊断/验收用）----
		[[nodiscard]] Theme Current() const {
			unsigned retries = 0;
			bool success = false;
			return currentPublished_.Load(retries, Theme::Light(), success);
		}

		[[nodiscard]] ThemeMode AppliedMode() const {
			return appliedMode_;
		}

		// 帧首真正发布主题的次数（连续写 3 次只 +1，R19.4 验收用）。
		[[nodiscard]] std::uint64_t AppliedCount() const {
			return appliedCount_.load(std::memory_order_acquire);
		}

		// 自上次 Apply 以来收到的 theme 写次数（诊断"3 写合并成 1 次"用）。
		[[nodiscard]] std::uint64_t PendingThemeWrites() const {
			return pendingWrites_.load(std::memory_order_acquire);
		}

		// ---- System 模式 ----
		void SetSystemThemeReader(SystemThemeReader reader) {
			systemReader_ = std::move(reader);
		}

		// WM_SETTINGCHANGE 时由平台层调用（任意线程）；只在 System 模式下标脏，
		// 下一次 ApplyPendingTheme() 重新解析系统主题。
		void OnSystemSettingChanged() {
			const ThemeMode requested = pendingMode_.load(std::memory_order_acquire);
			if (requested == ThemeMode::System || appliedMode_ == ThemeMode::System) {
				systemRefreshPending_.store(true, std::memory_order_release);
			}
			RequestFrame();
		}

		// App 注入：请求下一帧（属性写后叫醒渲染线程，保证"写入一定有一帧"）。
		void SetRequestFrame(std::function<void()> requestFrame) {
			requestFrame_ = std::move(requestFrame);
		}

	private:
		void RequestTheme(const Theme& value) {
			pendingTheme_.Store(value);
			pendingWrites_.fetch_add(1, std::memory_order_relaxed);
			RequestFrame();
		}

		void RequestMode(ThemeMode value) {
			pendingMode_.store(value, std::memory_order_release);
			modeDirty_.store(true, std::memory_order_release);
			if (value == ThemeMode::System) {
				systemRefreshPending_.store(true, std::memory_order_release);
			}
			RequestFrame();
		}

		void RequestFrame() const {
			if (requestFrame_) {
				requestFrame_();
			}
		}

		[[nodiscard]] Theme ResolveModeTheme(ThemeMode mode) {
			switch (mode) {
			case ThemeMode::Light:
				return Registry().Find(L"light").value_or(Theme::Light());
			case ThemeMode::Dark:
				return Registry().Find(L"dark").value_or(Theme::Dark());
			case ThemeMode::System: {
				const bool prefersLight = systemReader_ ? systemReader_() : ReadAppsUseLightTheme();
				return prefersLight ? Theme::Light() : Theme::Dark();
			}
			}
			return Theme::Light();
		}

		ThemeRegistry ownedRegistry_{};
		// App 传入的外部注册表（`app.themes`）；nullptr = 用 ownedRegistry_。
		ThemeRegistry* externalRegistry_ = nullptr;

		// pending：写线程只进 inbox，帧首一次 commit。
		WidgetCell<Theme> pendingTheme_{};
		std::atomic<std::uint64_t> pendingWrites_{ 0 };

		// mode：<=8B，atomic；RequestMode 只写，帧首消费。
		std::atomic<ThemeMode> pendingMode_{ ThemeMode::Light };
		std::atomic<bool> modeDirty_{ false };
		std::atomic<bool> systemRefreshPending_{ false };

		// 已生效值：渲染线程帧首写；Current() 走 seqlock 供任意线程读。
		Theme currentFrame_{};
		detail::SeqCellStorage<Theme> currentPublished_{};
		ThemeMode appliedMode_ = ThemeMode::Light;
		std::atomic<std::uint64_t> appliedCount_{ 0 };
		std::atomic<bool> changedPending_{ false };

		Signal<const Theme&> themeChanged_{};

		SystemThemeReader systemReader_{};
		std::function<void()> requestFrame_{};
	};

	inline bool ThemeService::ApplyPendingTheme() {
		const bool wroteTheme = pendingTheme_.Commit();
		const bool modeChanged = modeDirty_.exchange(false, std::memory_order_acq_rel);
		const bool systemChanged = systemRefreshPending_.exchange(false, std::memory_order_acq_rel);
		if (modeChanged) {
			appliedMode_ = pendingMode_.load(std::memory_order_acquire);
		}

		if (wroteTheme) {
			pendingWrites_.store(0, std::memory_order_release);
		}

		Theme candidate{};
		bool hasCandidate = false;
		if (wroteTheme) {
			// 显式主题优先于 mode（定制 brand 不会被同帧的 mode 写覆盖）。
			candidate = pendingTheme_.LastCommitted();
			hasCandidate = true;
		}
		else if (modeChanged || systemChanged) {
			candidate = ResolveModeTheme(appliedMode_);
			hasCandidate = true;
		}

		if (!hasCandidate || candidate == currentFrame_) {
			return false;
		}

		currentFrame_ = candidate;
		currentPublished_.Store(candidate);
		appliedCount_.fetch_add(1, std::memory_order_acq_rel);
		changedPending_.store(true, std::memory_order_release);
		return true;
	}

	inline bool ThemeService::DispatchThemeChanged() {
		if (!changedPending_.exchange(false, std::memory_order_acq_rel)) {
			return false;
		}
		themeChanged_.Emit(currentFrame_);
		return true;
	}

} // namespace ui

#endif  // FUSION_UI_THEME_THEME_SERVICE_HPP
