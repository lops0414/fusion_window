def replace_function(path, ascii_signature, new_block_lines):
    raw = open(path, 'rb').read()
    bom = raw.startswith(b'\xef\xbb\xbf')
    txt = (raw[3:] if bom else raw).decode('utf-8')
    crlf = '\r\n' in txt
    if crlf:
        txt = txt.replace('\r\n', '\n')
    lines = txt.split('\n')
    start = None
    for i, line in enumerate(lines):
        if ascii_signature in line:
            start = i
            break
    assert start is not None, ('signature not found', ascii_signature)
    # 找函数结束：从签名行开始，第一个"只有缩进 + }"的行
    indent = len(lines[start]) - len(lines[start].lstrip('\t'))
    close = None
    for j in range(start + 1, len(lines)):
        s = lines[j].strip()
        if s == '}' and (len(lines[j]) - len(lines[j].lstrip('\t'))) == indent:
            close = j
            break
    assert close is not None, 'closing brace not found'
    lines[start:close + 1] = new_block_lines
    txt = '\n'.join(lines)
    out = txt.replace('\n', '\r\n') if crlf else txt
    open(path, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
    print('patched', path)


trace_block = [
    '\t\tinline std::ostream* TraceStream() {',
    '\t\t\t// 函数内静态**对象**（不是 new 出来的指针）：进程退出时由析构函数',
    '\t\t\t// flush + 关闭，不存在泄漏。返回的指针指向这个静态对象，生命期到程序结束。',
    '\t\t\tstatic std::ofstream stream = [] {',
    '\t\t\t\tstd::ofstream file;',
    '\t\t\t\tif (const char* path = std::getenv("FUSION_WINDOW_TRACE_LOG")) {',
    '\t\t\t\t\tfile.open(path, std::ios::binary | std::ios::trunc);',
    '\t\t\t\t}',
    '\t\t\t\treturn file;',
    '\t\t\t}();',
    '\t\t\treturn stream.is_open() ? &stream : nullptr;',
    '\t\t}',
]
replace_function('include/platform/ui_window.hpp', 'inline std::ostream* TraceStream()', trace_block)

mirror_block = [
    '\tstd::ostream* MirrorLog() {',
    '\t\twchar_t path[MAX_PATH]{};',
    '\t\t// 函数内静态对象（RAII）：不 new、不泄漏，退出时自动 flush。',
    '\t\tstatic std::ofstream stream = [&path] {',
    '\t\t\tstd::ofstream file;',
    '\t\t\tif (GetEnvironmentVariableW(L"FUSION_GALLERY_LOG", path, MAX_PATH) != 0) {',
    '\t\t\t\tfile.open(path, std::ios::binary | std::ios::trunc);',
    '\t\t\t}',
    '\t\t\treturn file;',
    '\t\t}();',
    '\t\treturn stream.is_open() ? &stream : nullptr;',
    '\t}',
]
replace_function('src/gallery.cpp', 'std::ostream* MirrorLog()', mirror_block)