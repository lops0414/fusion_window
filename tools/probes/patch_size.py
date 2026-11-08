import io

p = r'src/demo.cpp'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
anchor = '\tconfig.logicalHeight = 600;'
assert t.count(anchor) == 1, t.count(anchor)

ins = '''
	// R26 exception (app-side env var for client size; test scripts must not resize).
	// FUSION_DEMO_SIZE=WxH shrinks the window for edge-flip checks (6c). Default off.
	if (const char* spec = std::getenv("FUSION_DEMO_SIZE")) {
		char* end = nullptr;
		const long w = std::strtol(spec, &end, 10);
		if (end != nullptr && (*end == 'x' || *end == 'X')) {
			const long h = std::strtol(end + 1, nullptr, 10);
			if (w >= 320 && h >= 240 && w <= 4096 && h <= 4096) {
				config.logicalWidth = static_cast<float>(w);
				config.logicalHeight = static_cast<float>(h);
			}
		}
	}'''

t = t.replace(anchor, anchor + ins, 1)
out = (b'\xef\xbb\xbf' if bom else b'') + t.encode('utf-8')
open(p, 'wb').write(out)
print('patched demo.cpp')