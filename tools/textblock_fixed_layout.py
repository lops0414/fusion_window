import pathlib
p=pathlib.Path('include/ui/api/widgets.hpp'); s=p.read_text(encoding='utf-8-sig')
old='''			  textCell_([this](const std::wstring& value) {
				  if (auto* widget = Raw()) {
					  widget->text = value;
					  // 8b：TextBlock 的高度由排版行数决定，内容换了必须重排，
					  // 只重绘会让 bounds 停在旧行数上（多行内容被裁掉）。
					  RequestLayoutAfterPropertyChange();
				  }
			  }),'''
new='''			  textCell_([this](const std::wstring& value) {
				  if (auto* widget = Raw()) {
					  widget->text = value;
					  // 定宽 + NO_WRAP 的单行 TextBlock（如时钟数字、标签）内容变化
					  // 不会改变布局；此时只重绘，避免整行重新排版导致其它控件跟着
					  // 微移（录屏里的“连带”）。多行/自适应宽度仍必须重排。
					  const bool fixedSingleLine =
						  PreferredWidth() > 0.0f && options_.wrap == DWRITE_WORD_WRAPPING_NO_WRAP;
					  if (fixedSingleLine) {
						  if (requestRedraw_) {
							  requestRedraw_();
						  }
					  }
					  else {
						  // 8b：TextBlock 的高度由排版行数决定，内容换了必须重排，
						  // 只重绘会让 bounds 停在旧行数上（多行内容被裁掉）。
						  RequestLayoutAfterPropertyChange();
					  }
				  }
			  }),'''
assert old in s
s=s.replace(old,new)
p.write_text(s,encoding='utf-8',newline='\n'); print('ok')
