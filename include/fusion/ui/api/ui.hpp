#ifndef FUSION_UI_API_UI_HPP
#define FUSION_UI_API_UI_HPP

// ui/api/ui.hpp —— 公共 API 聚合头（R54）。
//
// 一键拿到常用 facade 与窗口 chrome：
//   #include "ui/api/ui.hpp"
//
//   ui::App app(config, hooks);
//   auto& form = app.Root(ui::Column{ .gap = 12, .padding = 20 }) | ui::ChromeWindow;
//   form.Add<ui::Button>({ .text = L"OK" });
//
// 说明：
//   · 本文件只做聚合，不含任何实现；组件细节请按 `docs/UI_TREE.md` 直接 include 具体头；
//   · 聚合范围 = 公共入口/门面（app / widgets / layout / facades* / chrome / frameless /
//     title_bar / menu_bar / native_ui）；gfx/core/theme 由被聚合的头按需带入；
//   · 禁止在本文件里新增实现代码；新增聚合项必须先在 docs/UI_TREE.md 登记。

#include "fusion/ui/api/app.hpp"
#include "fusion/ui/api/chrome_window.hpp"
#include "fusion/ui/api/facades.hpp"
#include "fusion/ui/api/facades_input.hpp"
#include "fusion/ui/api/facades_overlay.hpp"
#include "fusion/ui/api/facades_primitives.hpp"
#include "fusion/ui/api/frameless_window.hpp"
#include "fusion/ui/api/layout.hpp"
#include "fusion/ui/api/menu_bar.hpp"
#include "fusion/ui/api/native_ui.hpp"
#include "fusion/ui/api/title_bar.hpp"
#include "fusion/ui/api/widgets.hpp"

#endif  // FUSION_UI_API_UI_HPP
