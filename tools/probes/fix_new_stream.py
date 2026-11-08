def patch(path, pairs):
    raw = open(path, 'rb').read()
    bom = raw.startswith(b'\xef\xbb\xbf')
    txt = (raw[3:] if bom else raw).decode('utf-8')
    crlf = '\r\n' in txt
    if crlf:
        txt = txt.replace('\r\n', '\n')
    for old, new in pairs:
        assert txt.count(old) == 1, (path, old[:60], txt.count(old))
        txt = txt.replace(old, new)
    out = txt.replace('\n', '\r\n') if crlf else txt
    open(path, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))


# 1) ui_window.hpp：TraceStream 用函数内静态对象（RAII），不再 new
patch('include/platform/ui_window.hpp', [(
    """		inline std::ostream* TraceStream() {
			// \u7528\u6237\u5728\u5883\u53d8\u91cf\u91cc\u7ed9\u8def\u5f84\uff1b\u6ca1\u7ed9\u5c31\u8fd4\u56de nullptr\u3002
			static std::ofstream* stream = []() -> std::ofstream* {
				const char* path = std::getenv("FUSION_WINDOW_TRACE_LOG");
				if (!path) {
					return nullptr;
				}
				auto* file = new std::ofstream(path, std::ios::binary | std::ios::trunc);
				return file->is_open() ? file : nullptr;
			}();
			return stream;
		}""",
    """		inline std::ostream* TraceStream() {
			// \u51fd\u6570\u5185\u9759\u6001**\u5bf9\u8c61**\uff08\u4e0d\u662f new \u51fa\u6765\u7684\u6307\u9488\uff09\uff1a
			// \u8fdb\u7a0b\u9000\u51fa\u65f6\u7531\u6790\u6784\u51fd\u6570 flush + \u5173\u95ed\uff0c\u4e0d\u5b58\u5728\u6cc4\u6f0f\u3002
			// \u8fd4\u56de\u7684\u6307\u9488\u6307\u5411\u8fd9\u4e2a\u9759\u6001\u5bf9\u8c61\uff0c\u751f\u547d\u671f\u5230\u7a0b\u5e8f\u7ed3\u675f\u3002
			static std::ofstream stream = [] {
				std::ofstream file;
				if (const char* path = std::getenv("FUSION_WINDOW_TRACE_LOG")) {
					file.open(path, std::ios::binary | std::ios::trunc);
				}
				return file;
			}();
			return stream.is_open() ? &stream : nullptr;
		}""")])

# 2) gallery.cpp：MirrorLog 同样改成函数内静态对象
patch('src/gallery.cpp', [(
    """	std::ostream* MirrorLog() {
		wchar_t path[MAX_PATH]{};
		if (GetEnvironmentVariableW(L"FUSION_GALLERY_LOG", path, MAX_PATH) == 0) {
			return nullptr;
		}
		static std::ofstream* stream = new std::ofstream(path, std::ios::binary | std::ios::trunc);
		return stream->is_open() ? stream : nullptr;
	}""",
    """	std::ostream* MirrorLog() {
		wchar_t path[MAX_PATH]{};
		// \u51fd\u6570\u5185\u9759\u6001\u5bf9\u8c61\uff08RAII\uff09\uff1a\u4e0d new\u3001\u4e0d\u6cc4\u6f0f\uff0c\u9000\u51fa\u65f6\u81ea\u52a8 flush\u3002
		static std::ofstream stream = [&path] {
			std::ofstream file;
			if (GetEnvironmentVariableW(L"FUSION_GALLERY_LOG", path, MAX_PATH) != 0) {
				file.open(path, std::ios::binary | std::ios::trunc);
			}
			return file;
		}();
		return stream.is_open() ? &stream : nullptr;
	}""")])

print('both ofstream writers are RAII now')