#ifndef FUSION_UI_API_NATIVE_UI_HPP
#define FUSION_UI_API_NATIVE_UI_HPP

// 聚合头：一次性拿到整个组件库。
//
//   ui/core/ui_component.hpp   组件基类 / Property / 动画槽 / 虚接口
//   ui/core/layout.hpp         布局
//   ui/components/data/common.hpp   主题常量与公共辅助
//   ui/components/*.hpp        一个控件一个文件
//   ui/core/scene_graph.hpp    场景图与命中索引
//   ui/core/host.hpp           宿主与渲染循环
//
// 注意：库聚合头不含任何演示场景（5e 起 demo 的 sample 场景在 src/demo_scene.cpp）。
// 库本体是可复用的控件与宿主；谁要那套 sample 场景，谁自己 include。
//
// 新控件请放 ui/components/ 下，并在这里按依赖顺序追加一行。

#include "fusion/ui/components/primitives/knob.hpp"
#include "fusion/ui/components/primitives/switch_toggle.hpp"
#include "fusion/ui/components/primitives/badge.hpp"
#include "fusion/ui/components/primitives/separator.hpp"
#include "fusion/ui/components/data/tabs.hpp"
#include "fusion/ui/components/primitives/spinner.hpp"
#include "fusion/ui/components/primitives/avatar.hpp"
#include "fusion/ui/components/primitives/toggle_button.hpp"
#include "fusion/ui/components/data/table.hpp"
#include "fusion/ui/core/host.hpp"
#include "fusion/ui/api/menu_bar.hpp"

#endif  // FUSION_UI_API_NATIVE_UI_HPP
