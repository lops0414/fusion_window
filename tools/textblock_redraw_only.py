import pathlib
p=pathlib.Path('include/ui/api/widgets.hpp'); s=p.read_text(encoding='utf-8-sig')
s=s.replace('''		void RequestLayoutAfterPropertyChange() const {
			if (requestLayout_) {
				requestLayout_();
			}
			else if (requestRedraw_) {
				requestRedraw_();
			}
		}''','''		void RequestLayoutAfterPropertyChange() const {
			if (requestLayout_) {
				requestLayout_();
			}
			else if (requestRedraw_) {
				requestRedraw_();
			}
		}

		// 只重绘、不重排：固定尺寸控件的纯视觉内容变化（如时钟数字）。
		void RequestRedrawOnly() const {
			if (requestRedraw_) {
				requestRedraw_();
			}
		}''')
s=s.replace('''					  if (fixedSingleLine) {
						  if (requestRedraw_) {
							  requestRedraw_();
						  }
					  }''','''					  if (fixedSingleLine) {
						  RequestRedrawOnly();
					  }''')
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
