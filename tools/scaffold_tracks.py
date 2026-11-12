import pathlib, re

root = pathlib.Path(r'D:\contribute\fusion_window')

stub = '''#include <windows.h>

// 占位：由 {{TRACK}} agent 实现真实窗口与 --auto 断言（R37/R44）。
int APIENTRY wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
	return 0;
}
'''

tracks = {
	'primitives': 'P0 primitives（Label/Kbd/Skeleton/Empty/Alert/Toast/Tooltip/Card/Pagination/Breadcrumb）',
	'overlay': 'overlay 体系（Popover/Dialog/AlertDialog/DropdownMenu/ContextMenu/Command）',
	'input': 'inputs（Input/Textarea/Select/Combobox/Field）',
}

for name, desc in tracks.items():
	p = root / 'src' / f'{name}_test.cpp'
	if not p.exists():
		p.write_text(stub.replace('{{TRACK}}', name), encoding='utf-8', newline='\n')
	h = root / 'include' / 'ui' / f'facades_{name}.hpp'
	if not h.exists():
		h.write_text(f'#pragma once\n\n// {desc} 的 facade（由 {name} track 负责，避免改 ui/facades.hpp 造成冲突）。\n',
			encoding='utf-8', newline='\n')

cm = root / 'CMakeLists.txt'
t = cm.read_text(encoding='utf-8-sig').replace('\r\n', '\n')
block = []
for name in tracks:
	target = f'ui_{name}_test'
	if f'add_executable({target} ' in t:
		continue
	block.append(f'''
# ==================== {tracks[name]}（并行 track：{name}）====================
add_executable({target} WIN32 "${{FUSION_SRC_DIR}}/{name}_test.cpp" ${{FUSION_HEADERS}})
target_link_libraries({target} PRIVATE fusion_ui d2d1 windowscodecs ole32)
target_link_options({target} PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options({target} PRIVATE "/bigobj")
target_compile_definitions({target} PRIVATE FUSION_SOURCE_DIR="${{CMAKE_CURRENT_SOURCE_DIR}}")
set_property(TARGET {target} PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${{CMAKE_CURRENT_SOURCE_DIR}})
''')

if block:
	cm.write_text(t.rstrip('\n') + '\n' + ''.join(block), encoding='utf-8', newline='\n')
	print('cmake targets added:', list(tracks))
else:
	print('cmake targets already present')
print('stubs ok')