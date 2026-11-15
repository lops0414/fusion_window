import pathlib
p=pathlib.Path('include/ui/api/app.hpp'); s=p.read_text(encoding='utf-8-sig')
old="""		themeService_.SetRequestFrame([] { fusion::platform::UiWindowLoop::Instance().RequestRedraw(); });"""
new="""		themeService_.SetRequestFrame([] { fusion::platform::UiWindowLoop::Instance().RequestRedraw(); });
		fusion::ui::detail::g_propertyBatchRequestFrame = [] {
			fusion::platform::UiWindowLoop::Instance().RequestRedraw();
		};"""
assert old in s
s=s.replace(old,new,1)
old2="""			static_cast<detail::ShadowHost&>(host).CommitFrame();
			if (layerHost_) {"""
new2="""			// R4：ui::property::all 批内推迟提交，整批结束后的下一帧一次性 apply。
			if (fusion::ui::detail::g_propertyBatchDepth.load(std::memory_order_acquire) == 0
				&& !fusion::ui::detail::g_propertyBatchPending.load(std::memory_order_acquire)) {
				fusion::ui::detail::g_propertyCommitActive.store(true, std::memory_order_release);
				if (fusion::ui::detail::g_propertyBatchPending.load(std::memory_order_acquire)) {
					fusion::ui::detail::g_propertyCommitActive.store(false, std::memory_order_release);
				}
				else {
					static_cast<detail::ShadowHost&>(host).CommitFrame();
					fusion::ui::detail::g_propertyCommitActive.store(false, std::memory_order_release);
				}
			}
			if (layerHost_) {"""
assert old2 in s
s=s.replace(old2,new2,1)
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
