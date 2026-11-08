import sys
from pathlib import Path

ROOT = Path(r"D:\contribute\fusion_window")
target = ROOT / "include/platform/text_service.hpp"

raw = target.read_bytes()
bom = raw.startswith(b"\xef\xbb\xbf")
text = raw.decode("utf-8-sig")
assert "\r\n" in text, "expected CRLF"
text = text.replace("\r\n", "\n")


def sub(old, new, count=1):
    global text
    assert text.count(old) == count, (old[:60], text.count(old))
    text = text.replace(old, new, count)


sub(
    "\t\tTfEditCookie editCookie_ = 0;\n",
    "\t\tTfEditCookie editCookie_ = 0;\n"
    "\t\t// 创建 ITfThreadMgr 的线程。TSF 的一切调用都必须在它上面，\n"
    "\t\t// 跨线程回调 sink 是未定义行为（实测会把输入法卡死）。\n"
    "\t\tDWORD tsfThreadId_ = 0;\n",
)

sub(
    "\t\tdocMgr_->Push(context_.Get());\n",
    "\t\tdocMgr_->Push(context_.Get());\n"
    "\t\ttsfThreadId_ = GetCurrentThreadId();\n"
    "\t\tTrace(std::format(\"init tid={} hwnd={}\", static_cast<unsigned>(tsfThreadId_), static_cast<const void*>(hwnd)));\n",
)

sub(
    '\t\tTextService::Instance().Trace(std::format("RequestLock flags=0x{:X} locked={} sink={}",\n'
    '\t\t\tdwLockFlags, locked_ ? 1 : 0, sink_ ? 1 : 0));\n',
    '\t\tTextService::Instance().Trace(std::format("RequestLock flags=0x{:X} locked={} sink={} tid={} tsfTid={}",\n'
    '\t\t\tdwLockFlags, locked_ ? 1 : 0, sink_ ? 1 : 0,\n'
    '\t\t\tstatic_cast<unsigned>(GetCurrentThreadId()),\n'
    '\t\t\tstatic_cast<unsigned>(TextService::Instance().TsfThreadId())));\n',
)

sub(
    '\t\t\tTraceImeLine(std::format("host-edit OnTextChange 0-{}-{}", lastSyncedLength_, length));\n',
    '\t\t\tTraceImeLine(std::format("host-edit OnTextChange 0-{}-{} tid={} tsfTid={}", lastSyncedLength_, length,\n'
    '\t\t\t\tstatic_cast<unsigned>(GetCurrentThreadId()),\n'
    '\t\t\t\tstatic_cast<unsigned>(TextService::Instance().TsfThreadId())));\n',
)

# 让 TsfThreadId() 可读：放在 public 段 Ready() 之后。
sub(
    "\t\t[[nodiscard]] bool Ready() const { return threadMgr_ != nullptr; }\n",
    "\t\t[[nodiscard]] bool Ready() const { return threadMgr_ != nullptr; }\n"
    "\t\t[[nodiscard]] DWORD TsfThreadId() const { return tsfThreadId_; }\n",
)

out = text.replace("\n", "\r\n")
target.write_bytes((b"\xef\xbb\xbf" if bom else b"") + out.encode("utf-8"))
print("patched", target)