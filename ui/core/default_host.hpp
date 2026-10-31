#pragma once

// 默认演示场景（库自带的 sample scene）。应用层可以不用它，自己组装场景。

#include "ui/core/host.hpp"

namespace fusion::ui {

	class DefaultDemoUiHost final : public DemoUiHost {
	public:
		DefaultDemoUiHost(GraphicsContext graphics, HostCallbacks callbacks)
			: DemoUiHost(std::move(graphics), std::move(callbacks)) {
			InitializeScene();
		}

	protected:
		void BuildScene() override {
			BuildDefaultScene();
		}
	};

} // namespace fusion::ui