import sys

p = 'include/platform/text_service.hpp'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
txt = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in txt
if crlf:
    txt = txt.replace('\r\n', '\n')

def sub(old, new, name, expect=1):
    global txt
    n = txt.count(old)
    if n != expect:
        print('MISS', name, n); sys.exit(1)
    txt = txt.replace(old, new)
    print('ok', name)

# 三个纯读接口也读镜像：第 1 步的读面补齐，TSF 线程读路径彻底不碰渲染锁。
sub('''		const LONG len = textInput_ ? static_cast<LONG>(textInput_->TextLength()) : 0;
		const LONG start = (std::clamp)((std::min)(s, e), 0L, len);''',
'''		const LONG len = static_cast<LONG>(storeText_.size());
		const LONG start = (std::clamp)((std::min)(s, e), 0L, len);''', 'QueryInsert mirror')

sub('''		*p = textInput_ ? static_cast<LONG>(textInput_->TextLength()) : 0;
		return S_OK;
	}''',
'''		*p = static_cast<LONG>(storeText_.size());
		return S_OK;
	}''', 'GetEndACP mirror')

sub('''		*p = textInput_ ? static_cast<LONG>(textInput_->TextCaret()) : 0;
		return S_OK;''',
'''		*p = static_cast<LONG>(storeCaret_);
		return S_OK;''', 'GetACPFromPoint mirror')

out = txt.replace('\n', '\r\n') if crlf else txt
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('READ SURFACE MIRRORED')