import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\include\ui\components\tree_view_impl.hpp')
t = p.read_text(encoding='utf-8-sig').replace('\r\n', '\n')

old = """	inline void TreeView::OnHover(bool hovered) {
		UIComponent::OnHover(hovered);
		if (!hovered) {
			SetHoverRow(kNoVirtualRow);
			scrollbar_.OnHover(false);
		}
	}"""
new = """	inline void TreeView::OnHover(bool hovered) {
		UIComponent::OnHover(hovered);
		// R38：宿主 hover 必须传给 ScrollBar，否则条永远停在 opacity=0（不淡入）。
		scrollbar_.bounds = ScrollbarBounds();
		scrollbar_.SetHostHovered(hovered);
		if (!hovered) {
			SetHoverRow(kNoVirtualRow);
			scrollbar_.OnHover(false);
		}
	}"""
assert t.count(old) == 1, t.count(old)
t = t.replace(old, new)
p.write_text(t, encoding='utf-8', newline='\n')
print('patched tree_view hover->scrollbar')