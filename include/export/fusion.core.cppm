// fusion:core —— 框架主体分区（gfx/theme/platform/core/widgets/overlays/app/gallery/demo）
//
// GMF 只放系统头（detail/legacy_prelude.hpp），项目头一律进 export 块；
// 于是 std 声明不会漏进导出区，与 :base 的 BMI 也不会重定义（见 legacy_prelude.hpp 头注释）。
module;
#include "prelude/legacy_prelude.hpp"
export module fusion:core;
import :base;
export {
// ==== core 类型（先声明，供 layout/widgets 使用）====
#include "fusion/ui/core/anchors.hpp"
// ==== gfx ====
#include "fusion/ui/gfx/canvas.hpp"
#include "fusion/ui/gfx/color.hpp"
#include "fusion/ui/gfx/font.hpp"
// ==== theme ====
#include "fusion/ui/theme/theme.hpp"
#include "fusion/ui/theme/theme_service.hpp"
// ==== platform ====
#include "platform/dwm.hpp"
#include "platform/icon.hpp"
#include "platform/text_service.hpp"
#include "platform/ui_window.hpp"
// ==== core ====
#include "fusion/ui/core/animation.hpp"
#include "fusion/ui/core/canvas_layer.hpp"
#include "fusion/ui/core/concurrency.hpp"
#include "fusion/ui/core/events.hpp"
#include "fusion/ui/core/events.hpp"
#include "fusion/ui/core/hit_index_async.hpp"
#include "fusion/ui/core/host.hpp"
#include "fusion/ui/core/layer.hpp"
#include "fusion/ui/api/layout.hpp"
#include "fusion/ui/core/property.hpp"
#include "fusion/ui/core/scene_graph.hpp"
#include "fusion/ui/core/surface_style.hpp"
#include "fusion/ui/core/transition.hpp"
#include "fusion/ui/core/ui_component.hpp"
#include "fusion/ui/core/widget_cell.hpp"
#include "fusion/ui/detail/animation_backend.hpp"
#include "fusion/ui/detail/font_registry.hpp"
#include "fusion/ui/detail/popup.hpp"
#include "fusion/ui/detail/popup.hpp"
#include "fusion/ui/theme/theme_color_map.hpp"
// ==== widgets ====
#include "fusion/ui/components/data/alert.hpp"
#include "fusion/ui/components/data/breadcrumb.hpp"
#include "fusion/ui/components/data/card.hpp"
#include "fusion/ui/components/data/common.hpp"
#include "fusion/ui/components/data/empty_state.hpp"
#include "fusion/ui/components/data/expandable_note.hpp"
#include "fusion/ui/components/data/image_frame.hpp"
#include "fusion/ui/components/data/list_box.hpp"
#include "fusion/ui/components/data/pagination.hpp"
#include "fusion/ui/components/data/scroll_bar.hpp"
#include "fusion/ui/components/data/scroll_lane.hpp"
#include "fusion/ui/components/data/scroll_surface.hpp"
#include "fusion/ui/components/data/split_view.hpp"
#include "fusion/ui/components/data/split_view_facade.hpp"
#include "fusion/ui/components/data/table.hpp"
#include "fusion/ui/components/data/tabs.hpp"
#include "fusion/ui/components/data/text_layout_cache.hpp"
#include "fusion/ui/components/data/tree_view.hpp"
#include "fusion/ui/components/data/tree_view_facade.hpp"
#include "fusion/ui/components/data/tree_view_impl.hpp"
#include "fusion/ui/components/data/virtual_list.hpp"
#include "fusion/ui/components/data/virtual_list_view.hpp"
#include "fusion/ui/components/inputs/calendar.hpp"
#include "fusion/ui/components/inputs/color_picker.hpp"
#include "fusion/ui/components/inputs/color_picker_facade.hpp"
#include "fusion/ui/components/inputs/combobox.hpp"
#include "fusion/ui/components/inputs/date_picker.hpp"
#include "fusion/ui/components/inputs/date_picker_facade.hpp"
#include "fusion/ui/components/inputs/field.hpp"
#include "fusion/ui/components/inputs/input_field.hpp"
#include "fusion/ui/components/inputs/select.hpp"
#include "fusion/ui/components/inputs/spin_button.hpp"
#include "fusion/ui/components/inputs/spin_button_facade.hpp"
#include "fusion/ui/components/inputs/textarea.hpp"
#include "fusion/ui/components/inputs/text_input.hpp"
#include "fusion/ui/components/primitives/avatar.hpp"
#include "fusion/ui/components/primitives/badge.hpp"
#include "fusion/ui/components/primitives/button.hpp"
#include "fusion/ui/components/primitives/caption_button.hpp"
#include "fusion/ui/components/primitives/checkbox.hpp"
#include "fusion/ui/components/primitives/chip_strip.hpp"
#include "fusion/ui/components/primitives/image_button.hpp"
#include "fusion/ui/components/primitives/kbd.hpp"
#include "fusion/ui/components/primitives/knob.hpp"
#include "fusion/ui/components/primitives/label.hpp"
#include "fusion/ui/components/primitives/progress_bar.hpp"
#include "fusion/ui/components/primitives/radio_button.hpp"
#include "fusion/ui/components/primitives/separator.hpp"
#include "fusion/ui/components/primitives/skeleton.hpp"
#include "fusion/ui/components/primitives/slider.hpp"
#include "fusion/ui/components/primitives/spinner.hpp"
#include "fusion/ui/components/primitives/switch_toggle.hpp"
#include "fusion/ui/components/primitives/toggle_button.hpp"
#include "fusion/ui/components/text/text_block.hpp"
// ==== overlays ====
#include "fusion/ui/components/overlays/alert_dialog.hpp"
#include "fusion/ui/components/overlays/command.hpp"
#include "fusion/ui/components/overlays/context_menu.hpp"
#include "fusion/ui/components/overlays/dialog.hpp"
#include "fusion/ui/components/overlays/dropdown_menu.hpp"
#include "fusion/ui/components/overlays/menu_bar.hpp"
#include "fusion/ui/components/overlays/popover.hpp"
#include "fusion/ui/components/overlays/toast.hpp"
#include "fusion/ui/components/overlays/tooltip.hpp"
// ==== app ====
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
#include "fusion/ui/api/ui.hpp"
#include "fusion/ui/api/widgets.hpp"
#include "gallery/canvas_demo.hpp"
#include "gallery/catalog.hpp"
#include "gallery/gallery_scene.hpp"
#include "gallery/winui_icons.hpp"
#include "demo/demo_scene.hpp"
#include "hitindex_legacy.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <deque>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <latch>
#include <limits>
#include <map>
#include <memory>
#include <memory_resource>
#include <mutex>
#include <new>
#include <numeric>
#include <optional>
#include <ostream>
#include <random>
#include <ranges>
#include <semaphore>
#include <shared_mutex>
#include <source_location>
#include <span>
#include <sstream>
#include <stop_token>
#include <string>
#include <string_view>
#include <syncstream>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

}

// ------------------------------------------------------------------
// 模块实现（非 inline 定义；R54：src/ 只允许 demo/gallery/tests 三个目录，
// 不许再出现 src/fusion_impl.cpp 之类的散文件）
// ------------------------------------------------------------------
// popup 阴影的线程局部缓存：**保持非 inline 函数 + 函数内 thread_local**。
// 搬回头文件或改成 inline/变量都会让 importer 重新展开 inline 函数体，把 TLS 析构
// 辅助函数按 C++ 链接引用（`?__tlregdtor@@YAHXZ`），而 CRT 只有 C 链接版本 → LNK2019。
// 声明仍由 export 块里的 popup.hpp 导出；这里是同一模块单元内的非导出定义。
fusion::ui::detail::PopupShadowRenderer& fusion::ui::detail::ThreadLocalPopupShadow() {
	thread_local fusion::ui::detail::PopupShadowRenderer shadow;
	return shadow;
}
